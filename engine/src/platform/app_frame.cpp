// ---------------------------------------------------------------------------
// app_frame.cpp -- the BODIES of the ForestApp methods declared in platform/app_frame.inl.
//
// The class is still declared in platform/app.h with platform/app_frame.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include <optional>
#include "platform/app_unit.h"
#include <ctime>   // (V2_HITCH_LIVE's clock)
#include <chrono>
#include "world/world_wind.h"
#include "ui/compass.h"   // (the compass above the coords -- drawCompassPass)
#include "ui/applebar.h"   // (the loading bar take's log -- V2_APPLE_BAR_LOG)
#include "render/framewarp.h"   // (Reflex 2 Frame Warp, dev test only -- V2_FRAMEWARP)
namespace v2 { extern float gBulletChipGain; }   // (player/app_actions.cpp -- a round's impact sound)
namespace v2 { extern int gChunksTaken; }
namespace v2 {   // (player/app_mapedit.cpp -- the bench's words carried by frame generation with the bench)
void benchLabelMotionPatch(Falcor::RenderContext *ctx, Falcor::Texture *motion, Falcor::Texture *depth, const V6Camera &cam,
                           uint32_t aw, uint32_t ah, float cw, float ch, ImFont *font, bool hidden);
}        // (world/world_debris.cpp -- chunks taken, for the bubble)
namespace v2 {
// A CHUNK TAKEN POPS LIKE A BUBBLE (user 2026-12-07: "when picking up chunks, can you play a bubble sound"):
// World::creditAbsorbed counts them (gChunksTaken). A tree's pile comes in dozens a second, so at most one pop each
// kBubbleGapMs, and a burst trails off rather than playing on for seconds. Its own function, not a block in frameBody:
// a new scope there renumbers frameBody's local types and blink refuses the reload
static void chunkBubble(ToolSounds &sfx, const std::string &dir, double simMs) {
    static double lastPopMs = -1e12;
    constexpr double kBubbleGapMs = 45.0;
    if (gChunksTaken <= 0 || simMs - lastPopMs < kBubbleGapMs) return;
    sfx.bubble(dir);
    lastPopMs = simMs;
    --gChunksTaken;
    if (gChunksTaken > 6) gChunksTaken = 6;
}
// A WOUNDED ANIMAL LEAVES A BLOOD TRAIL (user 2026-12-07: "when I shoot a peice of life and it runs away, leave a blood
// trail that comes out of the life. for example when shooting a deer, it runs away leaving a blood trail"): every
// living animal with a wound in it drips from its body -- a drop each kTrailStepM it runs, a slow drip standing -- for
// kTrailS after its last hit. The drops are the wound's own blood (Particles::bleed), let fall rather than thrown.
// Its own function, not a block in frameBody (blink -- see chunkBubble).
template <class A>
static void bloodTrail(const LifeHits &hits, const World &world, Particles &fx, A *app, float (A::*groundM)(float, float),
                       double simMs) {
    const auto groundY = [app, groundM](float x, float z) { return (app->*groundM)(x, z); };   // (the lambda here, not in frameBody)
    constexpr float kTrailStepM = 0.7f;      // a drop each this far run
    constexpr double kStillDripMs = 1500.0;  // ...and one this often standing
    constexpr double kTrailMs = 120000.0;    // two minutes from the last hit
    constexpr float kJumpM = 8.0f;           // further in one frame: the slot is someone else now
    static std::vector<int> hitsWas(size_t(kFlyerInstances), 0);
    static std::vector<double> hitMs(size_t(kFlyerInstances), -1e18), dripMs(size_t(kFlyerInstances), -1e18);
    static std::vector<Vec3> lastAt(size_t(kFlyerInstances), Vec3(0.0f, 0.0f, 0.0f));
    for (int i = 0; i < kFlyerInstances; ++i) {
        const int h = hits.hitsOn(i);
        if (h <= 0 || hits.dying(i)) { hitsWas[size_t(i)] = 0; continue; }
        Vec3 at{0.0f, 0.0f, 0.0f};
        float r = 0.0f;
        if (!world.flyerAt(i, &at, &r)) continue;
        if (h != hitsWas[size_t(i)]) {   // a new wound: the trail starts (again) from here
            hitsWas[size_t(i)] = h;
            hitMs[size_t(i)] = simMs;
            lastAt[size_t(i)] = at;
            dripMs[size_t(i)] = simMs;
            continue;
        }
        if (simMs - hitMs[size_t(i)] > kTrailMs) continue;
        const Vec3 d = at - lastAt[size_t(i)];
        const float run = std::sqrt(d.x * d.x + d.z * d.z);
        if (run > kJumpM) { lastAt[size_t(i)] = at; continue; }
        const bool moved = run >= kTrailStepM, still = simMs - dripMs[size_t(i)] >= kStillDripMs;
        if (!moved && !still) continue;
        // from the underside of the body, a drop or two, barely thrown
        const Vec3 from = at - Vec3(0.0f, std::min(r * 0.35f, 0.4f), 0.0f);
        fx.bleed(from, groundY, simMs, moved && run > 1.5f * kTrailStepM ? 2 : 1, 0.15f);
        lastAt[size_t(i)] = at;
        dripMs[size_t(i)] = simMs;
    }
}
}  // namespace v2

namespace v2 {
void benchLabels(V2Holo *holo, bool alone);   // (player/app_mapedit.cpp: /bench's voxel column's words)
// WHAT THE SNOW COSTS A FRAME (2026-11-20: "can you optimize the snow... it runs terrible"): any of its jobs past 2 ms says so
static void snowCostNote(const char *what, std::chrono::steady_clock::time_point t0) {
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (ms > 2.0) std::printf("v2: snow cost -- %s %.1f ms%c", what, ms, 10);
}
}  // namespace v2

namespace v2 {

// THE BARE ARM IS A SLOT IN THE WHEEL (user 2026-10-12: "have the arm represent a spot in the inventory when
// switching"): in the wood its slot is always carried -- put back if anything stowed it. Not in a level (nuketown's
// hand is the gun alone; leaving puts the wood's kit back, the arm with it). Only while the hand is out: give() on a
// put-away hand would take it.
// V2_LIFE_PROF=1 (a MEASURING switch, 2026-10-14 optimisation pass): the life segment split by system, printed
// whenever the whole of it passes 8 ms
struct LifeProf {
    using C = std::chrono::steady_clock;
    C::time_point t0, last;
    char line[512] = {};
    int n = 0;
    void begin() { t0 = last = C::now(); n = 0; line[0] = 0; }
    void mark(const char *what) {
        static const bool on = std::getenv("V2_LIFE_PROF") != nullptr;
        if (!on) return;
        const auto t = C::now();
        const double ms = std::chrono::duration<double, std::milli>(t - last).count();
        last = t;
        if (ms >= 0.3 && n < 480) n += std::snprintf(line + n, sizeof(line) - size_t(n), " %s %.1f", what, ms);
    }
    void done() {
        static const bool on = std::getenv("V2_LIFE_PROF") != nullptr;
        if (!on) return;
        const double ms = std::chrono::duration<double, std::milli>(C::now() - t0).count();
        if (ms > 8.0) { std::printf("[lifeprof] %.1f ms:%s%c", ms, line, 10); std::fflush(stdout); }
    }
};
static LifeProf gLifeProf;

// A SNAKE HISSES AS ITS TONGUE COMES OUT (user 2026-11-21) -- Bunnies::tongueOuts, LifeVoices::hissAt. Its own function,
// called as one bare statement: a local vector -- or even an `if` -- in frameBody renumbers its later local types, and
// blink refuses the reload ("frameBody::cracking changed type ... `715' -> `717'")
static void hissWithTongues(LifeVoices &voices, const Bunnies &bunnies, const Vec3 &eye, bool deck) {
    if (deck) return;   // (asset.bat: the deck's own call hisses with the shown snake's tongue -- publishDeckCow)
    std::vector<LifeAt> tongues;
    bunnies.tongueOuts(&tongues);
    voices.hissAt(tongues, eye);
}

static void keepBareArmSlot(HeldItem &held, bool level) {
    if (level || !held.shown) return;
    for (int i = 0; i < held.count(); ++i)
        if (held.tool(i).bare >= 0 && !held.tool(i).carried) held.give(i);
}

// THE BODY'S ONE-SHOTS (user 2026-10-12: "add all of those animations to the player model"), from what the hand
// and the vitals did since the last frame: a new swing (HeldItem::swingT starts over) is a punch with the bare arm --
// jab and cross by turns -- or a tool's swing over the hand's own 570 ms; a hit point lost is a flinch. File scope:
// a live reload can add these (blink refuses new statics beside guarded ones in a function).
static float gBodySwingT = 9.0f;
static int gBodyHp = -1;
static int gBodyPunch = 0;
float rideSeatM();     // player/app_actions.cpp -- the horse's saddle over its hooves
float rideHeading();   // ...and which way the ridden one faces

// THE CAMERA AS LAST DRAWN -- where it stood and looked, F5's outside views and the free look included. File scope:
// tickConsole3d (ui/app_hud.cpp) lays the T console's words on the view the player actually sees.
Vec3 gViewPos{0.0f, 0.0f, 0.0f}, gViewDir{0.0f, 0.0f, -1.0f};
void tickBiteFlights(World &world, const HeldItem &held, const HeldXform &hx, double nowMs);   // ui/app_room.cpp

static void bodyActs(PlayerBody &body, const HeldItem &held, int hp) {
    const float st = held.ready() ? held.swingT() : 9.0f;
    if (st < gBodySwingT && st < 0.2f && held.ready() && held.shown) {
        const Tool &t = held.tool(held.selected());
        if (t.models.empty()) body.act((gBodyPunch++ & 1) ? "punch_cross" : "punch_jab", true, 0.5f);
        // (a TOOL's swing is no act any more: PlayerBody::poseSwing lays the first-person hand's own curve on his arm --
        //  State::swing, user 2026-10-20 "its too quick and violent")
    }
    gBodySwingT = st;
    if (gBodyHp >= 0 && hp < gBodyHp && hp > 0) body.act((hp & 1) ? "hit_head" : "hit_chest", true);
    gBodyHp = hp;
}

// THE TOOL IN THE FIST, in F5 (user 2026-10-12: "the hand held items dont show in third person. make them show" ->
// "make sure the hand is connected to the hand held items for realism"). Held as the first-person pose holds it --
// the tool's own yaw, pitch and roll, now against the hand's frame (PlayerBody::hand) instead of the camera's, so
// every tool sits the way up it was tuned -- its top tipped forward kFistTilt more, and GRIPPED THROUGH THE FIST: the
// point across the middle of its box, kFistGrip up its height (the haft), sits in the middle of the forearm rod's end
// voxel, so the haft runs through the hand. The empty hand draws nothing: the body's own arm is the arm.
// ...AND IN FIRST PERSON THE SAME FIST POSE CASTS THE TOOL'S SHADOW (world_bands.cpp, World::setHeldInstance)
extern float gHeldFistM[9];
extern float gHeldFistT[3];
extern bool gHeldFistOn;
static constexpr float kFistTilt = 0.6f;   // radians
static constexpr float kFistGrip = 0.3f;   // of the box's height, from its foot
static constexpr float kFistToolUp = 0.52f;   // a tool's haft over the forward, radians (30 degrees)
// THE OAR TURNED BLADE DOWN WHILE IT PADDLES (user 2026-11-29, the paddling): it is held as the spear is, blade up; through a
// stroke (app_frame's clock, 0..1 eased) it is turned over in the fist -- the blade down and forward into the water, the grip
// up by the top hand. File scope: set each frame by the stroke's clock, read by toolInFist
float gPaddleFlip = 0.0f; void canoeOarAuto(HeldItem &held, bool inCanoe); void oarFlip(HeldPose &pose, float f); extern int gCanoeOarWas; bool oarAimed(const Tool &t, const float F[3], HeldXform *out);   // (the oar in the canoe -- the file's end)
// ...A GUN DOWN ITS SIGHTS POINTS WHERE HE LOOKS (user 2026-10-13: "fix the third person model when aiming the gun,
// it doesnt aim right"): turned with the forearm it pointed wherever the aiming clip left the hand; aiming, the frame
// is the LOOK's (`look`, the camera's forward) at the same fist, and no tilt
// ...AND THE SAME HOLD FOR ANY BODY AND ANY TOOL (the bot's rifle, 2026-11-09): toolInFist; heldInFist is the player's
bool toolInFist(const PlayerBody &body, const Tool &t, bool aiming, HeldXform *out, const Vec3 *look);
static bool heldInFist(const PlayerBody &body, const HeldItem &held, HeldXform *out, const Vec3 *look = nullptr) {
    if (!held.ready() || !held.shown) return false;
    const Tool &t = held.tool(held.drawnTool());
    return toolInFist(body, t, t.ads && held.adsAmount() > 0.5f, out, look);
}
// A GUN IN THE FISTS, AS A SHOOTER HOLDS IT (user 2026-11-09: "adjust the guns position in 3rd person ... the bot and the
// players gun position needs to be adjusted" -- it sat ON his face): a gun's frame is the LOOK's -- down the sights when
// aiming, kGunLowReady lower when not -- and the fist holds its REAR (kGunGripBack of its length from the back, the
// pistol grip), so the barrel runs out forward from the hands instead of the box's middle sitting in the fist at the face
static constexpr float kGunLowReady = 0.35f;   // radians the barrel dips when not aiming
static constexpr float kGunGripBack = 0.3f;    // the fist this far along the gun from its back end
static constexpr float kGunDrop = 0.06f;       // and the gun's line this far under the fist (the grip hangs below it), m
bool toolInFist(const PlayerBody &body, const Tool &t, bool aiming, HeldXform *out, const Vec3 *look) {
    float B[9], F[3];
    if (!body.hand(B, F)) return false;
    if (t.models.empty()) return false;
    const bool gun = t.ads && look && lengthSq(*look) > 1e-8f;   // (the guns are the tools with sights)
    // -- THE BOW, IN THE OTHER FIST AND AT ITS TRUE SIZE (user 2026-10-20: "the bow is much too big, adjust the size
    //    to be correct") -- it was drawn at the first-person pose's 1.593 (16 cm voxels: a 1.4 m bow with a 2.9 m
    //    arrow box on a 2 m man); out here it is 10 cm voxels like everything else ([[ten-cm-voxel-rule]]), 0.9 m.
    //    Upright, its front along the bow arm's aim (PlayerBody::bowFist), gripped at the riser (Tool::bowGrip).
    float aim[3];
    if (t.bow && t.bowGrip >= 0.0f && body.bowFist(F, aim)) {
        const Vec3 f = normalize(Vec3(aim[0], aim[1], aim[2]));
        Vec3 r = cross(f, Vec3(0.0f, 1.0f, 0.0f));
        r = lengthSq(r) > 1e-8f ? normalize(r) : Vec3(1.0f, 0.0f, 0.0f);
        // its height DOWN the world, as the first-person pose holds it (pitch 1.57 lays the model's y along the
        // view's down) -- up turned the arrow upside down (user 2026-10-20: "the arrow seems to be upside down")
        const Vec3 colY = cross(f, r) * VOXEL_M;
        const Vec3 colZ = f * (t.bowFront * VOXEL_M);      // its depth, the front forward
        const Vec3 colX = cross(colY, colZ) * (1.0f / VOXEL_M);   // (right-handed, still one voxel long)
        out->m[0] = colX.x, out->m[1] = colY.x, out->m[2] = colZ.x;
        out->m[3] = colX.y, out->m[4] = colY.y, out->m[5] = colZ.y;
        out->m[6] = colX.z, out->m[7] = colY.z, out->m[8] = colZ.z;
        const Vec3 grip = colX * (0.5f * float(t.sx)) + colY * (0.5f * float(t.sy)) + colZ * t.bowGrip;
        out->tx = F[0] - grip.x, out->ty = F[1] - grip.y, out->tz = F[2] - grip.z;
        out->show = true;
        return true;
    }
    HeldPose pose = t.pose;
    const bool sights = gun;   // (a gun: always the look's frame -- aimed, or kGunLowReady down from it)
    if (sights) {
        Vec3 f = normalize(*look);
        if (!aiming) {   // (the low ready: the barrel dipped under the look)
            const Vec3 h0 = normalize(Vec3(f.x, 0.0f, f.z) + Vec3(1e-5f, 0.0f, 0.0f));
            const float el = std::asin(std::clamp(f.y, -1.0f, 1.0f)) - kGunLowReady;
            f = h0 * std::cos(el) + Vec3(0.0f, std::sin(el), 0.0f);
        }
        const Vec3 r = normalize(cross(f, Vec3(0.0f, 1.0f, 0.0f)));   // forward x up: his right (setRoomOpen)
        const Vec3 u = cross(r, f);
        B[0] = r.x, B[3] = r.y, B[6] = r.z;
        B[1] = u.x, B[4] = u.y, B[7] = u.z;
        B[2] = f.x, B[5] = f.y, B[8] = f.z;
    } else if (t.takes != Takes::Nothing) {
        // A TOOL POINTS OUT OF THE FIST, FORWARD (user 2026-10-15: "the tools for example are sticking out the back of
        // the hand"): the first-person pose turned in the hand's frame laid the haft along the forearm's front-to-back
        // with the head standing up beside the arm. A tool now has its OWN hold here, as Minecraft's: the haft forward
        // and kFistToolUp up out of the fist, its flat side to the side, an off-centre head (the axe's blade, the hoe's)
        // hanging down-forward -- roll -90 when the head is on the +x side of the haft (the hoe), +90 when on -x (the axe)
        pose.yaw = 0.0f;
        pose.pitch = -kFistToolUp;
        const float gxc = t.gripX >= 0.0f ? t.gripX : 0.5f * float(t.sx);
        pose.roll = gxc < 0.5f * float(t.sx) ? -1.5708f : 1.5708f;
    } else {
        pose.pitch += kFistTilt;
        if (std::string(t.name) == "oar" && oarAimed(t, F, out)) return true; else if (std::string(t.name) == "oar" && (gPaddleFlip > 0.0f || gCanoeOarWas != -2)) oarFlip(pose, gCanoeOarWas != -2 ? 1.0f : gPaddleFlip);   // (in the water -- oarAimed)
    }
    // the pose's three axes in the hand's frame -- HeldItem::xform's, word for word
    const float cy = cosf(pose.yaw), sy = sinf(pose.yaw);
    const float cp = cosf(pose.pitch), sp = sinf(pose.pitch);
    const float cr = cosf(pose.roll), sr = sinf(pose.roll);
    const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
    const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
    const Vec3 az(sy, -cy * sp, cy * cp);
    const Vec3 hr(B[0], B[3], B[6]), hu(B[1], B[4], B[7]), hf(B[2], B[5], B[8]);
    const auto dir = [&](const Vec3 &v) { return hr * v.x + hu * v.y + hf * v.z; };
    // (a bow that gets here -- no bow fist this frame -- is still drawn at its true size: see the bow's branch above)
    const float voxel = t.bow ? VOXEL_M : pose.scale * VOXEL_M;
    Vec3 colX = dir(ax) * voxel, colY = dir(az) * voxel, colZ = dir(ay) * voxel;   // width, height, depth
    // THE SPEAR POINTS WHERE HE LOOKS AS HE THROWS IT (user 2026-10-25: "fix the 3rd person throw spear animation"):
    // turned with the forearm, the hold tuned for the hanging arm laid it down his back once the arm was up over the
    // shoulder -- wound up and thrown (PlayerBody::spearHold) its length turns onto the look, the tip forward, the
    // way the first person's goes over the shoulder; let go again as the arm comes back
    const float jav = std::string(t.name ? t.name : "") == "stone spear" && look && lengthSq(*look) > 1e-8f
                          ? body.spearHold() : 0.0f;
    if (jav > 0.0f) {
        const Vec3 f = normalize(*look);
        Vec3 r = cross(f, Vec3(0.0f, 1.0f, 0.0f));
        r = lengthSq(r) > 1e-8f ? normalize(r) : Vec3(1.0f, 0.0f, 0.0f);
        const float k = jav * jav * (3.0f - 2.0f * jav);
        Vec3 y = colY * ((1.0f - k) / voxel) + f * k;
        y = lengthSq(y) > 1e-4f ? normalize(y) : f;   // (a hold pointing straight back: no half-way -- the look's)
        Vec3 x = colX * ((1.0f - k) / voxel) + r * k;
        x = x - y * dot(x, y);
        x = lengthSq(x) > 1e-4f ? normalize(x) : normalize(cross(y, Vec3(0.0f, 1.0f, 0.0f)) + Vec3(1e-4f, 0.0f, 0.0f));
        colX = x * voxel, colY = y * voxel, colZ = cross(x, y) * voxel;
    }
    out->m[0] = colX.x, out->m[1] = colY.x, out->m[2] = colZ.x;
    out->m[3] = colX.y, out->m[4] = colY.y, out->m[5] = colZ.y;
    out->m[6] = colX.z, out->m[7] = colY.z, out->m[8] = colZ.z;
    // (at its HANDLE across and deep -- Tool::gripX -- not the box's middle: a hoe's haft is its first column)
    const float gx = t.gripX >= 0.0f ? t.gripX : 0.5f * float(t.sx), gz = t.gripZ >= 0.0f ? t.gripZ : 0.5f * float(t.sz);
    // (a tool by the END of its haft -- one voxel up, the haft's end flush with the back of the fist, nothing behind it)
    const float gy = t.gripY >= 0.0f ? t.gripY
                     : (!sights && t.takes != Takes::Nothing) ? std::min(1.0f, kFistGrip * float(t.sy)) : kFistGrip * float(t.sy);
    Vec3 grip = colX * gx + colY * gy + colZ * gz;
    if (gun) {
        // THE GUN BY ITS REAR: of its three axes the one along the look is the barrel -- the fist kGunGripBack of its
        // length from the back end (the end AWAY from the look), the other two at their middles; the line a little low
        const Vec3 f = normalize(*look);
        const Vec3 cols[3] = {colX, colY, colZ};
        const float n[3] = {float(t.sx), float(t.sy), float(t.sz)};
        int along = 0;
        float best = -1.0f;
        for (int a = 0; a < 3; ++a) {
            const float d = std::fabs(dot(normalize(cols[a]), f));
            if (d > best) best = d, along = a;
        }
        float g[3] = {0.5f * n[0], 0.5f * n[1], 0.5f * n[2]};
        g[along] = dot(cols[along], f) > 0.0f ? kGunGripBack * n[along] : (1.0f - kGunGripBack) * n[along];
        grip = colX * g[0] + colY * g[1] + colZ * g[2] + Vec3(0.0f, kGunDrop, 0.0f);
    }
    out->tx = F[0] - grip.x, out->ty = F[1] - grip.y, out->tz = F[2] - grip.z;
    out->show = true;
    return true;
}

// THE HEADROOM GUARD'S STATE -- see the guard in the frame's VRAM block. File scope
// so a live reload could add it (blink refuses a new static inside a function).
// F5'S FREE LOOK (user 2026-10-12: "let me press c when in f5 to observe around the player model"): while C is held in
// an outside view the mouse swings the CAMERA round him and he keeps the look he had -- the facing, the walk, the aim --
// Minecraft's freelook; let go and the camera is back behind him. The mouse still turns yaw_/pitch_ (app_capture);
// each frame, before processInput, that turn is moved into the orbit and the look put back.
static struct {
    bool on = false;
    float yaw = 0.0f, pitch = 0.0f;   // the look held while C is down
    float oy = 0.0f, op = 0.0f;       // the orbit, added to it for the camera
} gFreeLook;
bool bareArmVox(const std::string &dir, VoxModel *out);   // app_load.cpp: the body's right arm as the empty hand
bool v2SoftPointerOn();   // app_capture.cpp: the game draws the menu pointer itself (Falcor patch 18)
bool v2HelpIsOpen();      // ui/app_hud.cpp: the /help list is up under the T box
static std::chrono::steady_clock::time_point gAmbT[7];   // (the ambience stage's first part, by its calls -- V2_HITCH_LIVE)
static double gLapWas[32] = {};   // (V2_HITCH_LIVE: the lap sums at the last frame's start)
static bool gIndoorsAudio = false;   // standing in a building or a placed cabin (the calls' walls and the room reverb)
static int gGuardR = 0;   // the full-detail disc it has pulled in to; 0 the whole ring
static double gGuardAt = -1e9, gGuardRoomSince = -1e9;
// ...and how fast the room is going (GB/s, smoothed), from the last reading -- the
// guard looks AHEAD with it (2026-10-08, item 3 of "do all 4")
static double gGuardPrevT = -1e9, gGuardSlope = 0.0;
static float gGuardPrevRoom = 0.0f;

// ---------------------------------------------------------------------------
// THE FRAME-RATE WATCH (user 2026-10-05: "can you investigate into why the
// frames get cut in half randomly and stay there?"). Always on, into the log:
// a line every 10 s, and a PERF DROP line the moment the shown rate falls to
// under 65% of the half minute before it and stays there 3 s -- with what
// tells the causes apart: frame generation switching itself off (rendered
// steady, shown halved), the GPU slowing (rendered halved -- VRAM over its
// budget is the usual one, see v2-optimisation-pass-2026-10-04), the window
// losing the foreground or being covered.
// ---------------------------------------------------------------------------
namespace {
struct PerfSample {
    float shown, rendered;
};
// THE PACING, MEASURED IN THE REAL GAME (user 2026-10-06: "can you fix uneven
// frames"). A headless run cannot show it: a hidden window presents one frame
// of two and Reflex paces it against the refresh, which snapped every frame to
// 16.7 or 33 ms -- a pattern of the test, not of the game. So every rendered
// frame's period goes in here, and the perf line every 10 s says how even
// they were: the median, p90 and p99, and how many ran over 1.5x the median.
std::vector<float> &pacePeriods() {
    static std::vector<float> v;
    return v;
}
void pacePush(float ms) {
    if (ms > 0.0f && ms < 1000.0f) pacePeriods().push_back(ms);
}
std::string paceLine() {
    std::vector<float> v;
    v.swap(pacePeriods());
    if (v.size() < 10) return "";
    std::sort(v.begin(), v.end());
    const float med = v[v.size() / 2];
    size_t over = 0;
    for (float x : v) over += x > 1.5f * med ? 1u : 0u;
    char b[160];
    std::snprintf(b, sizeof b, " | frames %.1f ms median, p90 %.1f, p99 %.1f, %zu of %zu over 1.5x (%.1f%%)", med,
                  v[v.size() * 9 / 10], v[std::min(v.size() - 1, v.size() * 99 / 100)], over, v.size(),
                  100.0 * double(over) / double(v.size()));
    return b;
}
template <class Info>
void perfWatch(float shown, float rendered, float gpuWaitMs, const Info &info) {
    static std::vector<PerfSample> ring;   // one every 0.5 s, the last minute
    static int sinceLine = 0;
    static bool inDrop = false;
    static int dropTicks = 0;
    static float dropBase = 0.0f, dropBaseR = 0.0f;
    ring.push_back({shown, rendered});
    if (ring.size() > 120) ring.erase(ring.begin());
    auto median = [](std::vector<float> v) {
        if (v.empty()) return 0.0f;
        std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
        return v[v.size() / 2];
    };
    const size_t n = ring.size();
    float recent = 0.0f, recentR = 0.0f;
    const size_t k = std::min<size_t>(6, n);
    for (size_t i = n - k; i < n; ++i) recent += ring[i].shown, recentR += ring[i].rendered;
    recent /= float(std::max<size_t>(1, k)), recentR /= float(std::max<size_t>(1, k));
    if (++sinceLine >= 20) {
        sinceLine = 0;
        std::printf("perf: rendered %.0f/s, shown %.0f/s, gpu wait %.1f ms | %s%s\n", recentR, recent, gpuWaitMs,
                    info().c_str(), paceLine().c_str());
        std::fflush(stdout);
    }
    if (n < 40) return;   // 20 s of history before judging anything
    std::vector<float> base, baseR;
    for (size_t i = n >= 60 ? n - 60 : 0; i + 12 < n; ++i) base.push_back(ring[i].shown), baseR.push_back(ring[i].rendered);
    const float b = median(base), bR = median(baseR);
    if (!inDrop && b > 20.0f && recent < 0.65f * b) {
        inDrop = true, dropTicks = 0, dropBase = b, dropBaseR = bR;
        std::printf("PERF DROP: shown %.0f -> %.0f/s, rendered %.0f -> %.0f/s (%s), gpu wait %.1f ms | %s\n", b, recent, bR,
                    recentR,
                    recentR > 0.8f * bR ? "RENDERING HELD -- only the SHOWN rate fell: frame generation or presentation"
                                        : "RENDERING FELL -- the GPU or CPU is slower",
                    gpuWaitMs, info().c_str());
        std::fflush(stdout);
    } else if (inDrop) {
        ++dropTicks;
        if (recent > 0.85f * dropBase) {
            std::printf("perf recovered after %.1f s: shown %.0f/s, rendered %.0f/s | %s\n", 0.5f * float(dropTicks), recent,
                        recentR, info().c_str());
            std::fflush(stdout);
            inDrop = false;
        } else if (dropTicks % 20 == 0) {
            std::printf("perf STILL DOWN %.0f s: shown %.0f/s (was %.0f), rendered %.0f/s (was %.0f), gpu wait %.1f ms | %s\n",
                        0.5f * float(dropTicks), recent, dropBase, recentR, dropBaseR, gpuWaitMs, info().c_str());
            std::fflush(stdout);
        }
    }
}
}   // namespace

#if V2_LIVE
// -- THE FRAME, GUARDED (2026-10-08): a crash in reloaded code undoes that
// reload and this frame is dropped -- not the game. See frameBody's note in
// app_frame.inl and v2::liveGuardedCall.
void ForestApp::onFrameRender(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
    v2::frameBeat();   // (the freeze watch's heartbeat -- crashlog.h)
    struct Call { ForestApp *app; Falcor::RenderContext *ctx; const Falcor::ref<Fbo> *target; } call{this, ctx, &target};
    if (!v2::liveGuardedCall([](void *p) { auto *c = static_cast<Call *>(p); c->app->frameBody(c->ctx, *c->target); }, &call))
        v2::liveFaultCaught("frame");
}

void ForestApp::liveRestart() {
    v2::liveResumeWrite(nowSeconds(), player_.pos.x, player_.pos.z, yaw_, pitch_, float(clock_.tday), player_.fly, true);
    std::printf("live: restart asked for -- back at %.0f, %.0f after the rebuild%c", player_.pos.x, player_.pos.z, 10);
    std::fflush(stdout);
    v2::gLiveExitCode = 75;
    askShutdown(75);
}

void ForestApp::frameBody(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
#else
void ForestApp::onFrameRender(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) {
#endif
    // THE FRAME'S STREAMING SLICE (platform/framebudget.h): limited once the game is on screen, not while it loads
    gFrameBudget.begin(bootShown_);
    v2::sampleprof::frameMark();   // (V2_SAMPLE_PROF + V2_SAMPLE_HITCH: the frames timed, the spikes' samples kept -- 11-23)
    // the mouse taken when the load ends -- see "THE MOUSE IS IN THE GAME" below
    // (a static, not a member: blink reloads this function while the game runs)
    static double bootCaptureUntil = 0.0;
    static constexpr double kBootCaptureS = 10.0;
    static bool frontAtClick = false;   // (a preload's load end, put off to the click -- see A PRELOAD TAKES NOTHING)
    {
        static int traced = 0;   // the first frames' cost -- see --load-trace
        if (traced < 3) {
            ++traced;
            v2::loadMark(traced == 1 ? "first frame entered" : traced == 2 ? "second frame entered" : "third frame entered");
            // --warm-shaders: two frames rendered = every program compiled and in .shadercache
            if (traced == 3 && opt_.warmShaders) {
                std::printf("v2: shaders warm -- quitting (--warm-shaders)\n");
                std::fflush(stdout);
                askShutdown(0);
                return;
            }
        }
        // -- THE LOADING SCREEN GOES WHEN THE WORLD IS IN, NOT ON FRAME 2
        //    (user 2026-09-29: "the initial loadtime is not long enough
        //    when generating the chunks. when I spawn in initially, the
        //    chunks are still loading") -------------------------------
        //
        // Boot primes only kBootPrimeR chunks (see app_load) and hands the
        // rest of the disc and the whole far ring to the streamer -- which
        // used to happen with the player already looking at it. So the
        // splash stays up and the window hidden while the frames run and
        // the streamer works, until every chunk of the ring is resident
        // and nothing near or far is still being meshed, then
        // kBootSettleS more (the [G] hop's settle). kBootHoldMaxS caps it.
        // Only while the splash is up: a test or --background run has
        // none, and goes on frame 2 exactly as before.
        if (traced >= 2 && !bootShown_) {
            const double now = nowSeconds();
            if (bootHoldT0_ < 0.0) bootHoldT0_ = now;
            // THE LAST KEY TYPED ANYWHERE WHILE IT LOADS -- the "busy elsewhere" test below. The KEYBOARD only
            // (user 2026-10-27: the buy panel came up with the game behind and the fps low until a click):
            // GetLastInputInfo counts the mouse too, and a new player wiggling it over the loading screen was
            // "busy", so the window was never put in front. (VK 0x08 up: the mouse buttons are 0x01-0x06.)
            static double lastKeyAt = -1.0e9;   // (a static, not a member: blink reloads this function while the game runs)
            for (int vk = 0x08; vk <= 0xFE; ++vk)
                if (::GetAsyncKeyState(vk) & 0x8000) {
                    lastKeyAt = now;
                    break;
                }
            bool go = true;
            if (v2::Splash::get().active()) {
                // NO CHUNK RING SINCE THE TERRAIN WENT (2026-10-09): ringMissingAt
                // counted a disc of chunks nothing asks for any more, so the splash
                // sat at its end for kBootHoldMaxS (45 s) every launch. The clipmap
                // ground is built whole before the first frame.
                const int missing = 0;
                if (bootReadyT_ < 0.0 && missing == 0 && !world_.streamingBusy()) {
                    bootReadyT_ = now;
                    std::printf("v2: the world is resident %.2f s after the first frame\n", now - bootHoldT0_);
                    std::fflush(stdout);
                }
                // ...AND SETTLED, NOT A FIXED kBootSettleS (the boot pass, 2026-10-14: 2 s on every launch): the
                // compass's test -- the ground built, the mesh's queue empty, the regions in, the grass picked -- for
                // 8 frames running; kBootSettleS is the most it waits now
                static int settledRun = 0;
                const bool settled = clip_.settled && gmesh_.queued == 0 && trees_.pendingRegions == 0 && trees_.grassReady();
                settledRun = (bootReadyT_ >= 0.0 && settled) ? settledRun + 1 : 0;
                // ...AND RUNNING SMOOTHLY (user 2026-11-23: "when I first spawn in, the fps is very low.... can you only let
                // the player spawn in when the fps is high"): "settled" came 2.7-4.7 s after the world was resident on every
                // launch, but the trees went on filling in finer (110-120 ms updates of 150-177k trees) and the far trees'
                // 1 GB structure was built in the first second shown -- 23 fps, frames to 168 ms, then 46-48. Now also the
                // last kSmoothN frames with no hitch: the slowest under kSmoothX x their median (+4 ms). The settle's cap
                // stays the most it waits (kBootSettleS, then kBootHoldMaxS). V2_BOOT_SMOOTH=0: settled alone, as before
                static const bool kWantSmooth = !(std::getenv("V2_BOOT_SMOOTH") && std::atoi(std::getenv("V2_BOOT_SMOOTH")) == 0);
                constexpr size_t kSmoothN = 45;
                constexpr double kSmoothX = 1.6;
                static std::vector<double> frameDt;
                static double lastFrameAt = -1.0;
                if (lastFrameAt >= 0.0) {
                    frameDt.push_back(now - lastFrameAt);
                    if (frameDt.size() > kSmoothN) frameDt.erase(frameDt.begin());
                }
                lastFrameAt = now;
                bool smooth = !kWantSmooth;
                double smMed = 0.0, smWorst = 0.0;
                if (frameDt.size() >= kSmoothN) {
                    std::vector<double> s = frameDt;
                    std::sort(s.begin(), s.end());
                    smMed = s[s.size() / 2], smWorst = s.back();
                    smooth = smooth || smWorst < kSmoothX * smMed + 0.004;
                }
                go = (bootReadyT_ >= 0.0 && ((settledRun >= 8 && smooth) || now - bootReadyT_ >= kBootSettleS)) ||
                     now - bootHoldT0_ >= kBootHoldMaxS;
                if (go && bootReadyT_ >= 0.0)
                    std::printf("v2: the loading screen goes %.2f s after the world was resident (%s; frames %.1f ms median, "
                                "slowest %.1f of the last %zu)\n", now - bootReadyT_,
                                (settledRun >= 8 && smooth) ? "settled and smooth" : "the cap", smMed * 1000.0, smWorst * 1000.0,
                                frameDt.size()), std::fflush(stdout);
                // ...AND AT THE CAP, WHAT WAS STILL UNSETTLED (the loading screen pass, 2026-10-25: every run.bat launch
                // of the day went at the cap -- which of the four keeps it up)
                if (go && bootReadyT_ >= 0.0 && settledRun < 8)
                    std::printf("v2:   unsettled at the cap: ground %s, mesh queue %d, regions pending %d, grass %s\n",
                                clip_.settled ? "settled" : "BUILDING", int(gmesh_.queued), int(trees_.pendingRegions),
                                trees_.grassReady() ? "ready" : "NOT READY"), std::fflush(stdout);
                if (go && bootReadyT_ < 0.0)
                    std::printf("v2: the loading screen timed out with %d chunks still to come\n", missing);
            }
            if (go) {
                // (THE JET'S MODELS NOW, under the screen still up -- preloadVehicle: getting in was a 1.3-2.1 s freeze)
                if (clip_.ok && !opt_.spawnPlane) preloadVehicle("f16");
                bootShown_ = true;
                v2::loadMark("world resident, loading screen down");
                // THE FIRST FRAME HAS BEEN PRESENTED: the loading screen
                // fills its bar and goes (platform/splash.h).
                // LOADING.BAT -- THE LOADING SCREEN AND NOTHING ELSE (user 2026-12-09: "create me a loading.bat. it only
                // shows the loading screen" -> "just have the loading bar keep restarting when its done loading"):
                // V2_LOADING_LOOP=1 keeps the screen up with its bar filling over and over (Splash::loopBar); the game's
                // window is never shown and the game idles behind it (below). The screen's [X] ends it.
                const char *loadLoopEnv = std::getenv("V2_LOADING_LOOP");
                const bool loadLoop = loadLoopEnv && loadLoopEnv[0] == '1';
                if (loadLoop) {
                    v2::Splash::get().loopBar();
                    // ...the world behind it silent (its forest, water and birds would play under the screen). Its own
                    // LOCALAPPDATA (loading.bat), so the 0 is never saved into the player's settings
                    opt_.volume = 0.0f;
                    applyVolumes();
                    std::printf("v2: V2_LOADING_LOOP -- the load is done; the loading bar loops from here\n");
                    std::fflush(stdout);
                } else {
                    v2::Splash::get().finish();
                }
                // ...TO THE DISCOVERY TUNE (user 2026-10-26: "when the loading screeen is finished play the same sound
                // effect as the discovery tune") -- a launch somebody sees, never a test's
                if (!loadLoop && !opt_.background && opt_.shotPath.empty() && opt_.shotUi.empty()) toolSfx_.discovered();
                // THE GAME'S WINDOW, HIDDEN SINCE IT WAS MADE -- see
                // FALCOR_WINDOW_START_HIDDEN in main.cpp. It has a frame on
                // it now, so it comes up with the picture, not white.
                // (never a background run's: its window is invisible on purpose -- FALCOR_WINDOW_NO_SHOW --
                //  and this would put it in front of whoever is at the keyboard)
                if (!loadLoop && getWindow() && !opt_.background && opt_.shotPath.empty() && opt_.shotUi.empty()) {
                    HWND gw = (HWND)getWindow()->getApiHandle();
                    // WHERE THE PLAYER PUT THE LOADING SCREEN BY ITS TOP BAR (user 2026-11-04: the minimise / maximise /
                    // close bar on it -- platform/splash.h userPlace): minimised, the game comes up minimised (its saved
                    // frame its restore size, nobody's foreground taken); maximised or moved, the same below
                    const v2::Splash::UserPlace splashPlace = v2::Splash::get().userPlace();
                    if (gw && !::IsWindowVisible(gw) && splashPlace.minimized) {
                        ::ShowWindow(gw, SW_SHOWMINNOACTIVE);
                        std::printf("fg: the loading screen was minimised -- the game comes up minimised\n");
                    } else if (gw && !::IsWindowVisible(gw)) {
                        // (a preload shows without taking the focus -- A PRELOAD TAKES NOTHING: SW_SHOW activated it for the
                        //  moment before the voxelbit window hid it again)
                        ::ShowWindow(gw, v2::hush::on() ? SW_SHOWNOACTIVATE : SW_SHOW);
                        // ...AND PUT BACK WHERE IT WAS LEFT, AFTER THE SHOW (user 2026-10-12: "you keep opening
                        // my game to the left side ... remember the position of the screen when user exits"):
                        // both placements above ran on the HIDDEN window; showing it let the shell (and window
                        // managers like PowerToys) place it again -- the screen's left -- and that was saved
                        // on exit and came back every launch
                        restoreWindowPlacement();
                        if (splashPlace.maxed) {
                            ::ShowWindow(gw, SW_MAXIMIZE);
                        } else if (splashPlace.moved) {   // its visible frame onto the box (DWM's bounds leave out the borders)
                            RECT wr = {}, fb = {};
                            if (::GetWindowRect(gw, &wr) &&
                                ::DwmGetWindowAttribute(gw, DWMWA_EXTENDED_FRAME_BOUNDS, &fb, sizeof(fb)) == S_OK) {
                                const RECT &f = splashPlace.frame;
                                ::SetWindowPos(gw, nullptr, f.left + (wr.left - fb.left), f.top + (wr.top - fb.top),
                                               (f.right - f.left) + (wr.right - wr.left) - (fb.right - fb.left),
                                               (f.bottom - f.top) + (wr.bottom - wr.top) - (fb.bottom - fb.top),
                                               SWP_NOZORDER | SWP_NOACTIVATE);
                            }
                        }
                        // A PRELOAD TAKES NOTHING (user 2026-12-18: "my mouse is sometimes stuck?"): the voxelbit window's
                        // hidden Arcade game (VOXELBIT_HUSH=1, platform/hush.h) finished its load out of sight and still came in
                        // front -- an Alt tap if Windows said no -- put the cursor on its middle and took the mouse, a game
                        // nobody could see holding it. Until the click: not in front, the cursor left alone, the mouse not
                        // taken; at the click, all three (below, frontAtClick)
                        if (v2::hush::on()) {
                            frontAtClick = true;
                            std::printf("fg: a preload -- not in front, the cursor left alone, until the voxelbit window's click\n");
                            std::fflush(stdout);
                        } else {
                        ::SetForegroundWindow(gw);
                        // ...AND REALLY IN FRONT (user 2026-10-26: "when the player first boots up the game, and the buy
                        // pop up happens. if they are not clicked into the game the game is unfocused and the fps is much
                        // lower"): Windows refuses SetForegroundWindow to a process that is not in front itself -- the
                        // game started by the launcher (which has no window) after a load of half a minute is one -- and
                        // a window behind presents only its rendered frames (frame generation off: the fps drop). Joined
                        // to the input of whatever IS in front for the call, it is allowed. Not over a player who is
                        // typing into another program this very moment.
                        // ...NOR OVER ONE WHO HAS BEEN, THESE FIVE SECONDS (user 2026-10-26: "when loading in the game it
                        // loads me into the asset editor": a second was not enough -- typing in another window as the load
                        // ended, the window came in front mid-word and the rest of the words went to the game: the I key
                        // opened the editor, F flew, the rod cast...). And for a moment after, keys are not acted on
                        // (fgKeysHeldUntil_, the key handler).
                        if (::GetForegroundWindow() != gw) {
                            HWND fg = ::GetForegroundWindow();
                            const bool busyElsewhere = fg && nowSeconds() - lastKeyAt < 5.0;   // (keys, not the mouse)
                            if (!busyElsewhere) {
                                const DWORD me = ::GetCurrentThreadId(), fgThread = fg ? ::GetWindowThreadProcessId(fg, nullptr) : 0;
                                const bool joined = fgThread && fgThread != me && ::AttachThreadInput(me, fgThread, TRUE);
                                ::BringWindowToTop(gw);
                                ::SetForegroundWindow(gw);
                                ::SetActiveWindow(gw);
                                if (joined) ::AttachThreadInput(me, fgThread, FALSE);
                                // ...AND IF WINDOWS STILL SAID NO, AN ALT TAP FIRST (user 2026-10-27: "could you just
                                // automatically load the players cursor into the game upon launch?"): the foreground lock
                                // gives way to the process that made the last input, and the tap makes it ours. Its two
                                // keys land inside fgKeysHeldUntil_ below, so the game acts on neither.
                                if (::GetForegroundWindow() != gw) {
                                    INPUT alt[2] = {};
                                    alt[0].type = alt[1].type = INPUT_KEYBOARD;
                                    alt[0].ki.wVk = alt[1].ki.wVk = VK_MENU;
                                    alt[1].ki.dwFlags = KEYEVENTF_KEYUP;
                                    ::SendInput(2, alt, sizeof(INPUT));
                                    ::SetForegroundWindow(gw);
                                }
                                // ...THE CURSOR ONTO IT, mid-window (the buy panel's middle), as the player's click would
                                // have left it -- the panel keeps the pointer free; an unlocked game takes it below
                                if (::GetForegroundWindow() == gw) {
                                    RECT rc;
                                    if (::GetClientRect(gw, &rc)) {
                                        POINT mid = {(rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2};
                                        ::ClientToScreen(gw, &mid);
                                        ::SetCursorPos(mid.x, mid.y);
                                    }
                                }
                                fgKeysHeldUntil_ = nowSeconds() + 1.0;
                            }
                            std::printf("fg: the window %s in front after the load%s\n",
                                        ::GetForegroundWindow() == gw ? "IS" : "is NOT", busyElsewhere ? " (the player is busy elsewhere)" : "");
                            std::fflush(stdout);
                        }
                        }   // (A PRELOAD TAKES NOTHING)
                    }
                }
                if (!frontAtClick) bootCaptureUntil = now + kBootCaptureS;   // ...and the mouse with it -- see below
            }
        }
    }
    // THE MOUSE IS IN THE GAME WHEN THE LOAD ENDS (2026-10-06, user: "make the
    // cursor automatically be in the game on launch, vs right now I have to
    // click in"). For kBootCaptureS after the loading screen goes, the first
    // frame the game's window is the one in front -- and no menu is up -- takes
    // the cursor, as a click would. Only then: a player who went to another
    // window while it loaded is not pulled back, and nothing is taken later.
    // setCapture refuses a scripted (--background) run by itself.
    // (A PRELOAD TAKES NOTHING, until the click: once the voxelbit window has said so -- hush off -- and laid the game on its
    //  panel -- visible -- the game comes in front, joined to the window's input for the call, and the mouse is taken as above)
    if (frontAtClick && !v2::hush::on()) {
        HWND gw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
        if (gw && ::IsWindowVisible(gw)) {
            frontAtClick = false;
            if (::GetForegroundWindow() != gw) {
                HWND fg = ::GetForegroundWindow();
                const DWORD me = ::GetCurrentThreadId(), fgThread = fg ? ::GetWindowThreadProcessId(fg, nullptr) : 0;
                const bool joined = fgThread && fgThread != me && ::AttachThreadInput(me, fgThread, TRUE);
                ::BringWindowToTop(gw);
                ::SetForegroundWindow(gw);
                if (joined) ::AttachThreadInput(me, fgThread, FALSE);
            }
            bootCaptureUntil = nowSeconds() + kBootCaptureS;
            std::printf("fg: the voxelbit window's click -- the game %s in front, the mouse to it\n",
                        ::GetForegroundWindow() == gw ? "IS" : "is NOT");
            std::fflush(stdout);
        }
    }
    if (bootCaptureUntil > 0.0) {
        HWND gw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
        if (nowSeconds() > bootCaptureUntil) {
            bootCaptureUntil = 0.0;
        } else if (gw && ::GetForegroundWindow() == gw && !::IsIconic(gw) && !looking_ && !menuOpen_ && !pauseOpen_ &&
                   !v2::licenseUnlock().blocking()) {   // (the buy panel keeps the pointer: drawBuyPanel)
            setCapture(true);
            bootCaptureUntil = 0.0;
        }
    }
    // MINIMISED, THE GAME STEPS ASIDE (2026-10-06, "when I record a video, then
    // come back into the game, my game lags hard"): it went on rendering ~57
    // frames a second behind the player the take was being watched in, on the
    // same GPU. ~30 a second while nothing can see it; not while a take is
    // recording (its clock wants frames), never in a scripted run.
    if (!opt_.background && !recorder_.recording()) {
        HWND hw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
        if (hw && ::IsIconic(hw)) std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    // ...AND BEHIND LOADING.BAT'S LOOPING BAR, ALL BUT ASLEEP (V2_LOADING_LOOP=1): its window is never shown, so ten frames
    // a second -- the GPU is the splash's and the rest of the machine's
    if (bootShown_ && v2::Splash::loopBar_.load()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto hitchT0 = std::chrono::steady_clock::now();
    // -- V2_HITCH_LIVE=<ms> (user 2026-11-24: "is it possible for you to monitor the game as Im playing it to identify the
    //    hitching?" -> "yes"): every frame over <ms> AND 1.8x the recent ones, one line as it happens -- the clock, the
    //    frame, the far trees' builds (the 11-24 suspect: frames since the last), the speed, and the last frame's split
    //    (segFrame_, read before segBegin resets it). Text only: no profiler, nothing on screen ------------------------------
    {
        static const double kLiveMs = std::getenv("V2_HITCH_LIVE") ? std::atof(std::getenv("V2_HITCH_LIVE")) : 0.0;
        static std::chrono::steady_clock::time_point prevT0{};
        static double ema = 0.0;
        static uint64_t farWas = 0;
        static int farFrame = -100000;
        static Vec3 posWas{0.0f, 0.0f, 0.0f};
        if (kLiveMs > 0.0) {
            const uint64_t farNow = world_.farBuildsDone();
            if (farNow != farWas) farWas = farNow, farFrame = frameTick_;
            if (prevT0.time_since_epoch().count() != 0 && bootShown_) {
                const double wall = std::chrono::duration<double, std::milli>(hitchT0 - prevT0).count();
                if (wall > kLiveMs && wall > 1.8 * ema && ema > 0.0) {
                    const Vec3 d = pos_ - posWas;
                    const float spd = std::min(9999.0f, std::sqrt(d.x * d.x + d.z * d.z) / float(std::max(wall, 1.0) * 0.001));
                    const std::time_t tt = std::time(nullptr);
                    std::tm lt{};
                    localtime_s(&lt, &tt);
                    char sp[32];   // (a re-base or a teleport moves the eye kilometres in a frame: "jump", not a speed)
                    if (spd > 1500.0f) std::snprintf(sp, sizeof sp, "jump");
                    else std::snprintf(sp, sizeof sp, "%.0f m/s", double(spd));
                    std::printf("hitch: %02d:%02d:%02d  %.0f ms (recent %.0f) | far build %d frames ago | %s%s |", lt.tm_hour,
                                lt.tm_min, lt.tm_sec, wall, ema, frameTick_ - farFrame, sp,
                                car_.on ? " (vehicle)" : player_.fly ? " (flying)" : "");
                    for (int k = 0; k < int(kSegCount); ++k)
                        if (segFrame_[k] >= 2.0) std::printf("  %s %.1f", kSegName[k], segFrame_[k]);
                    // ...AND THE STAGES BY THEIR NAMED PARTS (the lap timers -- life's populations, pre's ground and
                    // trees, publish's parts), the last frame's, 3 ms and up
                    std::printf("  ||");
                    for (int k = 0; k < int(kLapCount); ++k) {
                        const double lapMs = lapSum_[k] - gLapWas[k];
                        if (lapMs >= 3.0) std::printf("  %s %.1f", kLapName[k], lapMs);
                    }
                    std::printf("%c", 10);
                    std::fflush(stdout);
                }
                ema = ema <= 0.0 ? wall : 0.95 * ema + 0.05 * std::min(wall, 3.0 * ema);
            }
            for (int k = 0; k < int(kLapCount); ++k) gLapWas[k] = lapSum_[k];   // (the next frame's laps from here)
            posWas = pos_;
        }
        prevT0 = hitchT0;
    }
    {   // the last frame's waits, for dynamic resolution, before the split resets
        double busy = 0.0;
        for (int s = 0; s < int(kSegCount); ++s)
            if (s != kSegPre && s != kSegPresent) busy += segFrame_[s];
        dynres_.notePrevFrame(segFrame_[kSegPresent], busy);
    }
    segBegin();   // see CpuSeg -- the frame split at its block boundaries
    lapBegin();   // (...and "pre" by its parts -- kLapPreHead on)
    world_.frameMark();   // SampleApp ends this device frame -- see World::endDeviceFrameIfDue
    hPhys_ = hLife_ = hPub_ = hDebris_ = 0.0;
    // APPLIED A SECOND TIME, ON THE FIRST FRAME ONLY. onLoad runs before
    // the swapchain is sized and before the window is shown, and anything
    // that happens in between -- Falcor's own sizing, a DPI change, the
    // shell placing the window -- lands after the first attempt and undoes
    // it. Re-applying once here is after all of that and still long before
    // a person could have moved the window themselves.
    if (!placedTwice_ && !opt_.background) {
        placedTwice_ = true;
        restoreWindowPlacement();
        // ...AND ONLY THEN FULLSCREEN, if this launch wants it (the
        // installed game -- see Options::fullscreen). After the last
        // placement, so nothing moves the window back out of it.
        if (opt_.fullscreen) applyFullscreen(true);
    }
    if (opt_.outGiven) return;

    // BEFORE ANYTHING IS DRAWN INTO IT. The target still holds the previous
    // frame at this point -- blitted, crosshaired and with the GUI composed
    // over it -- and that whole frame is what an interface has to be judged
    // on. Falcor does not clear it between frames, which is what makes this
    // possible at all.
    if (!opt_.shotUi.empty() && shotFrames_ >= opt_.shotFrame && target->getWidth() > 0) {
        // SYNCHRONOUSLY, and that last argument is the whole of it:
        // Falcor's captureToFile defaults to async = true, which hands the
        // PNG to the Threading pool and returns -- and the next line here
        // shuts the process down. The write was always a race and it is now
        // a certainty, because onShutdown ends in _Exit (see app_window.inl,
        // and the minute-long quit it was added for). The flag reported
        // "wrote ..." and left no file.
        target->getColorTexture(0)->captureToFile(0, 0, opt_.shotUi,
                                                  Falcor::Bitmap::FileFormat::PngFile,
                                                  Falcor::Bitmap::ExportFlags::None,
                                                  /*async=*/false);
        std::printf("v2: wrote %s at %ux%u (window, with the interface)\n",
                    opt_.shotUi.c_str(), target->getWidth(), target->getHeight());
        std::fflush(stdout);
        askShutdown(0);
        return;
    }

    // -- Reflex, and the frame it is pacing --------------------------
    //
    // THE MARKERS ARE NOT TELEMETRY. Reflex decides when to release the CPU
    // to start the next frame, and it decides it from these: how long
    // simulation took, when present happened, how far ahead of the GPU the
    // CPU is running. Without them Reflex is inert, and DLSS Frame
    // Generation -- which refuses to run without Reflex -- has nothing to
    // pace the generated frame against.
    //
    // newFrame() first, because everything below is attributed to the frame
    // index it hands out.
    // NO markPresentEnd ANYWHERE, deliberately, and matching v6.
    //
    // The present window is opened with markPresentStart and closed by
    // STREAMLINE, inside the interposer that owns the swapchain, when the
    // real Present happens. Closing it by hand from here reports a present
    // that ended before the generated frame was inserted -- which is the
    // one thing Reflex is pacing against.
    // DLSS-G'S OWN COUNTERS, read here and nowhere else: before this frame
    // starts and just after the previous present finished, which is the
    // only point they describe a completed frame.
    sl_.pollFrameGenState();
    {
        HWND hwP = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
        sl_.setFront(!hwP || ::GetForegroundWindow() == hwP);
    }
    // WHAT WAS ACTUALLY PRESENTED, counted here because nothing else can
    // see it. framesPresented() is DLSS-G's own count for the frame just
    // finished -- 1 means it presented only the rendered frame, 2 means it
    // inserted one of its own. Everything above that first one is a frame
    // the engine never drew.
    {
        // (...or AMD's swap chain's own count, when AMD frame generation runs -- render/fsr.h, fsrfg)
        const int presented = fsrfg::ready() ? fsrfg::presentsSinceLastCall() : sl_.framesPresented();
        if (presented > 1) {
            generatedTotal_ += uint64_t(presented - 1);
            generatedThisSecond_ += presented - 1;
        }
        presentedTotal_ += uint64_t(presented > 0 ? presented : 1);
    }
    sl_.newFrame();
    sl_.markSimulationStart();

    const auto now = std::chrono::steady_clock::now();
    // Clamped so one slow frame cannot teleport the camera, but not so
    // tightly that movement stalls when the tracer is having a bad time.
    const float wallDt =
        minf(0.25f, float(std::chrono::duration<double>(now - lastTime_).count()));
    lastTime_ = now;
    // A scripted capture SIMULATES on a fixed step -- see the note on
    // shotDt -- but it is still measured on the wall clock. Letting the
    // frame rate be derived from the simulated step would make --stats
    // report 1/shotDt forever, which is the one number in that line nobody
    // could use.
    const float dt = opt_.shotPath.empty() ? wallDt : opt_.shotDt;

    // THE SCREEN SWITCHING OFF IS NOT PART OF THE SIMULATION, so it is
    // stepped here on the WALL clock rather than in processInput on the
    // scaled one -- a slowed or scripted game should still take exactly as
    // long to go dark.
    // AND NOTHING AFTER IT IF THE WINDOW IS GOING. See tickQuit: shutdown
    // tears the window down synchronously, and every line below this one
    // still talks to the device -- World::update drains compactions and
    // reads a query back, which is what the crash stack names.
    if (tickQuit(wallDt)) return;

    // -- THE VIDEO EDITOR, AND NOTHING ELSE (user 2026-11-16: "the playback on the video is laggy. not smooth at all") --
    // The editor covers the screen and the world is held still under it (Tracer::frozen, below) -- but the rest of the
    // frame still ran: the life, the streaming, the physics, the top level, ~15 ms of main thread for a world nobody can
    // see or move in, and the editor could only draw a take's 60 frames a second at the 35-45 that left. So once frame
    // generation is off (the full frame below switches it off on the editor's first frame -- fgWant), a frame under the
    // editor is the last picture, the editor's own decode and sound, and the interface over it. The world's clock waits
    // with it. V2_EDIT_LIVE=1: the whole frame, as before
    {
        static const bool kEditLive = std::getenv("V2_EDIT_LIVE") != nullptr;
        if (videoEdit_.isOpen() && !kEditLive && sl_.frameGeneration() == FrameGen::Off && !fsrfg::ready() &&
            target->getWidth() > 0 && target->getHeight() > 0 && tracer_.display()) {
            segEnd(kSegPre);
            ctx->blit(tracer_.display()->getSRV(), target->getRenderTargetView(0),
                      Falcor::uint4(0, 0, uint32_t(tracer_.displayWidth()), uint32_t(tracer_.displayHeight())));
            const double nowSecE = std::chrono::duration<double>(now.time_since_epoch()).count();
            videoEdit_.tick(ctx, nowSecE);
            tickEditArgs();
            segEnd(kSegTail);
            return;
        }
    }

    // -- THE WEATHER'S OWN CLOCK ------------------------------------
    //
    // ON THE WALL, NOT ON THE SIM. A flake's fall is a LOOK, and scrubbing
    // time with the arrow keys or pausing the day should not stop it --
    // the same reasoning the recorder's clock uses. See V6Params::snowTime.
    //
    // WRAPPED ON A WHOLE NUMBER OF CELLS. The fall is frac() of the clock
    // scaled by the cell, so any wrap that is not a multiple of the cell
    // time makes every flake in the sky jump at once. 4096 cells is about
    // half an hour at the fall speed and is exact in a float.
    snowClock_ = std::fmod(snowClock_ + double(wallDt), 4096.0 * 0.5);
    tracer_.snowTime = float(snowClock_);
    tracer_.snowStep = maxf(1.0f / 240.0f, wallDt);
    // ONE SWITCH FOR BOTH HALVES. The settings row sets VoxelTerrain::
    // snowOn, which is the blanket on the ground; this is the same answer
    // read for the sky, so it cannot be snowing with nothing settling or
    // lying with nothing falling.
    tracer_.snowFall = world_.terrain.snowOn ? 1.0f : 0.0f;

    // -- ...AND IT SETTLES ----------------------------------------
    //
    // (user 2026-09-20: "the snow should accumulate on the ground like in
    //  v1.")
    //
    // VoxelTerrain::snowLay is how much of the blanket has arrived, 0 to
    // 1. It walks up while it snows and back down when it stops, and
    // because it is TERRAIN -- it raises the column -- the world can only
    // be re-meshed when it actually changes by something the ground can
    // express. kSnowSteps of them over kSnowBuildSec.
    //
    // THE REBUILD IS THE COST AND IT IS WHY THIS IS STEPPED. Each step
    // restarts the mesher (the workers hold their own copy of the
    // generator) and streams the ring back in. Five of those over two
    // minutes is a blanket you watch arrive; sixty a second is not a
    // feature, it is a slideshow.
    {
        const float want = world_.terrain.snowOn ? 1.0f : 0.0f;
        const float rate = wallDt / kSnowBuildSec;
        snowLay_ = clampf(snowLay_ + (want > snowLay_ ? rate : -rate), 0.0f, 1.0f);
        // Quantised BEFORE the compare, so the test is "has the ground
        // changed" rather than "has the number changed".
        const int step = int(snowLay_ * float(kSnowSteps) + 0.001f);
        if (step != snowStep_) {
            snowStep_ = step;
            world_.terrain.snowLay = float(step) / float(kSnowSteps);
        }
    }
#if V2_LIVE
    // -- WHERE YOU ARE, FOR A RESTART OR A CRASH (2026-10-08) -- every 2 s once
    // you are playing; never in a scripted run (it would overwrite the
    // player's). See v2::liveResumeWrite and run.bat.
    if (bootShown_ && !opt_.background)
        v2::liveResumeWrite(nowSeconds(), player_.pos.x, player_.pos.z, yaw_, pitch_, float(clock_.tday), player_.fly, false);
    // -- A SAVED SHADER, RECOMPILED IN PLACE (user 2026-10-04: "make it
    // live") -- see liveShadersSync. Falcor's reload (our patch 9) keeps the
    // running shader when the new one fails, and says why.
    // (ONLY UNDER BLINK since 2026-11-06: the recompile runs on the frame and froze the vr showcase long enough to be
    //  ended as hung -- "exit code 1", twice. vr.bat runs without blink now; run.bat keeps it)
    if (__blink_rollback != nullptr && v2::liveShadersSync(nowSeconds()) > 0) {
        const auto t0 = std::chrono::steady_clock::now();
        const bool any = getDevice()->getProgramManager()->reloadAllPrograms(false);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const std::string err = falcorShaderReloadError();
        char line[200];
        if (!err.empty()) {
            const size_t cut = err.find(char(10));
            std::printf("live: shader reload kept the old shader --%c%s%c", 10, err.c_str(), 10);
            std::snprintf(line, sizeof line, "shader error - old shader kept (%s)",
                          err.substr(0, (cut == std::string::npos || cut > 90) ? 90 : cut).c_str());
            v2::liveNotice(line, false);
        } else {
            std::printf("live: shaders recompiled in %.0f ms%c", ms, 10);
            std::snprintf(line, sizeof line, any ? "shaders reloaded" : "shader saved (nothing uses it)");
            v2::liveNotice(line, true);
        }
        std::fflush(stdout);
    }
    // -- A RE-BAKED OR RECOLOURED ANIMAL, LOADED AGAIN (same day) -- the
    // life folder is watched on its own thread (liveLifeWatchStart); once
    // it has been quiet for 1.5 s, every species in a changed folder is
    // re-read by Bunnies::reloadLifeDir.
    v2::liveLifeWatchStart(opt_.birdDir);
    for (const std::string &dir : v2::liveLifeTake(1500)) {
        const auto t0 = std::chrono::steady_clock::now();
        std::printf("live: life folder changed -- %s\n", dir.c_str());
        std::fflush(stdout);
        // ...the land's (Bunnies) and the water's (LakeLife: the reef, the dolphin)
        // -- AS ONE BATCH, LIKE THE BOOT (2026-10-08, "faster, smoother reloads"):
        //    each frame model used to build its structure with a full GPU round
        //    trip and upload every material table on its own -- the bear's 156
        //    models were a 3951 ms freeze. Between begin and end they are recorded
        //    and land compacted in one drain, the materials in one upload; end
        //    re-points the flyer band at the compacted ones (see World::
        //    beginFlyerBatch). Nothing writes a flyer instance in between.
        world_.beginFlyerBatch();
        const int n = bunnies_.reloadLifeDir(world_, dir) + lake_.reloadLifeDir(world_, opt_.birdDir, dir);
        world_.endFlyerBatch();
        // -- ...AND THE NEW FRAMES GET THEIR COLOUR TABLES (user 2026-10-05: "now
        //    the iguanas colors are broken"). The palette is full, so a model's
        //    colours live in its own table, and tables were only handed out at
        //    load: a reloaded frame read its private ids out of the wood's and
        //    came up white, blue and orange. A top-up -- see assignModelTables.
        if (n > 0) world_.assignModelTables();
        if (n > 0) {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            char line[200];
            std::snprintf(line, sizeof line, "life reloaded: %s", dir.c_str());
            std::printf("live: %s reloaded in %.0f ms%c", dir.c_str(), ms, 10);
            v2::liveNotice(line, true);
            std::fflush(stdout);
        }
        // ...AND THE ASSET EDITOR'S ANIMAL, SHOWN AGAIN (user 2026-11-20: "if I want to make changes to the asset itself
        // that it compiles under blink"): asset.bat's cove loads its animal's strips itself (publishDeckCow) -- a changed
        // folder has it load them again, whichever animal is up (its clips, a family's members, a folder's own strips)
        if (deckCow()) deckAnimalShown_ = -1;
    }
    // -- A LAYOUT CHANGE, RESTARTED FOR YOU (user 2026-11-20: "can you make it compile with a layout change?"): blink
    // cannot patch code over objects built with the old layout (a member added, an array grown) and refuses the reload,
    // writing why to build-livelink-status.json ("restart_needed"). Read here once a second: a refusal for THIS game
    // (its game_pid), newer than the last one seen, says so in the corner and 1.5 s later does what Ctrl+F8 does --
    // liveRestart: the launcher rebuilds the whole exe and brings you back where you stood, facing the same way
    {
        static double nextLook = 0.0, restartAt = -1.0;
        static std::string seen;
        const double tNow = nowSeconds();
        if (restartAt > 0.0 && tNow >= restartAt) {
            restartAt = -1.0;
            liveRestart();
        } else if (restartAt < 0.0 && tNow >= nextLook) {
            nextLook = tNow + 1.0;
            static std::string path;
            if (path.empty()) {
                char exe[MAX_PATH] = {};
                GetModuleFileNameA(nullptr, exe, MAX_PATH);
                path = std::filesystem::path(exe).parent_path().parent_path().parent_path().string() + "\blink-status.json";
            }
            if (FILE *f = std::fopen(path.c_str(), "rb")) {
                char buf[4096] = {};
                const size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
                std::fclose(f);
                const std::string js(buf, n);
                const auto field = [&](const char *k) {
                    const std::string key = std::string("\"") + k + "\":";
                    size_t i = js.find(key);
                    if (i == std::string::npos) return std::string();
                    i += key.size();
                    if (i < js.size() && js[i] == '"') {
                        const size_t e = js.find('"', i + 1);
                        return e == std::string::npos ? std::string() : js.substr(i + 1, e - i - 1);
                    }
                    size_t e = i;
                    while (e < js.size() && js[e] != ',' && js[e] != '}') ++e;
                    return js.substr(i, e - i);
                };
                const std::string when = field("time"), why = field("restart_needed");
                if (field("result") == "refused" && !why.empty() && field("game_pid") == std::to_string(GetCurrentProcessId()) &&
                    when != seen) {   // (game_pid: a new one every launch, so an old refusal is never this game's)
                    seen = when;
                    restartAt = tNow + 1.5;
                    std::printf("live: blink refused a layout change (%s) -- restarting where you are%c", why.c_str(), 10);
                    std::fflush(stdout);
                    v2::liveNotice("layout change - restarting where you are", true);
                }
            }
        }
    }
    // -- A SOUND SAVED OR ADDED, HEARD (user 2026-11-20: "if I want to add or edit a sound make sure it compiles under
    // blink"): game\sound watched (liveSoundWatchStart); once quiet for 0.8 s the life's calls reload what changed and
    // what was missing (LifeSound::reloadChanged), the footfalls and the hooves load their banks again (Footsteps::open
    // closes and opens), and the corner says so
    v2::liveSoundWatchStart(opt_.soundDir);
    if (v2::liveSoundTake(800)) {
        const auto t0 = std::chrono::steady_clock::now();
        const int calls = lifeVoices_.reloadChanged(opt_.soundDir);
        const bool steps = feet_.open(audio_, opt_.soundDir);
        // ...AND THE BREATHING'S THREE LOOPS (user 2026-11-29: "find me a new breathing sound. better. only when running" --
        // the breath was only read at load, so a new take was not heard until a restart): opened again from their files,
        // as app_load opens them (Ambience::open stops the old first)
        if (breathIdle_.open(audio_, opt_.soundDir + "/player/breath_idle.wav", kBreathIdleGain * opt_.sfx))
            breathIdle_.setFade(kBreathFadePerSec, /*square=*/false);
        if (breathWalk_.open(audio_, opt_.soundDir + "/player/breath_walk.wav", kBreathWalkGain * opt_.sfx))
            breathWalk_.setFade(kBreathFadePerSec, /*square=*/false);
        if (breathRun_.open(audio_, opt_.soundDir + "/player/breath_run.wav", kBreathRunGain * opt_.sfx))
            breathRun_.setFade(kBreathFadePerSec, /*square=*/false);
        if (steps) applyVolumes();   // (its gain: the sfx and footsteps sliders -- applyVolumes)
        // ...AND THE VEHICLE'S LOOP (user 2026-12-07, a new canoe take: "make it compile with blink"): its kind forgotten, so
        // tickVehicleSound opens it again from its file on the next frame, in the seat
        vehSndKind_.clear();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        char line[160];
        std::snprintf(line, sizeof line, "sounds reloaded: %d call take(s)%s", calls, steps ? " + the footsteps" : "");
        std::printf("live: %s in %.0f ms%c", line, ms, 10);
        v2::liveNotice(line, true);
        std::fflush(stdout);
    }
#endif
    // [B] BUILD MODE -- the hologram follows the crosshair (or is put away)
    updateBuildHolo();

    clock_.advance(dt);
    // THE DECK DRIFTS ON THE DAY CYCLE CLOCK, NOT ON THE WALL CLOCK.
    //
    // dt * cycleSpeed is the amount of SIMULATED time this frame covered --
    // exactly the quantity DayNight::advance divides by DAY_SECONDS. So the
    // wind is whatever the sky is doing: at 1x it is identical to the wall
    // clock, at 32x the deck crosses the sky as fast as the sun does, and
    // pausing the cycle stops the weather with it instead of leaving clouds
    // sliding under a sun that has stopped.
    //
    // SIGNED, because cycleSpeed is. Running time backwards runs the wind
    // backwards too, which is the only reading of "the clouds follow the
    // day" that stays true at a negative speed.
    //
    // None of it touches the cache: wind is a lookup offset in the march,
    // so even 512x costs nothing and refills nothing.
    clouds_.advance(clock_.paused ? 0.0f : dt * clock_.cycleSpeed);
    applySun(false);

    // Stream the world around the camera. A changed ring means new geometry
    // in frame, so what has been accumulated for the old one no longer
    // describes it.
    //
    // TIMED SEPARATELY FROM THE FRAME, because this is the one part of a
    // frame whose cost has nothing to do with how hard the picture is: it
    // is paid in whichever frame a chunk happens to arrive in. Keeping the
    // two apart is what lets the report below say whether a slow frame was
    // the renderer or the streamer.
    const auto tu0 = std::chrono::steady_clock::now();
    // -- IN THE ROOM, THE STREAMER GOES ON WATCHING THE WOOD -----------
    //
    // The pause room is at -4096, four kilometres from anywhere anyone
    // plays. Following the CAMERA there would evict every chunk of the
    // wood and stream a ring of forest nobody can see -- and then do the
    // whole thing again backwards on the way out, so the green button would
    // hand you a grey hole to stand in while it refilled.
    //
    // So while the room is open the streamer is pointed at the place the
    // player LEFT. Everything else update() does -- draining compactions,
    // ageing the buffer pool, retiring meshes -- still runs, because it is
    // the same call.
    // THE WOOD WAS "WHERE YOU ARE, ALWAYS" FOR EXACTLY AS LONG AS THERE WAS
    // NOWHERE ELSE TO BE. This read pos_ unconditionally once the pause
    // room came down into the wood and left no second place to stand.
    //
    // THE BUILDING LEVEL IS A SECOND PLACE AGAIN -- at -4096, 640 m up --
    // and it revives the fault above word for word. rering() is not gated
    // on being somewhere else, so following the camera there evicts the
    // whole resident disc and streams a ring of forest at the bottom of the
    // sky that no ray can reach, and then does the entire thing backwards
    // when [O] brings you home.
    //
    // So the level points the streamer at woodPos_ -- where the player was
    // standing when they pressed the key. Same fix as the room's, same
    // reason, and it is what makes coming back one TLAS rebuild rather than
    // a re-stream of everything you were looking at a moment ago.
    lap(kLapPreHead);
    {   // (its own GPU scope since 2026-11-28, the optimisation pass: ~3.5 ms of the frame sat in no scope at all)
        FALCOR_PROFILE(ctx, "clip");
        tickClip(ctx);   // the streamed ground: re-base, stream, upload (world/clipground.h)
    }
    lap(kLapPreTail);
    const Vec3 streamAt = (world_.levelOn() || world_.staged()) ? woodPos_ : pos_;
    segEnd(kSegPre);
    // THE STREAMING SLICE IS AS LONG AS THE CARD KEEPS THIS THREAD WAITING (user 2026-11-22, the jet's bare squares: "the
    // tree LODs are very buggy"): the slice was 4 ms a frame whatever the frame -- but at 3820x1990 the frame is the
    // CARD's (the log: "gpu wait 30-44 ms" of a ~50 ms frame), this thread idle for most of it, and the wood's regions
    // went in a few a frame while a jet crossed a row of them a second. Now: 4 ms, or 60% of the wait this thread has
    // been spending on the card (smoothed, 24 ms at most) when that is more -- work done while it would have waited
    // costs no frame. A frame the CPU bounds waits ~0 and keeps its 4 ms. V2_STREAM_WAIT_SHARE=0: the fixed slice
    if (bootShown_) {
        static const double kShare = std::getenv("V2_STREAM_WAIT_SHARE") ? std::atof(std::getenv("V2_STREAM_WAIT_SHARE")) : 0.6;
        static double waitEma = 0.0;
        waitEma = 0.85 * waitEma + 0.15 * std::clamp(segFrame_[kSegPre], 0.0, 100.0);
        gFrameBudget.budgetMs = std::max(gFrameBudget.budgetMs, std::min(24.0, kShare * waitEma));
    }
    const auto streamT0 = std::chrono::steady_clock::now();
    {
        // Its GPU work too -- structure builds, compaction copies, the top
        // level -- which no scope measured, so a GPU spike on a frame a
        // chunk arrived in had nowhere to show up.
        FALCOR_PROFILE(ctx, "stream");
        // WHILE [G] LOADS the far ring is rebuilt inward over the player's
        // held-back disc (World::setNearRadius), and every near chunk out
        // there lingers until its far form is in -- at the usual far
        // budget that kept the old ring resident for most of the load, two
        // rings of memory. Far forms are cheap (0.4 m cells), so they are
        // asked for faster until the jump.
        // THE WIND follows the player (world/world_wind.h); V2_WIND_LOG=1 prints it every 2 s
        windField().setCentre(pos_);
        if (static const bool kWindLog = std::getenv("V2_WIND_LOG") != nullptr; kWindLog) {
            static double windLogAt = 0.0;
            if (nowSeconds() >= windLogAt) {
                windLogAt = nowSeconds() + 2.0;
                char windLine[256];
                windField().describe(pos_, windLine, int(sizeof windLine));
                std::printf("%s\n", windLine);
                std::fflush(stdout);
            }
        }
        FrameBudget::Scope job(gFrameBudget, kJobWorld, /*counts=*/false);   // (booked: the chunks round you cannot wait)
        if (hopPending() ? world_.update(streamAt, 2, true, kHopFarBudget) : world_.update(streamAt))
            tracer_.resetAccumulation();
    }
    // [G]'s destination, once it has loaded -- see hopTo.
    tickHop();
    const double streamMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - streamT0)
            .count();
    segEnd(kSegStream);
    // (THE FRAME'S MIDDLE IN A GPU SCOPE -- 2026-11-28, the optimisation pass: from here to the "tlas" scope the sim, the
    //  life and the publishing record uploads and refits no scope named; ~3.5 ms of every frame went unattributed)
    std::optional<Falcor::ScopedProfilerEvent> simScope;
    if (opt_.profile) simScope.emplace(ctx, "sim:input");

    // ---- AND THE SPAWN IS CHECKED ONCE THERE IS A WORLD TO CHECK IT
    // AGAINST ------------------------------------------------------------
    //
    // nudgeOutOfSolids runs in onLoad, and onLoad happens BEFORE a single
    // chunk has been streamed -- world_.update, one line above this, is
    // what streams them. So the check that is supposed to keep the player
    // out of a boulder ran against a world with no boulders in it, found
    // nothing, and passed. That is the whole of "you spawned me inside a
    // rock": the test was right and it was asked too early.
    //
    // Asked again here, the first frame the chunk under the player exists.
    // placeOnGround runs unconditionally afterwards because the height is
    // wrong for the same reason the position was: groundInfo could not see
    // a rock that had not been streamed, so it put the player at terrain
    // level -- which, under a boulder, is inside it.
    // -- ...BUT NOT WHILE THE PLAYER IS SOMEWHERE THAT IS NOT THE WOOD --
    //
    // --room and --stage put the player in a place of their own, and this
    // ran one frame later and teleported them straight back out of it. It
    // is the whole of why `--room --shot-ui` photographed the forest from
    // two kilometres up: the room was built, it WAS in the structure, and
    // the camera had been moved back to the spawn point without anything
    // saying so. `--stage` had been doing the same thing for as long as it
    // has existed.
    //
    // POSTPONED, NOT SETTLED. spawnSettled_ stays false, so the check runs
    // on the first frame after they come back -- which is the first frame
    // the position it is checking is one they are actually standing at.
    if (!spawnSettled_ && !world_.staged() && !world_.levelOn() &&
        world_.chunkAt(player_.pos)) {
        spawnSettled_ = true;
        // (not in a cave -- caveResume put the feet on its floor, and the ground's top here is the hillside over it)
        if (!caveInside_) {
            nudgeOutOfSolids();
            player_.placeOnGround(walkWorld(), opt_.camX, opt_.camZ);
            pos_ = player_.eyePosition();
        }
        // ...AND --room OPENS HERE, on the first frame there is a settled
        // eye to hang it in front of. See the note over prewarmRoom.
        if (opt_.roomAtStart) setRoomOpen(true);
    }
    const float updateMs =
        float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tu0)
                  .count());
    if (opt_.profile) {
        frameMs_.push_back(wallDt * 1000.0f);
        streamMs_.push_back(updateMs);
    }
    // -- THE ARROW, IF THE PANEL ASKED FOR IT -------------------------
    //
    // HERE AND NOT IN THE PANEL, and beside the streamer for the same
    // reason the streamer is here: recomposing the bow's strip builds
    // fourteen bottom-level structures, and a structure build forces a
    // device drain and a blocking submit. This is the point in the frame
    // where that is legal -- world_.update above does exactly the same
    // thing whenever a chunk arrives. See the note on the rows in the
    // settings panel for what happened when it was done from there.
    if (arrowDirty_) {
        arrowDirty_ = false;
        const auto ta = std::chrono::steady_clock::now();
        if (held_.retuneArrow(world_, arrowWant_)) {
            std::printf("v2: arrow %+d %+d %+d voxels  (%.0f ms)\n", arrowWant_.across,
                        arrowWant_.along, arrowWant_.up,
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - ta)
                            .count());
            std::fflush(stdout);
            // Different geometry, so every sample already in the film
            // describes a bow that is no longer there.
            tracer_.resetAccumulation();
        } else {
            // It did not take -- put the rows back on the value that is
            // actually in the hand, or they would go on showing a bow that
            // was never built.
            arrowWant_ = held_.arrow();
        }
    }

    {   // F5's free look (see gFreeLook)
        const bool want = view_ != 0 && !cineRig_ && !consoleOpen_ && !menuOpen_ &&
                          getInputState().isKeyDown(Input::Key::C);
        if (want && !gFreeLook.on) {
            gFreeLook.on = true, gFreeLook.yaw = yaw_, gFreeLook.pitch = pitch_, gFreeLook.oy = gFreeLook.op = 0.0f;
        } else if (want) {
            float dy = yaw_ - gFreeLook.yaw;
            while (dy > 180.0f) dy -= 360.0f;
            while (dy < -180.0f) dy += 360.0f;
            gFreeLook.oy += dy;
            gFreeLook.op = clampf(gFreeLook.op + (pitch_ - gFreeLook.pitch), -89.0f - gFreeLook.pitch, 89.0f - gFreeLook.pitch);
            yaw_ = gFreeLook.yaw, pitch_ = gFreeLook.pitch;
        } else if (gFreeLook.on) {
            gFreeLook.on = false;
        }
        // V2_F5_ORBIT=<degrees>: a TEST knob -- F5's camera held that far round him, as C would (a side view of what
        // the hand holds, for a headless shot)
        static const char *kOrbit = std::getenv("V2_F5_ORBIT");
        if (kOrbit && view_ != 0 && !want)
            gFreeLook.on = true, gFreeLook.yaw = yaw_, gFreeLook.pitch = pitch_, gFreeLook.oy = float(std::atof(kOrbit)),
            gFreeLook.op = 0.0f;
    }
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:processInput");   // (the input stage's own part -- the 11-28 pass)
    if (processInput(dt)) tracer_.resetAccumulation();
    segEnd(kSegInput);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:hooks");   // (the frame's middle by its parts)

    // A SCRIPTED FLASH, on its named frame. It sets the flash DIRECTLY
    // rather than swinging: the kill path is covered by --kill-test, and
    // what is unproven here is the shader -- so this drives the one field
    // that shader reads and nothing else, which is what makes a difference
    // in the picture mean what it says.
    // -- KILL THE PLAYER ON A FRAME, so the death screen can be shot ---
    //
    // (user 2026-09-21: "the game over screen doesnt seem to be using the
    //  right pixel font. double check this and fix.")
    //
    // There was no way to SEE that screen without dying in a live session,
    // which is the reason its font went unnoticed. --die-frame N empties
    // the bar on frame N and --shot-ui a second later catches the curtain
    // at full fade. kGameOverHoldMs is the window it is up for.
    if (opt_.dieFrame >= 0 && shotFrames_ == opt_.dieFrame)
        vitals_.hurt(1000, "the test asked");
    for (const auto &ca : opt_.cmdsAt)
        if (ca.first >= 0 && shotFrames_ == ca.first && !ca.second.empty())
            std::printf("[cmd-at %d] %s -> %s\n", ca.first, ca.second.c_str(), runCommand(ca.second).c_str());
    tickPendingTp();   // a /tp <animal> still waiting for one to be born
    if (opt_.hurtFrame >= 0 && shotFrames_ == opt_.hurtFrame) {
        int best = -1;
        float bestD = 1e30f;
        Vec3 bestAt{0, 0, 0};
        for (int q = 0; q < kFlyerInstances; ++q) {
            if (!lifeAtSlot(q).alive()) continue;
            Vec3 a{0, 0, 0};
            float r = 0.0f;
            if (!world_.flyerAt(q, &a, &r)) continue;
            const float dx = a.x - pos_.x, dy = a.y - pos_.y, dz = a.z - pos_.z;
            const float d = dx * dx + dy * dy + dz * dz;
            if (d >= bestD) continue;
            bestD = d;
            best = q;
            bestAt = a;
        }
        if (best >= 0) {
            // STAND OFF AND LOOK AT IT, so the animal is actually in the
            // frame -- a flash on something behind the camera proves as
            // little as no flash at all.
            const float dx = pos_.x - bestAt.x, dz = pos_.z - bestAt.z;
            const float d = maxf(0.001f, std::sqrt(dx * dx + dz * dz));
            teleportTo(bestAt.x + dx / d * 2.2f, bestAt.z + dz / d * 2.2f);
            publishLife();
            pos_ = player_.eyePosition();
            const Vec3 look = normalize(Vec3(bestAt.x - pos_.x, bestAt.y - pos_.y,
                                             bestAt.z - pos_.z));
            yaw_ = atan2f(look.x, -look.z) * 180.0f / PI;
            pitch_ = asinf(look.y) * 180.0f / PI;
            world_.setFlyerHurt(best, opt_.hurtDim ? 0.0f : 1.0f);
            world_.flushFlyerInstances();
            std::printf("v2: hurt test -- %s in slot %d at (%.1f, %.1f, %.1f), %.1f m "
                        "off, flash %s\n",
                        lifeKindAt(best).name, best, bestAt.x, bestAt.y, bestAt.z,
                        std::sqrt(bestD), opt_.hurtDim ? "OFF" : "on");
        } else {
            std::printf("v2: hurt test -- no animal drawn anywhere\n");
        }
        std::fflush(stdout);
    }

    // A SCRIPTED BURST, on its named frame: four sparks and the smoke, two
    // metres in front of the camera and a little below the eye line, which
    // is where a blow lands. The one way to see whether an emissive
    // material is actually emitting.
    // THE DISCOVERY BANNER, on the same clock as the sparks above it.
    if (opt_.achFrame >= 0 && shotFrames_ == opt_.achFrame) unlockProjectile();
    if (opt_.sparkFrame >= 0 && shotFrames_ == opt_.sparkFrame) {
        const Vec3 sdir = forward();
        const Vec3 sat(pos_.x + sdir.x * 2.0f, pos_.y + sdir.y * 2.0f - 0.35f,
                       pos_.z + sdir.z * 2.0f);
        if (opt_.tearOnly) {
            // FOUR AT ONCE, spread across the slot band, so one frame shows
            // what a weeping duckling looks like: this pool has twice
            // shipped a particle that was the wrong SIZE and once the wrong
            // COLOUR, and all three were reported by eye rather than caught
            // by a number. See kTearEmit.
            for (int k = 0; k < kParticleTears; ++k)
                particles_.tear(Vec3(sat.x + float(k) * 0.28f - 0.42f, sat.y, sat.z),
                                simMs_);
        } else if (opt_.sparkOnly) {
            particles_.toolSparks(sat, simMs_);
        } else {
            particles_.deathBurst(sat, simMs_);
        }
        // ...AND HOW MANY OF THEM ARE LIGHTS, which is the only way to
        // tell "the sparks are not lighting anything" from "the sparks are
        // not being PUBLISHED as lights" -- two faults that look identical
        // in a dark frame. See publishSparkLights.
        std::printf("v2: spark test -- burst at (%.2f, %.2f, %.2f), %d live, %zu point "
                    "lights published, radiance %.2f %.2f %.2f, radius %.2f\n",
                    sat.x, sat.y, sat.z, particles_.live(), tracer_.bulbs.size(),
                    tracer_.bulbRadiance.x, tracer_.bulbRadiance.y, tracer_.bulbRadiance.z,
                    tracer_.bulbRadius);
        std::fflush(stdout);
    }

    // -- A SCRIPTED ROUND, AND WHAT IT TOOK OUT OF THE WALL --------------
    //
    // (user 2026-09-17: "I want you to make the bullet chunking mechanics
    // match the chunking mechanics of the arrow. same ones. the chunk
    // should fall out of the hole, or become a rigid body".)
    //
    // THROUGH fireRifle(), not beside it. The three things that were wrong
    // here -- the muzzle, the carve and the body -- were each wired in a
    // different function, so a test that launched its own round would have
    // passed while the trigger stayed broken.
    //
    // REPORTED SIX FRAMES LATER because the round has to fly. lastChipN_ is
    // cleared on the shot so the count is THIS round's, and lastChipSlot_
    // is the debris body: voxels removed with no slot is exactly the
    // "they just disappear" that was reported, and it is the one failure
    // a picture of the hole cannot tell from a success.
    // WHAT IS ALREADY LOOSE BEFORE A SHOT IS FIRED. The penetration audit
    // found a 2 x 2 x 25 body a third buried in the map and the sweep was
    // the obvious suspect -- but the sweep reports freeing four pieces of
    // seven voxels between them, so it is not the source. This says whether
    // the thing was there before anybody pulled a trigger.
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame - 1 && world_.levelOn()) {
        int b0 = 0, in0 = 0, w0 = 0;
        world_.levelPenetration(&b0, &in0, &w0);
        std::printf("v2: fire test -- BEFORE the shot: %d bodies, %d voxels inside, worst %d\n",
                    b0, in0, w0);
        std::fflush(stdout);
    }
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame) {
        lastChipN_ = 0;
        lastChipSlot_ = -1;
        fireGun();
        std::printf("v2: fire test -- round away from (%.2f, %.2f, %.2f)\n",
                    pos_.x, pos_.y, pos_.z);
        std::fflush(stdout);
    }

    // -- A SCRIPTED RELOAD, AND THE ONLY WAY TO PHOTOGRAPH ONE -----------
    //
    // (user 2026-09-18: "there are animations for the reload cycle".)
    //
    // NINE DRAWN FRAMES THAT ONLY PLAY ON AN EMPTY GUN. Every other way to
    // see them needs a hand on a mouse for twenty rounds and then a
    // screenshot timed to a 1800 ms window -- which is not a thing anybody
    // does twice, and is certainly not a thing a regression is caught by.
    //
    // IT EMPTIES THE MAGAZINE RATHER THAN CALLING THE ANIMATION. A full gun
    // refuses to reload, deliberately (see reloadRifle), so a test that
    // reached past that would be testing a path the game does not have.
    // This is the real empty-gun road: rounds at zero, and the same call
    // the trigger makes.
    //
    //     v2.exe --background --level --reload-frame 40 --shot-frame 70 \
    //            --shot out.png          # the middle of the cycle
    //
    // THE REPORT IS 150 FRAMES LATER, which is 2.5 s at this engine's dt
    // and comfortably past the 1.8 s cycle -- so --shot-frame has to be
    // past that to see it. It prints what the badge would be showing, which
    // is the whole of what a reload is for.
    if (opt_.reloadFrame >= 0 && shotFrames_ == opt_.reloadFrame) {
        // WHICHEVER GUN IS UP -- the rifle unless --scroll put the pistol
        // there, which is how one flag photographs both cycles.
        const int g = heldGun();
        setGunAmmo(g, 0);
        const bool started = reloadGun();
        std::printf("v2: reload test -- %s magazine emptied, cycle %s (%d reload frames)\n",
                    g >= 0 ? held_.tool(g).name : "no gun",
                    started ? "STARTED" : "REFUSED -- WRONG",
                    g >= 0 ? held_.tool(g).reloadFrames : -1);
        std::fflush(stdout);
    }
    // 220 FRAMES, WHICH IS 3.7 s. It was 150 when a reload was one turn of
    // 1800 ms, and 150 frames would report a revolver as still reloading --
    // which is the test lying about the feature it exists to check. The
    // pistol is 44 drawn frames of 45 ms now (four out, six per round x
    // six, four back in), so 1.98 s, and the margin is on purpose: this
    // number wants to outlast the art, not to track it.
    if (opt_.reloadFrame >= 0 && shotFrames_ == opt_.reloadFrame + 220) {
        const int g2 = heldGun();
        const int have = g2 >= 0 ? gunAmmoOf(g2) : -1, want = g2 >= 0 ? gunMagOf(g2) : 0;
        std::printf("v2: reload test -- %d/%d rounds, %s  %s\n", have, want,
                    held_.reloading() ? "STILL RELOADING" : "done",
                    (have == want && !held_.reloading())
                        ? "-- the magazine came back"
                        : "-- NOTHING CAME BACK, WRONG");
        std::fflush(stdout);
    }
    // -- ...AND THE SAME SHOT FROM ARM'S LENGTH ------------------------
    //
    // (user 2026-09-17: "the chunking mechanic from the bullet doesnt work
    //  point blank. fix this.")
    //
    // THE FIRST SHOT LANDS 24 m AWAY AND PROVES NOTHING ABOUT THIS. The
    // arming distance was a metre and a half, so every round fired closer
    // than that passed through whatever it was aimed at and armed on the
    // far side -- and the existing test could not see it, because it was
    // never fired at anything near. So this walks up to the hole the first
    // shot made and fires again from 0.6 m.
    //
    // THE DISTANCE IS THE REPORT. A chip is not enough on its own: a round
    // that flew past the wall and hit the next one along also chips. Where
    // the hole is relative to the muzzle is what says the round stopped
    // where it should have.
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 80 && lastChipN_ > 0) {
        // TWO THINGS THE FIRST ATTEMPT AT THIS GOT WRONG, both of which
        // made a working fix report as broken:
        //
        //   * A ROUND IS BORN AT THE MUZZLE, not at the eye, and the
        //     muzzle is the better part of a metre in front of it. Standing
        //     0.6 m off the wall put the muzzle THROUGH it, so the round
        //     started on the far side and hit the next wall along.
        //   * THE FIRST SHOT'S HOLE IS STILL THERE. Firing at the same spot
        //     sends the round through it. So this aims a little to one side
        //     of it, at wall that has not been cut yet.
        const Vec3 aim = forward();
        const Vec3 side = camRight();
        const Vec3 tgt{lastChipAt_.x + side.x * 0.6f, lastChipAt_.y + side.y * 0.6f,
                       lastChipAt_.z + side.z * 0.6f};
        pbFrom_ = Vec3{tgt.x - aim.x * kPointBlankM, tgt.y - aim.y * kPointBlankM,
                       tgt.z - aim.z * kPointBlankM};
        player_.pos = Vec3{pbFrom_.x, pbFrom_.y - player_.eye, pbFrom_.z};
        pos_ = player_.eyePosition();
        lastChipN_ = 0;
        lastChipSlot_ = -1;
        fireGun();
        std::printf("v2: fire test -- point blank, %.2f m from the wall\n",
                    double(kPointBlankM));
        std::fflush(stdout);
    }
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 95) {
        const float dx = lastChipAt_.x - pbFrom_.x, dy = lastChipAt_.y - pbFrom_.y,
                    dz = lastChipAt_.z - pbFrom_.z;
        const float d = sqrtf(dx * dx + dy * dy + dz * dz);
        std::printf("v2: fire test -- point blank chipped %d voxels at %.2f m  %s\n",
                    lastChipN_, double(d),
                    lastChipN_ <= 0 ? "NOTHING CAME OUT -- WRONG"
                    : d > kPointBlankM + 0.6f
                        ? "THE ROUND FLEW PAST AND HIT SOMETHING ELSE -- WRONG"
                                    : "cut the wall in front of it");
        std::fflush(stdout);
    }

    // -- ...AND WHERE THAT BODY ACTUALLY WENT --------------------------
    //
    // (user 2026-09-17: "the chunks teleport to the top of the building
    //  where they proceed to endlessly fall forever.")
    //
    // THE COUNT AND THE SLOT CANNOT SEE THIS. "chip fell out as a body" was
    // already true while the body was being flung onto the roof once a
    // frame, because both of those are answered at the moment of the cut
    // and this fault is entirely about what happens afterwards. So the test
    // watches the piece for a second and reports the one number that tells
    // the three outcomes apart: how far it is from the hole it came out of.
    //
    //   near and slow   it fell out and landed        -- right
    //   far ABOVE       it was clamped onto the roof  -- the teleport
    //   far BELOW, fast it left the map               -- the endless fall
    // -- ...AND WHAT THE BODIES ARE DOING TO THE MAP -------------------
    //
    // (user 2026-09-17: "audit the physics system on nuketown. things are
    //  glitching when they become rigid bodies.")
    //
    // A BODY BORN PENETRATING IS THE GLITCH. The solver answers one with an
    // impulse proportional to the depth, so a piece a voxel inside a wall
    // twitches and one a metre inside is fired across the room -- and from
    // a frame you cannot tell either from a piece that is simply falling.
    // See World::debrisInLevel, and note debrisClip beside it CANNOT answer
    // this: it walks models, and the level has none.
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 160 && world_.levelOn()) {
        int bodies = 0, inside = 0, worst = 0, wslot = -1, wvox = 0;
        Vec3 wat{0, 0, 0};
        bool wfell = false;
        int wd[3] = {0, 0, 0};
        world_.levelPenetration(&bodies, &inside, &worst, &wslot, &wat, &wvox, &wfell, wd);
        std::printf("v2: fire test -- %d bodies, %d voxels inside the map, worst %d  %s\n",
                    bodies, inside, worst,
                    worst > 8 ? "A BODY IS BURIED IN THE MAP -- IT WILL BE THROWN"
                    : inside  ? "touching, which is what resting looks like"
                              : "clear of it");
        if (worst > 0)
            std::printf("v2: fire test -- worst is slot %d at (%.2f, %.2f, %.2f), %d voxels%s\n",
                        wslot, wat.x, wat.y, wat.z, wvox, wfell ? ", scenery" : "");
        if (worst > 0) {
            Vec3 lin{0, 0, 0}, ang{0, 0, 0};
            world_.debrisVel(physics_, wslot, &lin, &ang);
            const float sp = sqrtf(lin.x * lin.x + lin.y * lin.y + lin.z * lin.z);
            // A BODY STILL MOVING IS NOT BURIED, IT IS FALLING. Without
            // this the audit cannot tell a piece wedged in a wall from one
            // that happens to be passing through the sample.
            std::printf("v2: fire test -- worst body is %dx%dx%d, %s (%.2f m/s)\n", wd[0],
                        wd[1], wd[2], (sp > 0.15f) ? "STILL MOVING" : "at rest",
                        double(sp));
        }
        std::fflush(stdout);
    }
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 150 && lastChipSlot_ >= 0) {
        Vec3 bp{0, 0, 0};
        float bq[4] = {0, 0, 0, 1};
        if (world_.debrisPose(lastChipSlot_, &bp, bq)) {
            const float dy = bp.y - lastChipAt_.y;
            const float drop = bp.y - chipWatchY_;
            std::printf("v2: fire test -- body at (%.2f, %.2f, %.2f), %+.2f m from the hole, "
                        "%+.2f m in the last 30 frames  %s\n",
                        bp.x, bp.y, bp.z, dy, drop,
                        dy > 1.0f      ? "CLAMPED UPWARD -- THE TELEPORT, WRONG"
                        : drop < -0.5f ? "STILL FALLING -- THE ENDLESS FALL, WRONG"
                                       : "came to rest below the hole");
            // ...AND THE TWO ANSWERS SIDE BY SIDE, which is the whole of
            // why this bug existed: the backstop used to ask for the top of
            // the column and now asks for the floor under the body. Printed
            // so the fix is demonstrated rather than assumed -- if these
            // two are equal at the hole, this test is not exercising the
            // case that was broken and the camera should be moved indoors.
            std::printf("v2: fire test -- floor under it %.2f, top of its column %.2f  "
                        "(the old backstop used the second)\n",
                        world_.levelFloorBelowM(bp.x, bp.y, bp.z),
                        world_.levelGroundM(bp.x, bp.z));
            std::fflush(stdout);
        }
    }
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 120 && lastChipSlot_ >= 0) {
        Vec3 bp{0, 0, 0};
        float bq[4] = {0, 0, 0, 1};
        if (world_.debrisPose(lastChipSlot_, &bp, bq)) chipWatchY_ = bp.y;
    }
    if (opt_.fireFrame >= 0 && shotFrames_ == opt_.fireFrame + 20) {
        std::printf("v2: fire test -- chipped %d voxels at (%.2f, %.2f, %.2f), body slot %d  %s\n",
                    lastChipN_, lastChipAt_.x, lastChipAt_.y, lastChipAt_.z, lastChipSlot_,
                    lastChipN_ <= 0   ? "NOTHING CAME OUT -- WRONG"
                    : lastChipSlot_ < 0 ? "CUT BUT NO BODY -- THE VOXELS JUST VANISHED, WRONG"
                                        : "chip fell out as a body");
        // ...AND WHAT THE CUT LEFT STANDING ON AIR. Zero is the ordinary
        // answer -- a hole in a wall severs nothing -- so this line is only
        // interesting when a shot cuts something free, and it is the only
        // way to see that a severed piece got a body rather than being left
        // hanging. See World::dropLevelHangers.
        if (world_.lastHangVox() > 0)
        {
            int hw = 0, hh = 0, hd = 0;
            world_.lastHangDims(&hw, &hh, &hd);
            std::printf("v2: fire test -- %d pieces cut loose by the hole, %d voxels, "
                        "biggest %d (%d x %d x %d), body slot %d  %s\n",
                        world_.lastHangPieces(), world_.lastHangVox(), world_.lastHangWorst(),
                        hw, hh, hd,
                        world_.lastHangSlot(),
                        world_.lastHangSlot() < 0
                            ? "SEVERED BUT NO BODY -- IT WOULD HAVE FLOATED, WRONG"
                            : (maxi(hw, maxi(hh, hd)) >= 4 * maxi(1, mini(hw, mini(hh, hd)))
                                   ? "A RIP -- long and thin, not a chip"
                                   : "came away as a body"));
        }
        std::fflush(stdout);
    }

    // A SCRIPTED [G], on its named frame -- the world again and the player
    // somewhere new in it. Reports both halves, because "it seems to just
    // reset the player" was a report about the two being confused: the
    // WORLD moving is invisible from inside it unless you also moved.
    if (opt_.refreshFrame >= 0 && shotFrames_ == opt_.refreshFrame) {
        refreshFrom_ = pos_;
        refreshWorld();
        const float dx = pos_.x - refreshFrom_.x, dz = pos_.z - refreshFrom_.z;
        std::printf("v2: refresh test -- moved %.1f m, (%.0f, %.0f) -> (%.0f, %.0f)  %s\n",
                    double(sqrtf(dx * dx + dz * dz)), double(refreshFrom_.x),
                    double(refreshFrom_.z), double(pos_.x), double(pos_.z),
                    (dx * dx + dz * dz) > 1.0f ? "respawned"
                                               : "DID NOT MOVE -- the player was not respawned");
        std::fflush(stdout);
    }

    // ...AND, WITH V2_DROP_RETURN, THE WALK AWAY AND BACK that arms a throw
    // (see Item::leaveFirst): two seconds after the drop, stand 6 m off it;
    // a second later, 1.5 m off. It should come to you then and not before.
    if (opt_.dropFrame >= 0 && std::getenv("V2_DROP_RETURN")) {
        Vec3 at{0, 0, 0};
        bool flying = false;
        const int k = shotFrames_ - opt_.dropFrame;
        if ((k == 120 || k == 180) && drops_.newestDrop(&at, &flying)) {
            const float off = k == 120 ? 6.0f : 1.5f;
            std::printf("v2: drop-return frame +%d: the drop is %.2f m off; standing %.1f m "
                        "from it\n",
                        k,
                        double(sqrtf((at.x - player_.pos.x) * (at.x - player_.pos.x) +
                                     (at.z - player_.pos.z) * (at.z - player_.pos.z))),
                        double(off));
            teleportTo(at.x + off, at.z);
        }
    }

    // A SCRIPTED DROP, on its named frame. Runs the same three lines the
    // Q handler does; there is no key event on this path to reach them
    // through.
    if (opt_.dropFrame >= 0 && shotFrames_ == opt_.dropFrame && held_.ready() &&
        held_.carrying()) {
        const Vec3 ddir = forward();
        const Vec3 dfrom = pos_ + camRight() * lastHeld_.cam.x + camUp() * lastHeld_.cam.y +
                           ddir * lastHeld_.cam.z;
        const int dsel = held_.selected();
        // NOT dt -- that is the frame's own delta time, a few lines up.
        const Tool &dtool = held_.tool(dsel);
        const int dmodel = held_.model();
        if (held_.dropSelected() >= 0) {
            drops_.toss(dsel, dmodel, dtool.sx, dtool.sy, dropPivotSz(dtool), dfrom, ddir);
            std::printf("v2: dropped %s  from (%.2f, %.2f, %.2f)\n", dtool.name, double(dfrom.x),
                        double(dfrom.y), double(dfrom.z));
            std::fflush(stdout);
        }
    }

    // -- WHAT IS ON THE GROUND ----------------------------------------
    //
    // Ticked with the shafts, and for the same reason: both are thrown
    // objects falling through terrain that streams. Walking over one picks
    // it up, which is what stops Q being a way to lose your axe -- the JS
    // engine's autoPickup, at its own radius.
    segEnd(kSegHooks);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:drops");   // (the frame's middle by its parts)
    {
        // The night sky's clock -- see Tracer::skyTime. DayNight carries
        // whole days separately from the fraction, so this stays continuous
        // across midnight instead of snapping back at every wrap.
        tracer_.skyTime = float((double(clock_.days) + double(clock_.tday)) * DAY_SECONDS);

        // THE WATERLINE UNDER THE CAMERA, and it is per column because the
        // two woods do not share one -- see VoxelTerrain::waterAt, which
        // hands back kNoWater for the birch band. The shader needs it to
        // know whether a lit point is submerged (caustics) and whether the
        // eye itself began the frame under the surface.
        tracer_.waterY = world_.terrain.waterSurfaceAt(pos_.x, pos_.z);
        // ...and a WALL clock for the waves. Not the day clock: X plus
        // scroll runs that at up to forty times speed and backwards, and a
        // lake that reverses its chop when you scrub the sun is a bug.
        waveClock_ += dt;
        tracer_.waterTime = waveClock_;

        // FALLING SNOW ([\], user 2026-10-19): the wind where you stand (the Flow field, gusts and all, a little over
        // your head), eased so a gust carries the fall rather than jerking it, integrated into how far the snow has
        // been carried -- with its fall -- for the shader's snow space (snowFlake). Its clock runs only while it snows.
        {
            // (1.5 m/s and the wind at kSnowWindShare -- user 2026-10-19: "make the snow come more at a downwards angle":
            //  at 0.9 m/s under a few m/s of wind it flew nearly sideways)
            static constexpr float kSnowFallMs = 1.5f, kSnowSpin = 0.35f, kSnowShare = 0.35f, kSnowWindEase = 1.5f;
            static constexpr float kSnowWindShare = 0.45f;
            // ON THE DAY'S CLOCK (user 2026-10-19: "let the snow fall faster with the x + scroll wheel so it goes with the
            // speed of the day as well"): every step of the snow -- its fall, its drift, its flutter and turn, how fast it
            // lies and melts, how fast the sky closes -- is the day's simulated time, dt x cycleSpeed: X + scroll speeds it
            // up, a pause holds it in the air, a rewind runs it back UP (and un-lays it). The motion guide takes the same
            // step (snowInfo.z), so a fast fall stays sharp.
            const float sdt = clock_.paused ? 0.0f : dt * clock_.cycleSpeed;
            const float adt = std::fabs(sdt);
            // THE WEATHER (user 2026-10-19: "let the ratio of snow be 2 minute for every 10 minutes"): on the day's clock
            // (so X + scroll speeds it too), the first kSnowSpellSec of every kSnowCycleSec snows, from the 10-minute mark
            // on (user, same day: "make it start at the 10 minute mark") -- 10:00-12:00, 20:00-22:00, ... -- the fall
            // starting as the spell opens and stopping as it closes. [\] still turns it on or off by hand, until the
            // weather's next turn.
            // ...5 OF EVERY 30 (user 2026-10-20: "make it snow for 2 minutes out of every 20" -> "actually make it every 30
            // minutes, for 5 minutes"): 30:00-35:00, 60:00-65:00, ...
            {
                static constexpr float kSnowCycleSec = 1800.0f, kSnowSpellSec = 300.0f;
                snowWeatherClock_ = std::max(0.0f, snowWeatherClock_ + sdt);   // (the day's seconds since the launch)
                // ...OFF FOR NOW (user 2026-11-12: "turn the snow off by default temporarily"): no spell comes by itself --
                // [\] still makes it snow by hand. true brings the weather back.
                static constexpr bool kSnowWeather = false;
                const bool spell = kSnowWeather && snowWeatherClock_ >= kSnowCycleSec && std::fmod(snowWeatherClock_, kSnowCycleSec) < kSnowSpellSec;
                if (spell != snowWeatherWas_) {
                    snowWeatherWas_ = spell;
                    if (spell != snowOn_) {
                        snowOn_ = spell;
                        if (snowOn_) snowFallClock_ = snowLayClock_ = 0.0f;   // (its lay waits out the fall's first seconds -- kSnowLayDelay)
                        std::printf("v2: snow %s (the weather, %.0f s in)%c", snowOn_ ? "on" : "off",
                                    double(snowWeatherClock_), 10);
                        std::fflush(stdout);
                    }
                }
            }
            // ...BUT THE FLAKES FALL IN REAL TIME (user 2026-10-20: "when the snow falls, if the user is making time go
            // faster, dont effect the snow speed. have the snow speed fall regular"): their fall, drift, flutter and turn
            // (and the motion guide) take the frame's own dt -- X + scroll no longer whirls them. When it snows, how it
            // lies and melts and the sky stay on the day's clock above and below (sdt, snowLayClock_).
            // DEVELOPER RUNS ONLY (user, same day: "make sure not to apply these changes to player.bat"): the players'
            // build keeps the flakes on the day's clock (fdt = sdt) -- and the old signed lay/melt below
            const float fdt = opt_.playerBuild ? sdt : dt;
            if (snowOn_) {
                snowFallClock_ += fdt;
                snowLayClock_ += sdt;
                WindField &wf = windField();
                Vec3 w = wf.running() ? wf.sample(pos_.x, pos_.y + 2.0f, pos_.z) * kSnowWindShare : Vec3(0.0f, 0.0f, 0.0f);
                w.y *= 0.3f;   // (the air's updraughts, gently -- snow is carried along, not lifted away)
                const float k = 1.0f - std::exp(-kSnowWindEase * std::fabs(fdt));
                snowWind_ = snowWind_ + (w - snowWind_) * k;
                snowDrift_ = snowDrift_ + snowWind_ * fdt;
                snowDrift_.y -= kSnowFallMs * fdt;
            }
            // (no flakes round you on the desert's shrub land -- user 2026-10-24: "dont let it snow in the shrubland")
            const bool flakesHere = snowOn_ && !(clip_.ok && trees_.desertAt(float(double(pos_.x) + clip_.originX),
                                                                              float(double(pos_.z) + clip_.originZ)));
            tracer_.snowInfo[0] = flakesHere ? 1.0f : 0.0f;
            tracer_.snowInfo[1] = snowFallClock_;
            tracer_.snowInfo[2] = snowOn_ ? fdt : 0.0f;
            tracer_.snowInfo[3] = kSnowSpin;
            tracer_.snowOffset[0] = snowDrift_.x, tracer_.snowOffset[1] = snowDrift_.y, tracer_.snowOffset[2] = snowDrift_.z;
            // ...AND IT LIES (user 2026-10-19: "let the snow accumulate on the ground and trees/all terrain"): full in
            // kSnowLaySec of falling, gone again kSnowMeltSec after it stops -- snowLies turns whole voxels white by it
            // (user 2026-10-19: "the snow already seems to be on the ground before the snow falls" / "snow accumulation
            //  does not work": it took 4 min to lie at all and 10 to melt, so a short fall showed nothing and an old one
            //  was still lying at the next) -- it starts lying kSnowLayDelay after the fall begins, is full in
            //  kSnowLaySec, and is gone kSnowMeltSec after it stops
            static constexpr float kSnowLaySec = 90.0f, kSnowMeltSec = 120.0f, kSnowLayDelay = 4.0f;
            // ...BY TIME PASSED, EITHER WAY (user 2026-10-20: "when I scroll back in time, it snows instantly"): it was
            // signed, so a rewind with no snow falling ran the MELT backwards -- the ground and the pines went white at
            // the rewind's speed. Now a fall lays and dry weather melts, whichever way the clock runs (adt); a rewind
            // only brings snow back by running back into a spell of the weather
            // (the players' build: signed, as before -- see fdt above)
            const float ldt = opt_.playerBuild ? sdt : adt;
            snowLain_ = clampf(snowLain_ + (snowOn_ ? ((sdt < 0.0f || snowLayClock_ > kSnowLayDelay) ? ldt / kSnowLaySec : 0.0f)
                                                    : -ldt / kSnowMeltSec),
                               0.0f, 1.0f);
            // ...AND THE SKY CLOSES OVER IT (user 2026-10-19: "make the sky dark and cloudy when it snows"): over
            // kSnowSkySec the deck thickens to overcast (Clouds::cut, rebaked a step at a time, kept on screen meanwhile
            // -- everFilled) and the light goes grey: the sun's scale, which is the dome's too (the atmosphere is
            // integrated with it) and the clouds' (lit by it), down to kSnowSkySun. Back the same way when it stops.
            static constexpr float kSnowSkySec = 20.0f, kSnowSkyCut = 0.03f, kSnowSkySun = 0.56f;   // (0.12 was 88% darker; user 10-19: "reduce the darkness of overcast by 50%" -> 44% darker)
            const float skyWas = snowSky_;
            snowSky_ = clampf(snowSky_ + (snowOn_ ? adt : -adt) / kSnowSkySec, 0.0f, 1.0f);
            if (snowSky_ > 0.0f || skyWas > 0.0f) {
                if (snowSkyBaseCut_ < 0.0f) snowSkyBaseCut_ = clouds_.cut, snowSkyBaseSun_ = world_.sky.sunScale;
                const float e = snowSky_ * snowSky_ * (3.0f - 2.0f * snowSky_);
                const float cutWant = snowSkyBaseCut_ + (kSnowSkyCut - snowSkyBaseCut_) * e;
                if (clouds_.available() && clouds_.filled() && std::fabs(clouds_.cut - cutWant) > 0.02f) {
                    clouds_.cut = cutWant;
                    const auto tc = std::chrono::steady_clock::now();
                    clouds_.rebuild();
                    snowCostNote("clouds rebuild", tc);
                }
                const float sunWant = snowSkyBaseSun_ + (kSnowSkySun - snowSkyBaseSun_) * e;
                if (std::fabs(world_.sky.sunScale - sunWant) > 0.005f || (snowSky_ == 0.0f && world_.sky.sunScale != snowSkyBaseSun_)) {
                    world_.sky.sunScale = snowSky_ == 0.0f ? snowSkyBaseSun_ : sunWant;
                    const auto ts = std::chrono::steady_clock::now();
                    applySun(true);
                    snowCostNote("applySun", ts);
                }
                if (snowSky_ == 0.0f && clouds_.available() && clouds_.filled() && clouds_.cut != snowSkyBaseCut_) {
                    clouds_.cut = snowSkyBaseCut_;   // (exactly back)
                    clouds_.rebuild();
                }
            }
            tracer_.snowOffset[3] = snowLain_;
            // ...AND THE PINES TAKE THEIR SNOW AS IT LIES (TreeStream::setWorldSnow: their snow-dressed copies, voxels of
            // snow of their own -- user 2026-10-19: "DO NOT RECOLOR VOXELS TO WHITE"), asked each time it moves a step
            {
                static float pinesAt = 0.0f;
                // ...THEIR SNOWY COPIES MADE AS IT COMES AND GIVEN BACK WHEN IT HAS GONE (TreeStream::buildSnow /
                // releaseSnow -- 1.7 GB of the card's memory the 25 minutes in 30 it does not snow): 3 ms of making a
                // frame while it falls or lies; a kind newly dressed asks for another pass (its plants turn then)
                static int meltTick = 0;
                static bool fullOwed = false;
                static double fullAtMs = -1.0e9;
                bool fullNow = false;
                static int snowLayersOnly_ = -1;   // (this snowfall's way: -1 not chosen yet, 1 the snow layers only, 0 whole copies)
                static double snowNearSpentMB_ = 0.0;   // (the snow layers made this snowfall, MB -- kSnowNearMB below)
                if (clip_.ok && trees_.ok) {
                    if (snowOn_ || snowLain_ > 0.0f) {
                        const auto tb = std::chrono::steady_clock::now();
                        // (NEW COPIES ASK FOR ONE FULL WALK -- not a walk a batch: ~27 batches came, each a 40-50 ms walk.
                        //  Owed while they arrive, done in a frame none came, at most every 2 s)
                        // ...AS THE CARD HAS ROOM FOR THEM (user 2026-11-22: "theres an initial hitch when turning on snow":
                        //  measured headless on dia80, the copies -- ~1.5 GB -- took the card from 0.36 GB free to 0.17 GB OVER
                        //  its budget in 3 s, and over budget the driver pages: the 50-144 ms buildSnow frames in the user's
                        //  log, at 10.20 of 10.32 GB). Now none is made under kSnowRoomGB free -- the vram guard pulls the
                        //  full-detail disc in and they follow as room comes back -- and one a frame under kSnowSlowGB.
                        //  A kind without its copy yet stays bare a little longer (setWorldSnow skips it). Read every 10 frames
                        static constexpr float kSnowRoomGB = 0.7f, kSnowSlowGB = 1.6f;
                        static int roomTick = 0;
                        static float snowRoom = 99.0f;
                        if (roomTick++ % 10 == 0) {
                            float vu = 0.0f, vb = 0.0f;
                            snowRoom = vramNow(&vu, &vb) && vb > 0.0f ? vb - vu : 99.0f;
                        }
                        static bool heldSaid = false;
                        // ...BUT THE NEAR ONES STILL COME (user 2026-11-25: "some trees are not getting snow: make sure
                        //  everything gets snow" -- with the 2x tree distance the card sat at 0.52 GB free all snowfall and
                        //  not one kind was dressed): short of room, the kinds with plants near the eye, one a frame, each
                        //  only if its estimate leaves kSnowFloorGB free; what they took is counted until the next reading
                        static constexpr float kSnowFloorGB = 0.25f;
                        static double spentMB = 0.0;
                        if (roomTick % 10 == 1) spentMB = 0.0;   // (the reading just taken holds them)
                        // ONE WAY FOR THE WHOLE SNOWFALL, chosen as it starts (user 2026-11-25 test: the card went over
                        // kSnowRoomGB part way, 19 whole copies came, and their turning -- a band update and a far build
                        // every 3% of the lay -- was 80-100 ms every ~4 s for 90 s): under kSnowSlowGB free then, the snow
                        // alone and nothing else until it has melted; over it, the whole copies as before
                        if (snowLayersOnly_ < 0) {
                            snowLayersOnly_ = snowRoom < kSnowSlowGB ? 1 : 0;
                            std::printf("v2: snow -- %.2f GB of video memory free: %s%c", double(snowRoom),
                                        snowLayersOnly_ ? "a snow layer over the near plants (no whole copies this snowfall)"
                                                        : "whole snowy copies, nearest first", 10);
                        }
                        if (snowLayersOnly_ == 1 || snowRoom < kSnowRoomGB) {
                            if (!heldSaid) {
                                heldSaid = true;
                                std::printf("v2: snow copies -- %.2f GB of video memory free: the near kinds only, while it is short%c",
                                            double(snowRoom), 10);
                            }
                            // ...AND THE NEAREST ALWAYS (user 2026-12-08, a bright green bush in falling snow: "snow isnt
                            //  landing on this bush: fix" -- the card sat 0.58-0.83 GB OVER its budget all snowfall, the room
                            //  below was under zero, and 0 of 406 kinds got a layer, 0 plants wore one): kSnowNearMB a snowfall
                            //  whatever the card has, the kinds a plant within reach waits for first, one a frame (no burst);
                            //  they go in the triangle pool's run kept for them since the load (never grown)
                            static constexpr double kSnowNearMB = 160.0;
                            const double room = std::max((double(snowRoom) - kSnowFloorGB) * 1024.0 - spentMB,
                                                         kSnowNearMB - snowNearSpentMB_);
                            // (short of room: the SNOW ALONE -- a layer over the near plants, ~2.5x less of the card than a whole
                            //  copy; measured at the cabin 11-25: 274 MB for the 180 kinds within ~450 m vs 680 MB)
                            double used = 0.0;
                            if (room > 0.0) trees_.buildSnow(world_, 0.0, room, &used), spentMB += used, snowNearSpentMB_ += used;
                            if (fullOwed && simMs_ - fullAtMs > 2000.0) pinesAt = -1.0f, fullOwed = false, fullAtMs = simMs_, fullNow = true;
                        } else if (trees_.buildSnow(world_, snowRoom < kSnowSlowGB ? 0.0 : 3.0) > 0) fullOwed = true;
                        else if (fullOwed && simMs_ - fullAtMs > 2000.0) pinesAt = -1.0f, fullOwed = false, fullAtMs = simMs_, fullNow = true;
                        snowCostNote("buildSnow", tb);
                        // THE SNOW LAYERS PUT ON AND TAKEN OFF round the eye (TreeStream::snowOverlayUpdate)
                        static int overN = 0;
                        {
                            const auto to = std::chrono::steady_clock::now();
                            overN = trees_.snowOverlayUpdate(world_, snowLain_ > 0.0f ? snowLain_ : 0.001f);
                            snowCostNote("snow layers", to);
                        }
                        // HOW FAR THEY HAVE COME (user 2026-11-25: "some trees are not getting snow"): every 10 s until all
                        // are made, then once -- the kinds with a copy, and the near ones (nearest first) still bare
                        {
                            static double progAt = -1.0e9;
                            static bool doneSaid = false;
                            int made = 0, total = 0, nearBare = 0;
                            if (simMs_ - progAt > 10000.0) {
                                trees_.snowProgress(&made, &total, &nearBare);
                                const bool done = made >= total && total > 0;
                                if (!done || !doneSaid) {
                                    progAt = simMs_;
                                    doneSaid = done;
                                    std::printf("v2: snow copies -- %d of %d kinds made whole, %d plants wear a snow layer, %.2f GB free%s%c",
                                                made, total, overN, double(snowRoom), done ? " -- ALL MADE" : "", 10);
                                    (void)nearBare;
                                }
                            }
                        }
                    } else {
                        trees_.snowOverlayUpdate(world_, 0.0f);   // (melted: every snow layer off -- before the models go back)
                        snowLayersOnly_ = -1;                     // (the next snowfall chooses again)
                        snowNearSpentMB_ = 0.0;
                        if (!trees_.snowPending() && ++meltTick % 120 == 0) trees_.releaseSnow(world_);
                    }
                }
                // (ONLY WHERE ANY PLANT TURNS, IN STEPS OF 3% -- 2026-11-20, "can you optimize the snow... it runs terrible":
                //  each call walks every tree, shrub, mushroom and stone slot in the world -- 1.8 M on North Cascades -- and
                //  it was asked every 1% of lain snow all the way to 100% and back down as it melted, ~200 walks a snowfall,
                //  while the plants only turn between 2% and 30% (treestream.cpp kSnowTurnLo / kSnowTurnHi). Now: a step of
                //  3%, and none while both the last call and now are past 30% or both under 2% -- ~10 walks)
                constexpr float kTurnLo = 0.02f, kTurnHi = 0.30f, kStep = 0.03f;
                const bool sameSide = (snowLain_ > kTurnHi && pinesAt > kTurnHi) || (snowLain_ < kTurnLo && pinesAt < kTurnLo && pinesAt >= 0.0f);
                const bool moved = std::fabs(snowLain_ - pinesAt) >= kStep || (snowLain_ == 0.0f && pinesAt > 0.0f) ||
                                   (snowLain_ >= kTurnHi && pinesAt < kTurnHi);
                if (clip_.ok && trees_.ok && ((moved && !sameSide) || trees_.snowPending())) {
                    pinesAt = snowLain_;
                    const auto tw = std::chrono::steady_clock::now();
                    trees_.setWorldSnow(world_, snowLain_, /*full=*/fullNow);
                    snowCostNote("setWorldSnow", tw);
                }
            }
            tracer_.snowVel[0] = snowWind_.x, tracer_.snowVel[1] = snowWind_.y - kSnowFallMs, tracer_.snowVel[2] = snowWind_.z;
            tracer_.snowVel[3] = snowSky_ * snowSky_ * (3.0f - 2.0f * snowSky_);   // the overcast (the sky's grey -- Trace.cs.slang)
        }

        // THE SWELL AS GEOMETRY, staggered a chunk at a time -- see
        // World::tickWaves. The shader clock above still drives the
        // caustics; the surface itself is voxels now and moves by being
        // re-meshed, which is why this is rationed rather than done all at
        // once: the mesh is 0.04 ms a brick and the BLAS behind it is 1.05
        // ms a chunk.
        // (the lake waves re-meshed terrain chunks -- gone with the terrain)

        // -- THE WAVES' WIND (render/waterwaves.h) -------------------------
        // The prevailing wind every frame; Flow's own field round the eye as
        // the gust map every third, sampled 1.5 m over the camera band's
        // water (in the air over it, not in the collision boxes of the bed).
        // ...and the v3 ocean's sea state (render/oceanfft.h)
        if (ocean_.available()) {
            const Vec3 ow = windField().prevailing();
            ocean_.setWind(ow.x, ow.z, dt);
        }
        if (waves_.available()) {
            const Vec3 pw = windField().prevailing();
            waves_.setWind(pw.x, pw.z, dt);
            static int gustTick = 0;
            const bool spectrumDrawn = (tracer_.waterFlags & kWFSpectrum) != 0u && (tracer_.waterFlags & kWFSwell) != 0u;
            if (spectrumDrawn && windField().ready() && ++gustTick >= 3) {   // (the gust map only while the spectrum is drawn)
                gustTick = 0;
                const WindField::View wv = windField().view();
                const float y = tracer_.waterY > -1000.0f ? tracer_.waterY + 1.5f : pos_.y - 1.5f;
                const float base = std::max(0.5f, std::sqrt(pw.x * pw.x + pw.z * pw.z));
                const float x0 = std::floor(pos_.x) - float(kWaveGustRes / 2);
                const float z0 = std::floor(pos_.z) - float(kWaveGustRes / 2);
                static std::vector<float> gust;
                gust.resize(size_t(kWaveGustRes) * kWaveGustRes);
                for (uint32_t j = 0; j < kWaveGustRes; ++j)
                    for (uint32_t i = 0; i < kWaveGustRes; ++i) {
                        const Vec3 w = wv.sample(x0 + float(i) + 0.5f, y, z0 + float(j) + 0.5f);
                        gust[size_t(j) * kWaveGustRes + i] =
                            clampf(std::sqrt(w.x * w.x + w.z * w.z) / base, 0.4f, 2.0f);
                    }
                waves_.setGust(gust.data(), x0, z0);
            } else if (!windField().ready()) {
                waves_.setGust(nullptr, 0.0f, 0.0f);
            }
        }

        // -- IS IT ACTUALLY SIMULATING? ---------------------------------
        //
        // A wiring check with teeth, and the reason it exists is that every
        // cheap way of asking this question lies. PhysX prints a healthy
        // status line whether or not anything is stepped; a body that never
        // moves looks the same as one the scene never received; and a body
        // that falls for ever looks, for the first second, exactly like one
        // that is going to land. So the probe asks the question that has
        // only one right answer: drop boxes from a known height and see
        // whether they come to rest ON THE GROUND -- at their own half
        // extent above the terrain the renderer draws, and asleep.
        //
        // That single number exercises the whole chain: the scene exists,
        // step() runs it, the height field tile was built at the right
        // origin and the right scale, and the solver's ground and the
        // renderer's ground are the same surface.

        // THE EYE AS WELL AS THE FEET: the reach is measured from the
        // player, but a drop being absorbed converges on the CHEST, which
        // is a fixed drop below the eye rather than a height above the
        // ground. See kAbsorbEyeM.
        // THE LEVEL'S OWN FLOOR WHEN THE LEVEL IS OPEN -- see Drops::FloorF
        // and the item that went through the map. levelFloorBelowM scans
        // DOWN from the item, so a thing dropped on a first storey lands on
        // that storey rather than on the lawn under the building.
        // A DEAD BODY TAKES NOTHING BACK (2026-09-28): it floats up out of
        // the pack it just spilled, and at the old reach it re-absorbed the
        // lot before the respawn. Asked from nowhere until it is alive.
        const Vec3 kNowhere(0.0f, -1.0e6f, 0.0f);
        // ...AND A CAVE'S FLOOR UNDER IT IN A CAVE (user 2026-10-27: "WHEN DROPPING a hand held item on the ground in the
        // caves, it went straight through the ground"): the terrain there is the hillside -- or, with the walk's cut on,
        // the cut down to the cave's bottom -- and the floor is the cave's own rock, a chunk's (World::caveOrTerrainM: the
        // item's own y picks it) -- and its walls stop a toss (Drops::WallF, caveSolidAt)
        const WalkWorld dropWorld = walkWorld();
        drops_.update(dt, dropWorld, player_.dead ? kNowhere : player_.pos,
                      player_.dead ? kNowhere : player_.eyePosition(),
                      world_.levelOn()
                          ? Drops::FloorF([this](float x, float y, float z) {
                                return world_.levelFloorBelowM(x, y, z);
                            })
                      : !caves_.empty() && dropWorld.terrain
                          ? Drops::FloorF([this, terrain = dropWorld.terrain](float x, float y, float z) {
                                return world_.caveOrTerrainM(x, y, z, [terrain](float tx, float tz) {
                                    TerrainMemo tm;
                                    return terrain->heightM(tx, tz, tm);
                                });
                            })
                          : Drops::FloorF(),
                      caves_.empty() ? Drops::WallF()
                                     : Drops::WallF([this](float x, float y, float z) { return caveSolidAt(x, y, z); }));
        // THE SOUND GOES WITH THE SNATCH, so it lands on the frame the item
        // leaves the ground rather than 360 ms later when the flight
        // arrives -- see ToolSounds::pickedUp for that engine's own note
        // about having got this the wrong way round first.
        //
        // ONE SOUND FOR A WHOLE PILE, and that is why snatchedNow stayed a
        // BOOL when the arrivals became a list. Several items leaving the
        // ground on one frame is one event to a listener; five copies of a
        // 60 ms sample starting on the same sample boundary is not five
        // pickups, it is a click.
        if (drops_.snatchedNow()) {
            toolSfx_.pickedUp();
            playerBody_.act("pickup_table", true, 0.6f);   // the body reaches for it (F5 -- see PlayerBody::act)
        }
        // EVERY ARRIVAL, NOT THE FIRST. See Drops::arrivedThisTick -- a
        // pile converges together now, so more than one can land on a
        // frame, and taking only one would drop the rest out of the world.
        for (const int back : drops_.arrivedThisTick()) {
            // NAMED BEFORE THE GIVE, and it has to be: give() only changes
            // what is in the HAND when the hand is empty, so asking name()
            // afterwards reports whatever you are still holding. Walking
            // over a dropped axe while carrying a pick said "picked up
            // stone pick", which is the one thing that did not happen.
            const char *what = held_.tool(back).name;
            held_.give(back);
            // A FRUIT YOU PICKED ON PURPOSE GOES INTO THE HAND, not just
            // into the kit -- see pickFruit and Drops::grabFrom. Cleared
            // whichever way it goes, so a later walk-over pickup of the
            // same kind does not steal the hand.
            if (back == selectOnArrive_) {
                held_.select(back);
                // ...and the press that picked it is still spent, because
                // the button may well still be down -- see spendEatPress.
                held_.spendEatPress();
                selectOnArrive_ = -1;
            }
            std::printf("v2: picked up %s\n", what);
            std::fflush(stdout);
        }
    }

    // Everything that has come off the static world: the solver, and the
    // pieces it is carrying. Before the arrows only because both want the
    // same frame's dt and this one also owns the clock they are timed on.
    segEnd(kSegDrops);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:physics");   // (the frame's middle by its parts)
    stepLoose(dt);

    // The shafts in the air. AFTER processInput, so one loosed this frame
    // starts moving on the frame it left rather than the next.
    // -- A SHAFT NEEDS A WIDER WORLD THAN A PAIR OF FEET --------------
    //
    // See kArrowSolidsM. Only while something is actually in flight: the
    // gather walks every resident chunk's solids, and paying that on every
    // frame of a walk in the woods to serve an arrow nobody has loosed
    // would be the wrong trade entirely.
    // WHERE IT WAS AND WHERE IT IS GOING -- see Arrows::LifeF, and
    // LifeHits::along for what is done with the pair.
    // ...AND THE PLAYER (user 2026-10-19: "let the player injur himself if they shoot themselves with an arrow ... have an
    // arrow do 1 damage"): a shaft that comes INTO the body's box from outside -- one shot straight up, falling back --
    // takes one point and drops at your feet (-2: spent, as off a kill). Loosed from the eye, a shaft starts INSIDE the
    // box, so it never hits you on the way out, and one shot at your own feet goes out through you and does not count.
    const auto onLife = [this](const Vec3 &a, const Vec3 &b, int shots) {
        if (vitals_.hp > 0 && !player_.fly) {
            const float hw = player_.halfWidth;
            const Vec3 lo(player_.pos.x - hw, player_.pos.y, player_.pos.z - hw);
            const Vec3 hi(player_.pos.x + hw, player_.pos.y + player_.eyeHeight() + 0.1f, player_.pos.z + hw);
            const auto inBox = [&](const Vec3 &p) {
                return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z;
            };
            // (V2_ARROW_SELF_LOG=1: where a falling shaft crosses your middle -- /arrowself)
            static const bool kSelfLog = std::getenv("V2_ARROW_SELF_LOG") != nullptr;
            const float midY = 0.5f * (lo.y + hi.y);
            if (kSelfLog && a.y >= midY && b.y < midY) {
                const float f = (a.y - midY) / (a.y - b.y);
                const float dx = a.x + (b.x - a.x) * f - player_.pos.x, dz = a.z + (b.z - a.z) * f - player_.pos.z;
                std::printf("v2: arrow down past you: %.2f m off your middle (x %.2f, z %.2f; the box is +-%.2f)\n",
                            double(std::sqrt(dx * dx + dz * dz)), double(dx), double(dz), double(hw));
                std::fflush(stdout);
            }
            if (!inBox(a)) {
                // the segment against the box (slabs)
                float t0 = 0.0f, t1 = 1.0f;
                const float o[3] = {a.x, a.y, a.z}, d[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
                const float l[3] = {lo.x, lo.y, lo.z}, h[3] = {hi.x, hi.y, hi.z};
                bool hit = true;
                for (int k = 0; k < 3 && hit; ++k) {
                    if (std::fabs(d[k]) < 1e-9f) {
                        hit = o[k] >= l[k] && o[k] <= h[k];
                        continue;
                    }
                    float ta = (l[k] - o[k]) / d[k], tb = (h[k] - o[k]) / d[k];
                    if (ta > tb) std::swap(ta, tb);
                    t0 = std::max(t0, ta), t1 = std::min(t1, tb);
                    hit = t0 <= t1;
                }
                if (hit) {
                    const int hp0 = vitals_.hp;
                    vitals_.hurt(kVitDmgPerPoint, "your own arrow came down on you");
                    std::printf("v2: an arrow hit you -> %d hp lost (%d left)\n", hp0 - vitals_.hp, vitals_.hp);
                    std::fflush(stdout);
                    return -2;
                }
            }
        }
        return arrowKill(a, b, false, shots);
    };
    if (!arrows_.footingWorld)
        arrows_.footingWorld = [this](const Vec3 &p) { return walkWorldRound(p, 2.0f, &footSolids_); };
    if (arrows_.inFlight() > 0) {
        const WalkWorld aw = wideWalkWorld(kArrowSolidsM);
        arrows_.update(dt, aw, onLife);
    } else {
        arrows_.update(dt, walkWorld(), onLife);
    }
    // ...and each one that stopped this tick lands with a thud, quieter the
    // further off it stuck. Drained here rather than inside the flight so
    // the sound is not fired from the 5 ms integration substep loop.
    for (const Vec3 &at : arrows_.landedThisTick())
        toolSfx_.arrowLanded(length(at - pos_));
    // ...AND EACH ONE TAKES A CHIP OUT OF WHAT IT HIT. Drained here for the
    // same reason the thud is: a carve re-meshes a chunk and must not run
    // from inside the 5 ms flight loop. See arrowChip.
    for (const Arrows::Impact &im : arrows_.impactsThisTick()) {
        // -- SPARKS OFF A SHAFT, THE SAME ONES A TOOL THROWS -----------
        //
        // (user 2026-09-17: "when the arrow makes contact with the
        //  environment, have sparks fly. the same sparks when a stone
        //  axe/pick hits something.")
        //
        // THE SAME CALL, not a copy of it. toolSparks is what the swing
        // throws -- one burst, one clash height, one colour -- and a second
        // entry point would be a second place for the ember to drift away
        // from the one the tools use.
        particles_.toolSparks(im.at, simMs_);
        arrowChip(im.at, im.dir);
    }

    // -- ...AND THEN IT GOES WITH WHAT IT LANDED IN --------------------
    //
    // (user 2026-09-20: "have the arrow go with whatever it landed on ...
    //  it should fall with the chunk for example, or go with the lifes
    //  peices. currently its stays in the air when shooting a fly".)
    //
    // AFTER BOTH OF THE ABOVE, AND THAT IS THE WHOLE ORDERING. A shaft
    // that killed something broke it into pieces inside arrows_.update
    // (arrowKill calls shatterFlyer), and a shaft that struck the world
    // knocked its chunk loose in the chip loop that just ran -- so this is
    // the first moment at which the thing it is standing in exists as a
    // body. Asking any earlier finds nothing and the shaft hangs in the
    // air, which is the report.
    //
    // THE SLACK IS THE CHIP'S OWN REACH. A shaft rests at the last point
    // OUTSIDE what it hit, so it is always a little proud of the surface;
    // half a metre covers that without letting it grab a piece it is
    // merely near.
    // ...BUT NOT WITH THE CHUNK ITS OWN HIT KNOCKED LOOSE (user 2026-10-24: "when shooting an arrow or spear, into
    // something, it sticks into the chunk and the chunk falls into the ground. remove this behavior. I want the arrow
    // and spear to get stuck where they land. the chunk gets uprooted though still"): a body born this tick is the
    // chip, and the shaft stays where it struck -- seated in what is behind the chip (Arrows::update's slide). A body
    // that was already loose (a log rolling, a falling trunk) still carries what lands in it.
    arrows_.attachRides([this](const Vec3 &p, double *gen, Vec3 *pos, float *q) {
        const int b = world_.bodyNear(p, 0.5f, gen);
        if (b >= 0 && simMs_ - *gen < 250.0) return -1;   // (the chip)
        if (b >= 0) world_.bodyPose(b, *gen, pos, q);
        return b;
    });
    // ...and every shaft already riding one is carried by it. Before the
    // draw and after the solver, so what is published is where the piece
    // actually is this frame rather than where it was last.
    arrows_.rideStep([this](int b, double gen, Vec3 *pos, float *q) {
        return world_.bodyPose(b, gen, pos, q);
    });
    // ...AND THE ONES STANDING IN ANIMALS -- see Arrows::lifeStep.
    arrows_.lifeStep([this](int slot, float *m, float *t) {
        // A MARCHER'S OWN FRAME, not its clip's -- see Bunnies::marcherFrame
        if (slot >= kMarchSlot0 && slot < kMarchSlot0 + kMarchSlots) {
            float im[9], it[3];
            if (!world_.flyerTransform(slot, im, it)) return false;
            return bunnies_.marcherFrame(slot - kMarchSlot0, m, t);
        }
        return world_.flyerTransform(slot, m, t);
    },
                     [this](int slot, const Vec3 &p) { return world_.flyerSolidAt(slot, p); });

    // -- ...AND THE SAME THREE THINGS FOR THE RIFLE'S ROUNDS -------------
    //
    // (user 2026-09-17: "also have the guns bullets take out a small chunk
    // of the environment much like the arrow does.")
    //
    // THE CHIP IS arrowChip, NOT A COPY OF IT. That function backs off
    // along the shaft and re-probes with swingRay, which is the ONE
    // classifier in this engine that decides rock-or-trunk-or-ground -- and
    // its own note says why a second opinion is the shape of every material
    // bug in this file. A bullet is a faster arrow; it should chip through
    // the same door.
    //
    // DRAINED HERE for the reason the arrow's is: a carve re-meshes a chunk
    // and must not run from inside the march loop.
    if (bullets_.inFlight() > 0) {
        const WalkWorld bw = wideWalkWorld(kBulletSolidsM);
        steerRounds();   // a round follows the animal it was fired at -- see Bullets::steer
        bullets_.update(dt, bw,
                        [this](const Vec3 &a, const Vec3 &b) {
                            breakWebsAlong(a, b);   // (a web in the round's way breaks; the round flies on)
                            return arrowKill(a, b, /*certain=*/true) != -1;
                        },
                        // ...AND THE LOOSE BODIES, which the walk world does not hold
                        [this](const Vec3 &a, const Vec3 &b) {
                            const Vec3 d = b - a;
                            const float l = length(d);
                            DebrisHit dh;
                            return l > 1e-5f && world_.debrisRay(a, d * (1.0f / l), l, &dh);
                        },
                        // ...AND THE FIGHTERS (fps.bat's bot, 2026-11-09: "let it shoot the player. the player can die.
                        // also let the player shoot the bot"): your rounds hurt him, his hurt you -- a round never
                        // strikes the one who fired it. The shooter's numbers (user 2026-11-09: "mimic call of duties
                        // damage" + "add range to the guns, the further the person is, the less damage the gun does"):
                        // 100 a life, a round 30 / 25 / 20 by the range between the two of you (fightDamage).
                        [this](int shooter, const Vec3 &, const Vec3 &p) {
                            const float apart = length(Vec3(bot_.walker.pos.x - player_.pos.x, 0.0f, bot_.walker.pos.z - player_.pos.z));
                            // A HEADSHOT IS WORTH MORE (user 2026-11-09: "can you make headshots worth more damage"): the
                            // shooter's x1.5 for a round in the top kHeadM of the body -- 45 / 37.5 / 30 by range
                            constexpr float kHeadM = 0.35f, kHeadMul = 1.5f;
                            // A TEAM FIGHTER'S ROUND (player/app_team.cpp): the other team's fighters, you if he is green
                            if (shooter >= kTeamShooter0) return teamRoundHits(shooter - kTeamShooter0, p);
                            if (shooter == 0 && teamOn_) {
                                // ...AND YOURS INTO A GREEN (a jack it passes through -- no friendly fire)
                                const int fi = teamBodyAt(p, /*notTeam=*/0);
                                if (fi >= 0) {
                                    const float fa = length(Vec3(fighters_[fi].walker.pos.x - player_.pos.x, 0.0f,
                                                                 fighters_[fi].walker.pos.z - player_.pos.z));
                                    const bool fh = teamHead(fi, p);
                                    if (fh) std::printf("v2: tdm  HEADSHOT\n");
                                    teamTakeHit(fi, p, fightDamage(fa) * (fh ? 1.5f : 1.0f), -1);
                                    return true;
                                }
                            }
                            if (shooter == 0) {
                                // A ZOMBIE (player/app_zombie.cpp): the same damage by range, his head twice
                                const int zi = zombieAt(p);
                                if (zi >= 0) {
                                    const Vec3 zp = zombies_[zi].walker.pos;
                                    const float za = length(Vec3(zp.x - player_.pos.x, 0.0f, zp.z - player_.pos.z));
                                    const bool zh = zombieHead(zi, p);
                                    if (zh) std::printf("v2: zombie HEADSHOT\n");
                                    // THE HUNTING RIFLE: TWO TO THE BODY, ONE TO THE HEAD (user 2026-11-19) -- 60 a round at any
                                    // range against his 100, twice that to the head; its round is known by its doubled crater
                                    const bool huntRound = std::abs(bullets_.resolvingMuzzle - kMuzzleHunt) < 1.0f;   // (its gun, by muzzle speed)
                                    const float zd = huntRound ? 60.0f : fightDamage(za);
                                    // (a hunting round in his head kills, whatever the round's hp -- "one shot to the head")
                                    zombieTakeHit(zi, p, huntRound && zh ? 1e6f : zd * (zh ? 2.0f : 1.0f));
                                    return true;
                                }
                                if (!botBodyAt(p)) return false;
                                const bool head = p.y >= bot_.walker.pos.y + 1.9f - kHeadM;
                                if (head) std::printf("v2: bot  HEADSHOT\n");
                                botTakeHit(p, fightDamage(apart) * (head ? kHeadMul : 1.0f));
                                return true;
                            }
                            if (player_.dead || deathAtMs_ >= 0.0 || !bootShown_) return false;   // (nothing hurts you under the loading screen)
                            const float dx = p.x - player_.pos.x, dz = p.z - player_.pos.z;
                            if (dx * dx + dz * dz > 0.38f * 0.38f || p.y < player_.pos.y || p.y > player_.pos.y + 1.9f)
                                return false;
                            fightHitYou(fightDamage(apart) * (p.y >= player_.pos.y + 1.9f - kHeadM ? kHeadMul : 1.0f));
                            particles_.hitSparks(p, simMs_, /*red=*/true);
                            if (!vitals_.alive()) {
                                ++bot_.kills;
                                std::printf("v2: bot  got you (%d kills)\n", bot_.kills), std::fflush(stdout);
                            }
                            return true;
                        });
    } else {
        // THE LAST ROUND'S IMPACT IS STILL IN THE LIST. See
        // Bullets::clearImpacts -- the shot that lands is the shot that
        // closes this gate behind itself, so without this the drain below
        // re-chips one hole every frame until another round is fired.
        bullets_.clearImpacts();
    }
    // -- ...AND NOTHING IN THE WORLD IS LEFT HANGING --------------------
    //
    // (user 2026-09-17: "create a mechanic layer for this ... then when a
    //  floating voxel is detected, turns into a rigid body.")
    //
    // ONE BOUNDED SLICE PER FRAME. It is doing a flood fill over a 9.6 m
    // region, which is far too much for one frame, so it does a few
    // thousand cells of it and comes back -- see stepFloatWatch. Called
    // unconditionally rather than behind a "did anything change" test:
    // what it is looking for is precisely the thing no single edit knows
    // it caused.
    if (physics_.available()) {
        const int made = world_.stepFloatWatch(physics_, simMs_);
        if (made && opt_.swingLog) {
            const auto fs = world_.floatStat();
            std::printf("v2: the float watch dropped %d bodies (%ld pieces, %ld voxels,"
                        " %ld queued)\n",
                        made, fs.piecesDropped, fs.voxelsDropped, fs.queued);
            std::fflush(stdout);
        }
    }

    // -- AND A SHAFT STANDING IN SOMETHING IS PICKED UP OFF THE WALL ----
    //
    // (user 2026-09-17: "just the arrow thats actually impacted into the
    //  terrain gets absorbed by the player. do not create another arrow.")
    //
    // NO DROP. The first cut spilled one at the impact, on the wheat's
    // terms -- and the wheat is CONSUMED when it pays out, so its drop IS
    // the plant. An arrow is still there, so a drop made two arrows out of
    // one: the real shaft in the wall and a second hovering beside it.
    //
    // WALKING UP TO IT IS THE WHOLE INTERACTION, which is what the rest of
    // the kit calls absorbing. kArrowAbsorbM is the radius a chip is
    // collected at, reused so that reaching for a thing is one distance in
    // this game rather than several.
    //
    // -- AND IT FLIES IN ON THE CHIP'S OWN CURVE ------------------------
    //
    // (user 2026-09-17: "when absorbing the arrow in the terrain, have to
    //  get absorbed by the player just like chunks from tools".)
    //
    // TWO CALLS FOR ONE COLLECT. takeStuckNear only takes the shaft off the
    // wall and starts it moving; stepGrabs walks the curve and reports the
    // frame it arrives, which is when the kit item and the sound are due.
    // Paying out at the START would be the old behaviour with an animation
    // bolted on -- you would have the arrow before it reached you.
    //
    // A LOOP RATHER THAN AN IF, because two shafts standing in the same
    // wall are collected together and each one is an arrow.
    if (arrowTool_ >= 0) {
        arrows_.takeStuckNear(pos_, kArrowAbsorbM);
        // ...AND KEPT NOWHERE (user 2026-10-14: "dont put the arrow in the hand when picking up the arrow. just dont store
        // it at all for the time being"): the shaft still comes to you and goes, the kit is not given one
        for (int n = arrows_.stepGrabs(pos_, dt); n > 0; --n) toolSfx_.pickedUp();
    }
    chunkBubble(toolSfx_, opt_.soundDir, simMs_);   // (a chunk taken pops like a bubble -- see chunkBubble)
    // ...AND A THROWN SPEAR COMES BACK TO THE KIT (Arrows::launchSpear) -- walked over, or lost off the world
    for (int n = Arrows::takeSpearsGot(); n > 0; --n)
        if (spearTool_ >= 0) {
            held_.give(spearTool_);
            toolSfx_.pickedUp();
        }
    {
        // (V2_CHIP_PROF=1: what the impacts cost, every 5 s; V2_BOT_NOCARVE=1: the fighters' rounds carve nothing)
        static const bool kChipProf = [] { const char *e = std::getenv("V2_CHIP_PROF"); return e && *e == '1'; }();
        static const bool kBotNoCarve = [] { const char *e = std::getenv("V2_BOT_NOCARVE"); return e && *e == '1'; }();
        static double profMs = 0.0, profAtMs = 0.0;
        static int profN = 0, profBotN = 0;
        for (const Bullets::Impact &im : bullets_.impactsThisTick()) {
            if (opt_.swingLog) {
                std::printf("v2: round hit (%.2f %.2f %.2f)\n", im.at.x, im.at.y, im.at.z);
                std::fflush(stdout);
            }
            const bool bot = im.from >= kTeamShooter0;
            if (bot && kBotNoCarve) continue;
            const auto t0 = std::chrono::steady_clock::now();
            // (its impact sound, as the fist's blow on what it met -- arrowChip; quieter the further off, the fighters' too)
            {
                const float d = length(im.at - pos_);
                gBulletChipGain = std::clamp(1.0f - (d - 2.0f) / 58.0f, 0.12f, 1.0f);
            }
            arrowChip(im.at, im.dir, im.chip);
            gBulletChipGain = 0.0f;
            profMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++profN, profBotN += bot ? 1 : 0;
        }
        if (kChipProf && simMs_ >= profAtMs) {
            std::printf("v2: chip prof  %d impacts (%d bots') in 5 s, %.1f ms carving (%.2f ms each: carve+mesh %.1f, hangers %.1f ms), debris %d\n",
                        profN, profBotN, profMs, profN ? profMs / profN : 0.0, world_.chipCarveMs, world_.chipHangMs,
                        physics_.available() ? physics_.liveBodies() : -1);
            world_.chipCarveMs = world_.chipHangMs = 0.0;
            std::fflush(stdout);
            profMs = 0.0, profN = profBotN = 0, profAtMs = simMs_ + 5000.0;
        }
    }

    // ...and the flock. It gathers its OWN colliders rather than taking the
    // six metres around the player that walkWorld carries: a butterfly is
    // up to eighty metres away and the trunks it has to miss are the ones
    // around IT. See Butterflies::decide for the clock that keeps that
    // affordable.
    // -- ...AND NONE OF IT HAPPENS IN THE PAUSE ROOM ------------------
    //
    // Every population below claims its sites from the lattice AROUND THE
    // PLAYER, and in the room the player is at (-4096, 2048, -4096). So a
    // tick in here gathered butterflies, songbirds, salmon, lily pads,
    // dragonflies and rabbits two kilometres up in the air over a hillside
    // four kilometres from the wood, and held their slots showing them --
    // which is the exact fault the editor's own branch below was written to
    // avoid, on the same band, for the same reason.
    //
    // -- AND NOTHING IS PAUSED WHILE THE BUTTONS ARE UP -----------------
    //
    // There was an `if (!pauseOpen_)` round everything below, and in the
    // room it was right: the player had LEFT, four kilometres up, and a
    // band that went on claiming sites round the camera gathered
    // butterflies, salmon, lily pads and rabbits over a hillside nobody
    // was standing on. The editor deck still has exactly that branch a
    // little further down, and still needs it.
    //
    // THE PANEL IS NOT A PLACE, so there is nothing to leave and nothing
    // to freeze. The player stands in the wood with three buttons hanging
    // in front of them and CAN STILL WALK AND LOOK -- which is what
    // settles it: a world where you move and nothing else does is not a
    // pause, it is a bug. Either the walk stops too or the wood keeps
    // living, and the wood keeping living is what "put the 3 balls in
    // front of the player IN GAME" describes.
    segEnd(kSegPhysics);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:life");   // (the frame's middle by its parts)
    gLifeProf.begin();
    hStart();
    lapBegin();
    // -- NO LIFE IN THE ARCADE (user 2026-09-29: "remove all the animals from
    //    the arcade mode. they shouldnt be there") -------------------------
    // Every population claims its sites round the PLAYER, and in the arcade
    // the player stands in the level -- so rabbits, bears and ducks were
    // born round Nuketown. None of them ticks while the level is on, and
    // their run of the flyer band is switched off once on the way in (a slot
    // nobody writes keeps what it last held -- see World::hideFlyerBand).
    // Particles, bullets and arrows are not life and carry on.
    // ...AND WITH NO GROUND (VoxelTerrain::groundless) there is nothing for life to
    // stand on: every population waits, its code kept, as in the arcade
    // [L]'s LIFE switch off (user 2026-10-11): every population as it is with no ground to stand on --
    // asleep, nothing ticks -- and, the frame it goes off, every instance of it hidden
    const bool lifeOff = !opt_.lifeOn;
    const bool arcadeLife = world_.levelOn() || world_.terrain.groundless || lifeOff;
    // ...BUT THE STREAMED GROUND IS GROUND (Lake Tahoe, 2026-10-10, user: "import the elk, the
    // moose, the buck, and deer into this new pine forest ... also the bear and the cubs",
    // "import the chickens and the chicks", "import the humming bird as well"): `groundless`
    // is set always, so not one population ticked on the clipmap. With ClipGround's height
    // behind the terrain (groundTopVox) the marchers and the perched birds wake -- ONLY the
    // species asked for (Bunnies::setOnlyKinds, Birds::setOnlySpecies); the rest of v1.6's
    // life (the fish, butterflies, critters, bees, eagles) keeps waiting.
    const bool streamLife = !lifeOff && !world_.levelOn() && world_.terrain.groundless && bool(world_.terrain.groundTopVox);
    if (lifeOff && lifeShown_) {
        world_.hideFlyerBand(0, kBeeSlot0 + kBeeSlots);          // butterflies .. bees, the marchers among them
        world_.hideFlyerBand(kCritterSlot0, kCritterSlots);      // the small ones
    }
    lifeShown_ = !lifeOff;
    // THE SONGBIRDS' PLACE (.vbplace 'life songbirds' -- the Grand Canyon, user 2026-10-30: "take all of the pine forest
    // life out of the canyons. besides the song birds", "keep the chipmunk", "put the cobra ... as well as the green
    // lizard"): the flying flock and the perched songbirds, and on the ground the chipmunk, the cobra and the green
    // gecko (app_load), the eagles with ravens beside them (ravens_), the flies -- no butterflies, owls, fish, frogs or bees: none
    // of them ticks, so none is ever born
    // ...OR THE CANYON INSIDE THIS MAP, WHERE YOU ARE (user 2026-10-31: "merge the canyons map to the pine forest map"):
    // its life inside its square, the forest's outside -- life is born in a ring round you, so the side of the edge you
    // stand on is the side whose life you meet (150 m of hysteresis: standing on the line does not flicker it). Only the
    // births change; the band whose owner stops ticking is cleared (the butterflies' run holds the flies and ravens)
    if (place().canyon && clip_.ok && streamLife && streamLifeSet_) {
        const double wx = clip_.originX + double(player_.pos.x), wz = clip_.originZ + double(player_.pos.z);
        const bool here = inCanyon(wx, wz, canyonHere_ ? 150.0 : -150.0);
        if (here != canyonHere_) {
            canyonHere_ = here;
            bunnies_.setCanyonKinds(here);
            birds_.owls = !here;
            world_.hideFlyerBand(0, kButterflySlots);
            if (here) world_.hideFlyerBand(kBeeSlot0, kBeeSlots);
            scape_.setCanyonHere(here);
            std::printf("v2: %s the Grand Canyon -- %s life and sound\n", here ? "into" : "out of", here ? "its" : "the forest's");
            std::fflush(stdout);
        }
    }
    // ...AND ANTARCTICA'S (place.h `arctic`, the island prototype -- user 2026-10-31: "add penguins and polar bears"): in its
    // square the penguins, the polar bear and the walrus are all the life there is -- no songbirds, butterflies, bees, owls,
    // frogs or eagles; out of it, the forest's (or the canyon's) again
    if (place().arctic && clip_.ok && streamLife && streamLifeSet_) {
        const double wx = clip_.originX + double(player_.pos.x), wz = clip_.originZ + double(player_.pos.z);
        const bool here = inArctic(wx, wz, arcticHere_ ? 150.0 : -150.0);
        if (here != arcticHere_) {
            arcticHere_ = here;
            if (here) bunnies_.setArcticKinds();
            else bunnies_.setCanyonKinds(canyonHere_);
            birds_.owls = !here && !canyonHere_;
            world_.hideFlyerBand(0, kButterflySlots + kBirdSlots);                        // butterflies / flies, perched birds
            world_.hideFlyerBand(kButterflySlots + kBirdSlots + kLakeSlots, kFlockSlots);  // the songbirds' flock
            if (here) world_.hideFlyerBand(kBeeSlot0, kBeeSlots), world_.hideFlyerBand(kEagleSlot0, kEagleSlots);
            std::printf("v2: %s Antarctica -- %s life\n", here ? "into" : "out of", here ? "the penguins' and polar bears'" : "the forest's");
            std::fflush(stdout);
        }
    }
    // (the canyon's own -- its flies and ravens -- only in the canyon; Antarctica has none of the forest's life either)
    // (...AND THE SUPERSTITIONS' -- user 2026-11-23, "the only life should be: scorpion, cobra, desert gecko, camel and
    //  baby, flies": the canyon's flies and none of the rest -- no bird, songbird, owl, eagle, raven, bee, butterfly or lake
    //  creature: sonoranOnly gates each below; the animals are app_load's list)
    const bool sonoranOnly = place().sonoranLife;
    const bool canyonLife = place().songbirdsOnly || canyonHere_ || sonoranOnly;
    const bool songOnly = canyonLife || arcticHere_;
    if (streamLife && !streamLifeSet_) {
        streamLifeSet_ = true;
        if (!songOnly) bunnies_.setStreamKinds();   // elk .. red fox, chipmunk, mouse, snake, beaver -- see setStreamKinds
        // the hummingbird, and v1.6's hand-made cardinal, robin and blue bird (user 2026-10-11)
        // (...and the wren -- user 2026-11-23, its song the user's wren.mp3)
        birds_.setOnlySpecies(kBirdHummingbird, 2 /*cardinal*/, 1 /*robin*/, 0 /*blue bird*/, kBirdWren);
        birds_.owls = !songOnly;   // ...and the great horned owl by night (user 2026-10-12 -- see Birds::owlSlot)
        if (sonoranOnly) {   // (the Superstitions: every bird's and the eagles' slots emptied once -- none ever ticks there)
            world_.hideFlyerBand(kButterflySlots, kBirdSlots);                            // perched birds
            world_.hideFlyerBand(kButterflySlots + kBirdSlots + kLakeSlots, kFlockSlots);  // the songbirds' flock
            world_.hideFlyerBand(kBeeSlot0, kBeeSlots), world_.hideFlyerBand(kEagleSlot0, kEagleSlots);
        }
    }
    // IN CINEMA, NOTHING SEES YOU (user 2026-09-29) -- see gLifeIgnoresPlayer
    gLifeIgnoresPlayer = cinema_;
    // (SEEDS IN THE HAND -- the flock comes to them: see gSeedLure)
    gSeedLure = !cinema_ && held_.ready() && std::strcmp(held_.name(), "seeds") == 0;
    gDayHour = clock_.tday * 24.0f;   // the life's schedule -- see ai/lifeclock.h
    {   // ...and the eye, for the life kept while seen (ai/lifeclock.h lifeKeepSeen)
        const Vec3 fw = forward();
        const float fl = std::sqrt(fw.x * fw.x + fw.z * fw.z);
        gLifeEye[0] = pos_.x, gLifeEye[1] = pos_.z;
        gLifeEye[2] = fl > 1e-4f ? fw.x / fl : 0.0f, gLifeEye[3] = fl > 1e-4f ? fw.z / fl : 1.0f;
        gLifeEyeOn = fl > 1e-4f;
    }
    if (arcadeLife != arcadeLifeHidden_) {
        arcadeLifeHidden_ = arcadeLife;
        if (arcadeLife) {
            world_.hideFlyerBand(0, kBeeSlot0 + kBeeSlots);          // butterflies .. bees
            world_.hideFlyerBand(kCritterSlot0, kCritterSlots);      // the small ones
        }
    }
    // (and on the streamed map: user 2026-10-12, "import the butterflies ... from v1.6")
    if ((!arcadeLife || streamLife) && !songOnly) flock_.update(dt, world_, player_.pos); gLifeProf.mark("flock");
    // ...and in their place in the Grand Canyon, its flies -- in the butterflies' run of the flyer band (ai/flies.h)
    if ((!arcadeLife || streamLife) && canyonLife && flies_.ready()) {
        flies_.update(dt, player_.pos);
        flies_.publish(world_, 0);
    }
    lap(kLapButterflies);
    // -- PERCHES ARE LOOKED FOR FURTHER OUT THAN COLLISION IS ----------
    //
    // solids_ is gathered at six metres, which is the distance the PLAYER
    // can walk into something. A bird may sit in any tree you can see, so
    // it needs its own query at its own radius -- handing it the collision
    // list confined the whole population to the few trunks within arm.s
    // reach of the player, which is not a wood full of birds.
    //
    // NOT EVERY FRAME. This is a wide query and the answer barely changes
    // while you walk: trees do not move, and a bird only consults it when a
    // perch has to be filled. Twice a second is instant to a player and
    // costs a fraction of what the collision query costs -- the JS engine
    // makes the same call about its own perch check for the same reason.
    ++frameTick_;
    // GATHERED FOR TWO SYSTEMS NOW, so it is no longer conditional on the
    // birds being ready: the bunnies sense obstacles out of this same list
    // (see Bunnies::blocked), and a bunny whose sensor is empty is a bunny
    // that walks through boulders. 115 m covers the bunnies' own 105.
    // FOUR WIDE GATHERS SHARE THIS HALF-SECOND CLOCK AND NONE OF THEM
    // SHARE A FRAME -- see the three below, which carry the reasoning.
    // This one keeps tick 0 because it is the widest of the four: 115 m of
    // colliders is every chunk in a square a hundred metres across.
    if ((frameTick_ % 30) == 0) {
        world_.collidersNear(player_.pos, kLifeGatherM, &perches_);   // the animals' far ring -- see kBigSpawnM
        // ...AND THE STREAMED WOOD'S TRUNKS (Lake Tahoe, 2026-10-10): the template's
        // collidersNear has no trees, so the animals walked through the lidar trunks and
        // the birds had nothing to perch on -- TreeStream keeps them (see crownsNear)
        if (clip_.ok) {
            const size_t before = perches_.size();
            trees_.crownsNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, kLifeGatherM, clip_.originX,
                              clip_.originZ, clip_.datumY, &perches_);
            // ...AND THE SAME CROWNS SAY HOW WOODED IT IS (user 2026-10-11: "I dont hear
            // birds"): the grown trees within kWoodsM, none to a couple = open, a dozen =
            // a wood. The bird bed, the woods calls and the wind-in-trees bed all read it.
            constexpr float kWoodsM = 30.0f;
            int crowns = 0;
            for (size_t k = before; k < perches_.size(); ++k) {
                const float dx = perches_[k].cx - player_.pos.x, dz = perches_[k].cz - player_.pos.z;
                crowns += dx * dx + dz * dz <= kWoodsM * kWoodsM;
            }
            streamCrowns_ = crowns;
            streamWoods_ = clampf((float(crowns) - 2.0f) / 10.0f, 0.0f, 1.0f);
            static const bool kPerchLog = std::getenv("V2_PERCH_LOG") != nullptr;   // a MEASURING switch
            if (kPerchLog && (frameTick_ % 600) == 0)
                std::printf("v2: perches %zu crowns (%zu in all) round %.0f %.0f\n", perches_.size() - before,
                            perches_.size(), double(player_.pos.x), double(player_.pos.z));
        }
    }
    lap(kLapPerchGather);
    colCache_.tick(nowSeconds());   // the life's column answers expire on this clock -- see colcache.h
    // THE FLOOR AND THE WATER, for the ones that forage on the ground -- see Birds::ground
    if (!birds_.ground) {
        birds_.ground = [this](float x, float z) { return lifeGroundM(x, z); };
        // ...a lake on the streamed map too, and no beach (user 2026-10-31: "take life off the beaches except for the
        //  crabs" + "birds fly underwater": lifeWet never saw the streamed lakes, so a bird foraged on the lake's bed)
        birds_.wet = [this](float x, float z) { return lifeLakeAt(x, z) || lifeSand(x, z); };
    }
    // NO SONGBIRDS OR BUTTERFLIES IN THE DESERT (user 2026-10-24) -- the perched birds, the flying flock, the butterflies
    // (not in a songbirds' place -- the canyon's scrub is where they ARE: see songOnly)
    if (clip_.ok && !birds_.barren && !songOnly)
        birds_.barren = flock_.barren = flock2_.barren = [this](float x, float z) { return lifeWood(x, z) == kWoodDesert; };
    birds_.night = world_.sky.sunDir().y < -0.05f;   // the owls' hour: the sun ~3 degrees under (Birds::owlSlot)
    if ((!arcadeLife || streamLife) && !arcticHere_ && !sonoranOnly) birds_.update(dt, perches_, player_.pos); gLifeProf.mark("birds");   // (none in Antarctica)
    lap(kLapBirds);
    // WHAT LIVES ON THE WATER. Ticked beside the birds because it is the
    // same kind of thing -- a small population that follows the player --
    // and published in the same window, so the flyer band is written once.
    // THE PADS REACH AS FAR AS THE GROUND DOES -- see LakeLife::padReachM.
    // Taken from the world's own ring rather than hard-coded, so --view
    // moves both together and they cannot drift apart.
    // WHICH WOOD -- the betta is the cherry's own fish, see LakeLife::wood.
    // Set once rather than per frame would be enough, but this is where the
    // lake's other per-frame knob is and one place is easier to keep right.
    if (!lake_.wood) lake_.wood = [this](float x, float z) { return lifeWood(x, z); };
    lake_.padReachM =
        float(maxi(1, world_.viewChunks)) * float(CHUNK_VOX) * VOXEL_M;
    // ...and the still ones to the far ring's edge (user 2026-09-30: "give
    // the lilly pads an infinite render distance") -- see farPadTick
    lake_.farPadReachM = float(maxi(world_.viewChunks, world_.farChunks)) * float(CHUNK_VOX) * VOXEL_M;
    // THE FISH ON THE STREAMED MAP TOO (user 2026-10-11: "port all the fish from v1.6 into the current
    // v1.7"): every v1.6 fish in Tahoe's lakes, the lake's other life left out (LakeLife::openWater) --
    // while [L]'s LIFE is on, and its WORLD box's water (no lake, no fish: hidden the frame it goes)
    lake_.openWater = streamLife;
    // (the ground's repaint done -- its lakes back or gone -- the lake's field is cut again)
    if (clip_.ok) {
        if (clipRepaintWas_ && !clip_.refreshMask_) lake_.remeasure();
        clipRepaintWas_ = clip_.refreshMask_ != 0u;
    }
    const bool lakeLive = ((!arcadeLife && !streamLife) || (streamLife && opt_.showWater)) && !songOnly;   // (and the frogs)
    if (!lakeLive && lakeShown_) world_.hideFlyerBand(kButterflySlots + kBirdSlots, kLakeSlots);
    lakeShown_ = lakeLive;
    // THE STOCKED WATER AT /fishing 2 (user 2026-11-22: "add some fish there" -- the creek is too shallow for the open
    // water's 1.2 m): world (-1334, 3128) on the North Cascades, 250 m round, kept on its world point as the origin moves
    if (clip_.ok && place().name == "diablo") {
        lake_.stockX = float(-1334.0 - clip_.originX), lake_.stockZ = float(3128.0 - clip_.originZ), lake_.stockR = 250.0f;
    } else {
        lake_.stockR = 0.0f;
    }
    if (lakeLive) lake_.update(dt, world_.terrain, player_.pos, forward());
    // ...AND ANY DUCKLING THAT WEPT THIS TICK GETS ITS DROPLET. The lake
    // queues world points rather than reaching into the particle pool --
    // see LakeLife::cryTick -- so this is the one line that joins them, and
    // it is the same shape as the arrow's landed/impact drains above.
    for (const Vec3 &t : lake_.tearsThisTick()) particles_.tear(t, simMs_);
    // ...AND ANY FISH THAT BROKE THE SURFACE, its ring of spray -- if you are near enough to see it
    for (const Vec3 &sp : lake_.splashesThisTick())
        if (lengthSq(sp - player_.pos) < 60.0f * 60.0f) particles_.splash(sp, simMs_), lifeVoices_.splashAt(sp);   // (+ its sound)
    tickChunkSplashes();   // ...and any chunk falling into the water (see tickChunkSplashes)
    // ...AND THE SHARK'S BITE, as a cat's is taken (user 2026-10-11: "have the shark attack the person")
    if (lakeLive && lake_.biteThisTick() > 0) {
        static const bool kNoBite = std::getenv("V2_NO_BITE") != nullptr;   // (the cats' TEST knob too)
        if (kNoBite) std::printf("[bite] shark for %d (V2_NO_BITE: not taken)\n", lake_.biteThisTick());
        else vitals_.hurt(lake_.biteThisTick(), "a shark bit you");
        std::printf("v2: a shark bit you (-%d of 20)\n", lake_.biteThisTick());
    }
    if (lakeLive) lake_.publish(world_); gLifeProf.mark("lake");
    lap(kLapLake);
    // THE GROUND THE FLOCK FOLLOWS IS THE ONE EVERYTHING ELSE STANDS ON,
    // handed in rather than reached for -- see BirdFlock::update. The
    // generator's own height, not the walk's: a bird does not care about a
    // hole somebody dug, and asking the edit layer would cost a scan per
    // lookahead sample per bird per frame.
    // (and on the streamed map, over its own ground: user 2026-10-12, "I also dont really see any song birds
    //  flying in the air? can you import this feature from v1.6")
    if ((!arcadeLife || streamLife) && !arcticHere_ && !sonoranOnly) flock2_.update(dt, player_.pos,
                   [this](float x, float z) {
                       if (clip_.ok) return lifeAirFloorM(x, z);   // (over a lake its surface, not its bed)
                       const int i = int(std::floor(x / VOXEL_M)), j = int(std::floor(z / VOXEL_M));
                       return float((colCacheOn() ? colCache_.heightVox(world_.terrain, i, j)
                                                  : world_.terrain.heightVox(i, j)) + 1) * VOXEL_M;
                   },
                   // ...AND THE WOOD, which a bird thirty metres up was
                   // argued not to need -- see the note over its update.
                   &perches_);
    if ((!arcadeLife || streamLife) && !arcticHere_ && !sonoranOnly) flock2_.publish(world_, kButterflySlots + kBirdSlots + kLakeSlots); gLifeProf.mark("flock2");
    // THE PLAYER'S BODY (player/playerbody.h) -- shown in F5's two outside views and while the
    // cinema rig has the camera; sent with the eagles' flush below (or its own, when they are off)
#if V2_LIVE
    // THE BODY RELOADS LIVE (user 2026-10-12: "onluy loads on startup? can you make it update live under blink?"): once
    // a second the body's rig.txt is looked at, and a new one -- a re-bake by tools/bake_player*.py -- is loaded over
    // the running game: its parts come in as new flyer models (the old ones are let go of, as the mushrooms' regrow
    // does) and get their own colour tables. The first look after a code reload loads it once too.
    {
        static double nextLook = 0.0;
        static std::filesystem::file_time_type seen{};
        static bool looked = false;
        if (simMs_ >= nextLook) {
            nextLook = simMs_ + 1000.0;
            const auto envOn = [](const char *n) {
                const char *e = std::getenv(n);
                return e && *e && *e != '0';
            };
            const char *rel = envOn("V2_PLAYER_TD")  ? "game/assets/playertd"
                            : envOn("V2_PLAYER_5CM") ? "game/assets/player5cm"
                            : envOn("V2_PLAYER_1CM") ? "game/assets/player1cm"
                                                     : "game/assets/player";   // (as app_load.cpp picks it)
            const std::string dir = asset(rel);
            std::error_code ec;
            auto t = std::filesystem::last_write_time(dir + "/rig.txt", ec);
            // ...and the user's drawing of the head and torso (PlayerBody::applyEdit): a save in MagicaVoxel reloads too
            for (const char *ef : {"/edit/head_torso.vox", "/edit/head_torso.txt"}) {
                std::error_code ec2;
                const auto te = std::filesystem::last_write_time(dir + ef, ec2);
                if (!ec2 && te > t) t = te;
            }
            if (!ec && (!looked || t != seen)) {
                const bool first = !looked;
                looked = true;
                seen = t;
                if (playerBody_.load(world_, dir)) {
                    world_.assignModelTables();
                    // (every body slot off first: a body of fewer parts would leave the old ones standing)
                    for (int s = 0; s < kPlayerBodySlots; ++s)
                        world_.setFlyerInstance(kPlayerBodySlot0 + s, 0, nullptr, 0, 0, 0, nullptr, false);
                    // ...AND THE FIRST-PERSON HAND, which is the body's own right arm (user 2026-10-12: "make sure to
                    // also texture the hand too when in first person"): rebuilt from the new rods, in place
                    for (int ti = 0; ti < held_.count(); ++ti) {
                        const int bm = held_.tool(ti).bare;
                        if (bm < 0) continue;
                        VoxModel arm;
                        int sx = 0, sy = 0, sz = 0;
                        if (bareArmVox(asset("game/assets/player"), &arm) &&
                            world_.replaceHeldVox(bm, arm, "bare arm", &sx, &sy, &sz))
                            held_.setBare(ti, bm, sx, sy, sz, kBareArmPose);
                        break;
                    }
                    world_.assignModelTables();
                    if (!first) std::printf("v2: player body reloaded live from %s\n", dir.c_str());
                }
            }
        }
    }
#endif
    // THE BODY DOES WHAT HE DOES (user 2026-10-12: "add all of those animations to the player model"): the state
    // picks the clip -- swimming, crouched, sprinting, in the air, the rifle up, dead -- and the hand's swings and
    // the hurts lay one-shots over it (bodyActs). Shown dead too now: the death clip, held where he fell.
    bodyActs(playerBody_, held_, vitals_.hp);
    {
        PlayerBody::State bs;
        bs.airborne = !player_.onGround && !player_.fly && !player_.swimming();
        bs.flying = player_.fly;
        bs.swimming = player_.swimming();
        bs.dead = player_.dead;
        bs.crouch = player_.proneAmount() > 0.0f ? 1.0f : player_.crouchAmount();
        bs.gun = held_.ready() && held_.carrying() && held_.tool(held_.selected()).ads;
        bs.aiming = bs.gun && held_.adsAmount() > 0.5f;
        // THE BOW IN F5 (user 2026-10-20: "create a correct bow/draw back animation when in 3rd person")
        // ...ON THE TOOL IN THE HAND, NOT THE ONE CHOSEN (user 2026-10-20: "when switching the bow to the hand in 3rd
        // person, it seems to get much bigger very briefly"): a scroll off the bow chose the next slot at once while
        // the bow was still leaving the fist, so the arms let go of it and heldInFist drew it the tools' way, at the
        // first-person 1.593 -- four frames of a 1.4 m bow hanging from his right hand
        bs.bow = held_.ready() && held_.tool(held_.drawnTool()).bow && held_.tool(held_.drawnTool()).carried;
        bs.draw = bs.bow ? held_.bowDraw() : 0.0f;
        // THE TOOL'S SWING, the hand's own clock (HeldItem::swingT) -- see PlayerBody::poseSwing
        {
            const bool tool = held_.ready() && held_.shown && !held_.tool(held_.drawnTool()).models.empty() &&
                              held_.tool(held_.drawnTool()).takes != Takes::Nothing;
            bs.swing = tool ? held_.swingT() : -1.0f;
        }
        // THE SPEAR IN F5 (user 2026-10-25: "THERES NO animation for the spear being thrown by the player in 3rd person"):
        // the wind-up on the hand's own clock (spearCockS_ over kSpearWindS), the throw over kSpearThrowMs from the
        // release (throwSpear) -- see PlayerBody::poseSpear
        {
            constexpr double kSpearThrowMs = 380.0;
            const bool spearSel = spearTool_ >= 0 && held_.ready() && held_.carrying() && held_.selected() == spearTool_;
            bs.spearCock = spearSel && spearCockS_ > 0.0f ? std::min(1.0f, spearCockS_ / kSpearWindS) : -1.0f;
            const double since = simMs_ - spearThrowAtMs_;
            bs.spearThrow = since >= 0.0 && since < kSpearThrowMs ? float(since / kSpearThrowMs) : -1.0f;
            // THE ROD'S CAST IN F5, ON THE SPEAR'S POSE (user 2026-11-28: "the fishing rod isnt playing the animation correctly
            // when its casting. fix the third person animations"): its cast moved only the first person's hand (tickRodLine's
            // nudge) -- out here his arm held still while the line flew. Now the arm goes up and back over his shoulder as the
            // left button draws it (rodCharge_, rodCast_ 1) and whips over the top and through on the release (rodCast_ 2,
            // kRodThrowS from the flick) -- the overhead cast the first person shows; the rod in his fist rides the arm.
            // (Plain assignments, no block of their own: blink names this function's local types by its block count)
            constexpr float kRodThrowS = 0.40f;
            const bool rodArm = rodTool_ >= 0 && held_.ready() && held_.drawnTool() == rodTool_;
            bs.spearCock = rodArm && rodCast_ == 1 ? std::max(0.02f, std::min(1.0f, rodCharge_)) : bs.spearCock;
            bs.spearThrow = rodArm && rodCast_ == 2 && rodFlickS_ < kRodThrowS ? rodFlickS_ / kRodThrowS : bs.spearThrow;
            // (...on the ROD's angles: up and back, then down through -- PlayerBody's kRodBack; the spear's took it down)
            gBodyRodCast = rodArm && rodCast_ != 0;
        }
        // FIRST PERSON TOO, as a SHADOW (user 2026-10-12: "I cant see my character shadow in first person"): the
        // body is always posed and published; in first person its pieces wear kMaskShadow -- the sun and the
        // bounces meet it, the camera does not (the eye is inside its head)
        // (...BUT NOT THE RAGDOLL: dead, the body lies where it fell and the camera rising off it looks at it)
        // JACK IN THE CANOE (user 2026-11-28: "put jack in third person in the canoe"): seated in its middle, facing its bow,
        // the riding pose (PlayerBody: `feet` is the seat, his hips' underside on it) -- the whole of him, whatever the view
        // (a vehicle's camera is always the chase camera behind it). Every other vehicle still hides him (below)
        const bool inCanoe = car_.on && car_.shown && carSpec_.name == "canoe"; gBodyCanoe = inCanoe;   // (his legs in the hull -- PlayerBody::poseRide)
        constexpr float kCanoeSeatM = 0.25f;   // (the seat over the waterline car_.pos stands on: the keel 15 cm under it)
        // (in the canoe in FIRST PERSON too, his shadow alone -- the eye is in his head there: user 2026-11-28, "when I go in
        //  first person on the boat. let he keep holding whatevers in my hand in first person" -- tickBoat's seat camera)
        world_.playerBodyShadowOnly = view_ == 0 && !cineRig_ && !(player_.dead && playerBody_.ragdollOn());
        // THE OAR'S STROKE (user 2026-11-29: "create a canoing animation in third person and first person when the user
        // presses w"): W (or S) in the canoe with the oar in hand strokes it, a stroke every kStrokeS, round and round; let
        // go, it eases out over kPaddleOutS (and in over kPaddleInS). Third person: PlayerBody::posePaddle on this clock.
        // First person: the oar in the hand on the same stroke (HeldItem's nudge) -- reached forward and dipped at the
        // catch, pulled back along the hull, lifted out and carried forward again
        {
            constexpr float kStrokeS = 1.15f, kPaddleInS = 0.25f, kPaddleOutS = 0.35f; canoeOarAuto(held_, inCanoe);   // (the oar in the hand by itself -- canoeOarAuto)
            static float paddlePh = 0.0f, paddleW = 0.0f;
            int oarT = -1;
            if (held_.ready() && held_.carrying()) {
                const int t = held_.drawnTool();
                if (t >= 0 && std::string(held_.tool(t).name) == "oar") oarT = t;
            }
            const bool stroking = inCanoe && oarT >= 0 && (car_.w || car_.s) && !player_.dead;
            paddleW = stroking ? std::min(1.0f, paddleW + float(dt) / kPaddleInS) : std::max(0.0f, paddleW - float(dt) / kPaddleOutS);
            if (oarT < 0 || !inCanoe) paddleW = 0.0f;
            if (paddleW > 0.0f) {
                paddlePh += float(dt) / kStrokeS;
                paddlePh -= std::floor(paddlePh);
            } else {
                paddlePh = 0.0f;
            }
            {   // (a TEST knob: V2_PADDLE_LOG -- what the stroke's clock sees, every 60 frames)
                static const bool kLog = std::getenv("V2_PADDLE_LOG") != nullptr;
                static int n = 0;
                if (kLog && ++n % 60 == 0)
                    std::printf("paddle: canoe %d oar %d w %d s %d -> weight %.2f phase %.2f (drawn %s)\n", int(inCanoe), oarT, int(car_.w),
                                int(car_.s), double(paddleW), double(paddlePh),
                                held_.ready() && held_.drawnTool() >= 0 ? held_.tool(held_.drawnTool()).name : "-"),
                        std::fflush(stdout);
            }
            bs.paddle = paddleW > 0.0f ? paddlePh : -1.0f;
            gPaddleFlip = paddleW * paddleW * (3.0f - 2.0f * paddleW);
            bs.paddleW = paddleW;
            if (paddleW > 0.0f) {
                // (the hand's pose units -- the spear's lift is 4.2: forward z, up y, the head tipped forward by pitch)
                constexpr float kPull = 0.6f, kPi = 3.14159265f;   // (PlayerBody::kPaddlePull)
                float z, y, pitch;
                if (paddlePh < kPull) {
                    const float s0 = paddlePh / kPull, s = s0 * s0 * (3.0f - 2.0f * s0);
                    z = 3.0f - 5.0f * s, y = -1.8f, pitch = 0.35f - 0.6f * s;
                } else {
                    const float r0 = (paddlePh - kPull) / (1.0f - kPull), r = r0 * r0 * (3.0f - 2.0f * r0);
                    z = -2.0f + 5.0f * r, y = -1.8f + 2.4f * std::sin(r * kPi), pitch = -0.25f + 0.6f * r;
                }
                const float e = paddleW * paddleW * (3.0f - 2.0f * paddleW);
                held_.nudgeTool = oarT;
                // (...TURNED BLADE DOWN, as in his fist: kOarOver more pitch tips the blade over forward and down into the
                //  water, the grip end up toward the eye -- gPaddleFlip's first-person half)
                constexpr float kOarOver = 2.3f;
                held_.nudgeX = 0.0f, held_.nudgeY = y * e, held_.nudgeZ = z * e, held_.nudgePitch = (pitch + kOarOver) * e;
            } else if (oarT >= 0 && held_.nudgeTool == oarT) {
                held_.nudgeTool = -1;
            }
        }
        // ON A HORSE (tickRide): seated on its saddle, facing the way it goes
        tickRide(dt);
        bs.riding = bunnies_.ridden() >= 0;
        if (inCanoe) {
            bs.riding = true, bs.airborne = bs.flying = bs.swimming = false, bs.crouch = 0.0f;
            const float th = car_.yaw;
            // (getting in: carried from where his feet were onto the seat -- boardBlend, the camera's own blend)
            const float bu = boardBlend();
            const Vec3 seat = car_.pos + Vec3(0.0f, kCanoeSeatM, 0.0f), from = boardFeet();
            playerBody_.publish(world_, dt, bu < 1.0f ? from + (seat - from) * bu : seat, Vec3(std::sin(th), 0.0f, std::cos(th)),
                                bs, !cinema_);
        } else if (bs.riding) {
            bs.airborne = false;
            const float th = rideHeading();
            // (on the saddle as the horse stands, and gliding onto it -- rideShift_, the eye's own)
            playerBody_.publish(world_, dt, player_.pos + Vec3(0.0f, rideSeatM() + player_.stepLag(), 0.0f) + rideShift_,
                                Vec3(std::sin(th), 0.0f, std::cos(th)), bs, !cinema_);
        } else
        playerBody_.publish(world_, dt, player_.pos + rideShift_, forward(), bs, !cinema_); gLifeProf.mark("body");   // (+ the glide down off a horse)
        // ...BUT NOT IN THE VR SHOWCASE (user 2026-11-06: "remove jack" -- the lumberjack stood in the scene in cinema)
        // (...NOR IN CINEMA -- user 2026-11-17: "when I go in cinema mode... hide the player": following a creature the
        //  rig's camera stood off the body and filmed it, and in F5 it stood in every shot; publish's `show` above is
        //  !cinema_ -- the whole body, its shadow too, back the frame cinema ends)
        // (...BUT asseteditor.bat's animal room HAS HIM -- user 2026-11-18: "the asset editor doesnt have a player in 3rd
        //  person. port in the jack player": F5 shows the body there, as on earth.bat -- vrOrbit is vr.bat and the trees only)
        if (vrOrbit()) world_.hideFlyerBand(kPlayerBodySlot0, kPlayerBodySlots);
        // ...NOR AT THE WHEEL (user 2026-11-19, a recording -- a long thin stepped shadow across the road moving with the
        // car: "the shadows seem to be moving with the car??? it looks wrong"): the first person's shadow-only body was
        // posed where you sat, its hand's item (the rod, the spear) with it, and cast that line from inside the car. In a
        // vehicle your shadow is the vehicle's
        if (car_.on && !inCanoe) world_.hideFlyerBand(kPlayerBodySlot0, kPlayerBodySlots);   // (but the canoe's seat -- above)
    }
    // ...AND THE BOT, when /bot has summoned him (player/app_bot.cpp): his mind, his step, his body -- before the flush
    tickBot(dt);
    // ...AND THE ZOMBIES (/zombie, fps.bat's --zombie -- player/app_zombie.cpp): at you, clawing -- before the flush too
    tickZombies(dt);
    tickTeam(dt);   // (team deathmatch -- player/app_team.cpp)
    // IN A LEVEL THE DEATH CHUNKS GO AFTER 5 s (fps.bat, 2026-11-09: "make the death chunks clean up after 5 seconds
    // meaning they dissapear") -- yours and the bot's; the wood's meat stays (it is food there)
    if (world_.levelOn() && physics_.available()) world_.retireMeatOlderThan(physics_, simMs_, 5000.0);
    // ...AND ROADKILL EVERYWHERE (user 2026-11-12: "the meat from the roadkill is not dissapearing"): its own short life
    if (physics_.available()) world_.sinkExpiredMeat(physics_, simMs_);
    // ...AND THE OTHER PLAYERS (player/app_net.cpp): what came in, ours out, theirs posed -- before the flush too
    tickNet(dt);
    // ...and the eagles wheeling over the birch (ai/eagles.h)
    // (a songbirds' place keeps them -- "keep the bald eagles in the canyons", user 2026-10-30 -- and has its RAVENS
    //  beside them: ravens_, Eagles::ravens, "crreate me raven in game in the canyons")
    const bool eaglesFlush = (!arcadeLife || streamLife) && eagles_.ready();
    if (!arcadeLife || streamLife) {   // (the streamed map's too: user 2026-10-12 -- see eagles_.wood)
        // (the Grand Canyon's ravens first: eagles_.publish flushes the band)
        if (ravens_.ready() && canyonLife && !sonoranOnly) {   // (in a map with the canyon inside: only in its square)
            ravens_.update(dt, player_.pos);
            ravens_.publish(world_, kRavenBand0);
        }
        // (THE TRAILER'S EAGLE, user 2026-12-10 -- ai/eagles.h pin: V2_EAGLE_PIN="ahead up right r dir ph" puts eagle 0 on a
        //  circle round a point that rides the camera, ahead along the level look, up over the eye, to its right, so it
        //  wheels across the shot however the path climbs. Unset: nothing -- never in the game)
        static const char *eaglePin = std::getenv("V2_EAGLE_PIN");
        if (eaglePin && *eaglePin && eagles_.ready()) {
            // (a 7th value, flap: 1 = it beats its wings the whole take, never soars -- user 2026-12-10)
            float ah = 40.0f, up = 12.0f, rt = 0.0f, r = 14.0f, dir = 1.0f, ph = 0.0f, flap = 0.0f;
            std::sscanf(eaglePin, "%f %f %f %f %f %f %f", &ah, &up, &rt, &r, &dir, &ph, &flap);
            const float yr = yaw_ * 0.017453293f, fx = std::sin(yr), fz = -std::cos(yr);   // (the look, level; right = (-fz, fx))
            eagles_.pin(0, pos_.x + fx * ah - fz * rt, pos_.y + up, pos_.z + fz * ah + fx * rt, r, dir, ph, flap != 0.0f);
            for (int k = 1; k < kEagleSlots; ++k) eagles_.killSlot(k);   // (the one eagle: no second speck wandering in)
        }
        if (!arcticHere_ && !sonoranOnly) eagles_.update(dt, player_.pos);   // (no eagles over Antarctica -- their band cleared on the way in)
        if (!sonoranOnly) eagles_.publish(world_);
        gLifeProf.mark("eagles");
    }
    if (playerBody_.ready() && !eaglesFlush) world_.flushFlyerInstances();
    lap(kLapFlock);
    // ...AND THE BUNNIES, on the generator's ground for the reason the
    // songbirds are: a rabbit does not care about a hole somebody dug, and
    // asking the edit layer would cost a scan per probe per animal.
    // ON THE DECK THE EDITOR OWNS THIS BAND AND THE POPULATION DOES NOT
    // TICK AT ALL. Not an optimisation: fill() claims sites from the
    // lattice around the PLAYER, and the player is four kilometres away at
    // y 512, so a tick here would spawn ten rabbits on whatever hillside
    // happens to lie under the stage and hold nine slots showing them.
    if (world_.staged()) {
        // the deck's tree (user 2026-10-23: trees, not the toucan -- see stageSubject); the editor stays down
        // ...IN THE WOOD'S WIND (user 2026-10-29: "wind doesnt seem to work on the trees in the asset editor"): the
        // shared gust moves on where the wood was left (windTick, which the wood's own branch skips here), and the
        // tree leans by it as a tree there would (TreeStream::deckLean; publishDeckTree draws it)
        deckLeanX_ = deckLeanZ_ = 0.0f;
        deckPieceX_.clear(), deckPieceZ_.clear();
        // ...AND ON ASSET.BAT TOO (user 2026-11-28: "the trees are glitching ... make sure the trees have foilage sway"): it runs
        // with no map (--no-clip) and no wind field (--no-wind), and the deck's sway asked for both -- the tree stood rigid.
        // Without a map the gust is taken at the room's own spot; without the field, a steady moderate breeze off the west
        if (!trees_.modelsLoading()) {
            const Vec3 breeze = opt_.windOn ? windField().prevailing() : Vec3(4.0f, 0.0f, 1.5f);
            trees_.windTick((clip_.ok ? clip_.originX : 0.0) + double(woodPos_.x), (clip_.ok ? clip_.originZ : 0.0) + double(woodPos_.z),
                            breeze, float(dt));
            if (!deckTrees_.empty() && deckTrees_[size_t(deckTree_)].sways)
                trees_.deckLean(deckTrees_[size_t(deckTree_)], float(dt), &deckLeanX_, &deckLeanZ_, &deckPieceX_, &deckPieceZ_);
        }
        if (!gHomeRoom) publishDeckTree();   // (the player's room: empty -- setHomeRoom)
        // ...and the bare hand, whatever the kit holds (see deckHandWas_)
        if (held_.ready() && held_.bareTool() >= 0 && !deckCow() && !redstoneOn() && !gHomeRoom) {   // (asseteditor.bat's animal room, and redstone.bat's barrel tools -- user 2026-12-12 "the tools keep dissapearing": your kit, as on earth.bat)
            if (deckHandWas_ < 0) deckHandWas_ = held_.selected();
            held_.select(held_.bareTool());
        }
    } else {
      if (!arcadeLife || streamLife) {   // see arcadeLife -- the populations through the critters
        { const Vec3 f = forward(); bunnies_.setFacing(f.x, f.z); }   // see colonyOrder
        // THE SURFACE A SWIMMER FLOATS ON -- see Bunnies::swims. The lake
        // line WaterField tops its water at, (line + 1) voxels; only ever
        // asked where lifeWet already said there is water.
        // CACHED PER METRE, because it is asked a LOT -- every body sample of
        // every swimmer every frame, and a whole chase grid at once -- and
        // lakeColumn is the terrain's noise, uncached. A lake's line is flat,
        // so a metre cell is exact enough; the cache is dropped every few
        // seconds so an edit or a far move cannot leave it stale.
        if (simMs_ - waterTopAtMs_ > 3000.0) waterTopCache_.clear(), waterTopAtMs_ = simMs_;
        if (!bunnies_.pasture)
            bunnies_.pasture = [this](float x, float z) {
                // (the streamed world has no tropics map: its chickens range the open floor -- not the beach, user
                //  2026-10-31: "im seeing horses on the beaches. just have the crabs on the beaches")
                if (!world_.terrain.hasTropicsMap()) return bool(world_.terrain.groundTopVox) && !lifeSand(x, z);
                return world_.terrain.tropicsAt(x, z) && world_.terrain.tropicsPasture(x, z);
            };
        if (!bunnies_.building)   // (user 2026-11-18: "I saw a deer go right through a house" -- Bunnies::blocked)
            bunnies_.building = [this](float x, float z) { return houseBlocksAt(x, z, 1.2f); };
        if (!bunnies_.road)   // (user 2026-11-12: "make the life on the roads more rare" -- Bunnies::blocked)
            bunnies_.road = [this](float x, float z) {
                return clip_.ok && clip_.onRoad(double(x) + clip_.originX, double(z) + clip_.originZ, 1.5);
            };
        if (!bunnies_.waterTop)
            bunnies_.waterTop = [this](float x, float z) {
                const long long k = (long long)std::floor(x) * 1000003LL + (long long)std::floor(z);
                if (const auto it = waterTopCache_.find(k); it != waterTopCache_.end()) return it->second;
                TerrainMemo memo;
                int wl = 0;
                const int ci = int(std::floor(x / VOXEL_M)), cj = int(std::floor(z / VOXEL_M));
                const float top = world_.terrain.lakeColumn(ci, cj, memo, &wl) ? float(wl + 1) * VOXEL_M
                                                                              : lifeGroundM(x, z);
                waterTopCache_.emplace(k, top);
                return top;
            };
        bunnies_.update(dt, player_.pos,
                        // ...AND THE SAME FLOOR THE CRITTERS TAKE, for
                        // the same reason -- see the block over
                        // critters_.update. The note that used to stand
                        // here said "a rabbit does not care about a hole
                        // somebody dug", and a rabbit standing in the air
                        // over one is the same sight the ants were
                        // reported for. These are ground animals inside
                        // the reach anybody digs in.
                        [this](float x, float z) { return lifeGroundM(x, z); },   // see colcache.h
                        // IS THIS COLUMN UNDER WATER -- the same three calls
                        // WaterField::rebuild makes, which is this engine's
                        // one definition of wet. A bunny and a lily pad
                        // therefore agree about where the lake is.
                        [this](float x, float z) { return lifeWet(x, z); }, perches_,
                        // WHICH WOOD, for the species that belong to one.
                        // The generator's own band weight, not a threshold:
                        // the fill is the only caller and it makes its own
                        // decision about where the seam is.
                        [this](float x, float z) { return lifeWood(x, z); },
                        // ...AND NOT ON THE BEACH -- see Bunnies::blocked.
                        [this](float x, float z) { return lifeSand(x, z); });
        // ...AND AN ORPHANED CUB'S TEARS, the ducklings' droplet -- see Bunnies::cubCryTick
        for (const Vec3 &t : bunnies_.cubTearsThisTick()) particles_.tear(t, simMs_);
        {   // V2_LIFE_CENSUS=1: the head count every 15 s -- Bunnies::printCensus
            static const bool kCensus = std::getenv("V2_LIFE_CENSUS") != nullptr;
            static double nextCensusMs = 15000.0;
            if (kCensus && simMs_ >= nextCensusMs) {
                nextCensusMs = simMs_ + 15000.0;
                bunnies_.printCensus(player_.pos.x, player_.pos.z, float(simMs_ * 0.001));
            }
        }
        // ...AND A HEN'S EGG, set down where she laid it (user 2026-10-17) -- see tickEggs
        for (const Vec3 &e : bunnies_.laidEggs()) layEgg(e);
        // ...AND A COUPLE'S HEART over a buck and his doe (user 2026-10-17) -- see tickHearts
        for (const Vec3 &h : bunnies_.coupleHearts()) addHeart(h);
        // ...AND WHATEVER GAS THE SKUNKS LET GO -- see render/gas.h
        // ...AND A SILVERBACK'S CHEST BEAT, from him -- see LifeVoices::display
        // ...AND A HUNTING PACK'S HOWL before it comes (user 2026-10-28) -- see kWolfHowlSec
        // (NONE IN THE ASSET EDITOR -- user 2026-11-20: "I heard a wolf sound when on snakes": the census was already quiet
        //  there, but a pack's howl and a silverback's beat came this way; the shown animal speaks alone)
        for (const Bunnies::DisplayEvent &dv : bunnies_.displayEvents())
            if (deckCow()) continue;
            else if (dv.kind == kMarchWolf) lifeVoices_.howl(dv.at, length(dv.at - player_.pos));
            else lifeVoices_.display(dv.at, length(dv.at - player_.pos));
        for (const Bunnies::GasEvent &g : bunnies_.gasEvents()) {
            gas_.emit(g.at, g.bx, g.bz, g.n, g.power, simMs_);
            static const bool gasLog = std::getenv("V2_GAS_LOG") != nullptr;   // a TEST knob
            if (gasLog) {
                const float dx = g.at.x - player_.pos.x, dz = g.at.z - player_.pos.z;
                std::printf("v2: skunk %s, %d puffs, %.1f m from you (%d live)\n", g.power > 0.5f ? "SPRAY" : "puff",
                            g.n, double(std::sqrt(dx * dx + dz * dz)), gas_.live());
            }
        }
        // -- AND IF ONE OF THEM REACHED YOU ---------------------------
        //
        // (user 2026-09-19: "have the cobra attack the player instead of
        //  running away from the player. same thing for the scorpion
        //  too.")
        //
        // The marchers report and the app spends -- see
        // Bunnies::biteDamage. On the 20-point scale, which Vitals::hurt
        // converts at its own door, so the cobra's 5 is two points of a
        // five-point bar and the scorpion's 3 is one. v1's numbers.
        // NAMED BY WHAT BIT -- it said "a cobra" for the alligator and would
        // have for the bear.
        if (const int bit = bunnies_.biteDamage(); bit > 0) {
            // KEPT FOR THE LIFE OF THE PROGRAM: Vitals holds the pointer as
            // the death screen's cause, so a temporary string here left the
            // screen reading "you died -- " and nothing after it. One
            // message per species, built once, never moved (map nodes are
            // stable).
            static std::unordered_map<std::string, std::string> kBiteMsg;
            const std::string by = bunnies_.biteBy();
            auto it = kBiteMsg.find(by);
            if (it == kBiteMsg.end())
                it = kBiteMsg.emplace(by, by == "cobra"      ? std::string("a cobra struck you")
                                          : by == "scorpion" ? std::string("a scorpion stung you")
                                          : by == "bear"     ? std::string("a bear mauled you")
                                                             : "a " + by + " bit you").first;
            // V2_NO_BITE: a TEST knob -- bites are logged, not taken, so a
            // headless run can watch a chase at contact for longer than
            // two bites (see V2_PROVOKE_KIND)
            static const bool kNoBite = std::getenv("V2_NO_BITE") != nullptr;
            if (kNoBite) std::printf("[bite] %s for %d (V2_NO_BITE: not taken)\n", by.c_str(), bit);
            else vitals_.hurt(bit, it->second.c_str());
            std::printf("v2: %s (-%d of 20)\n", it->second.c_str(), bit);
        }
        bunnies_.publish(world_, kBunnySlot0); gLifeProf.mark("bunnies");
        lap(kLapMammals);
        // ...AND THE MARCHERS, WHICH HAVE THEIR OWN RUN OF THE BAND. The
        // editor branch above deliberately does not publish them: the deck
        // is not the wood, and despawnAll() has already given every slot up.
        bunnies_.publishSkunks(world_, kMarchSlot0); gLifeProf.mark("skunkpub");
        // -- AND THE BEES, WHICH FOLLOW THE HIVES ----------------------
        //
        // The two lists are gathered on the birds' own half-second clock:
        // a hive is a placement in a crown and a flower is a placement on
        // the ground, and neither moves. kBeeHiveM decides how far a hive
        // may be and still have a swarm; the blooms are gathered a little
        // wider than a bee will fly, so a bee at the edge of its range
        // still has flowers to choose between.
        // -- ON THE SAME CLOCK, BUT NOT ON THE SAME FRAME ------------
        //
        // (user 2026-09-15: "just as im walking around the environment its
        // hitching".)
        //
        // ALL THREE OF THESE USED TO LAND TOGETHER. Each is a wide query --
        // decorNear walks every decor item of every chunk in a square, and
        // bankSpots re-derives a shoreline -- and putting them on one frame
        // adds their costs where it hurts most: twice a second, the frame
        // that runs them does three wide scans and the twenty-nine either
        // side do none. Measured over a walk, that frame ran 7 to 13 ms of
        // population work against a 4 ms median.
        //
        // THE PERIOD IS UNCHANGED AND SO IS EVERY ANSWER. A hive is a
        // placement in a crown and a shoreline does not move; all that
        // differs is WHICH frame of the thirty re-reads each one, so the
        // lists are still refreshed twice a second and the peak is a third
        // of what it was. The offsets are spread across the period rather
        // than merely made distinct -- 0, 10, 20 -- so no two can drift
        // back together.
        // TICK 0 IS ALREADY TAKEN, and by the biggest of them: the
        // perch gather a few hundred lines up runs collidersNear at 115 m
        // on exactly that frame. The first cut of this stagger moved the
        // blooms and the bank off each other and left the hives sitting on
        // top of it, which is why the population spike survived being
        // spread -- measured at 7 to 9 ms against a 4 ms median, on one
        // frame in thirty, twice a second, for ever.
        //
        // So all four are spread over the period: perches 0, hives 8,
        // blooms 16, bank 24.
        if (!streamLife) {   // (not on the streamed ground: see streamLife)
        const int tick30 = frameTick_ % 30;
        if (tick30 == 8) world_.decorNear(5, player_.pos, kBeeHiveM, &hivesNear_);
        if (tick30 == 16)
            world_.decorNear(2, player_.pos, kBeeHiveM + kBeeFlowerM, &bloomsNear_);
        // ...AND THE BANK, for the frog. Same argument: a shoreline does
        // not move, and re-deriving it per frog per frame is the wide query
        // this engine pays once.
        if (tick30 == 24) lake_.bankSpots(uint32_t(frameTick_), 8, &banksNear_);
        lap(kLapDecorGather);
        bees_.update(dt, beeTarget(), hivesNear_, bloomsNear_, &perches_);
        beeStings();
        bees_.publish(world_, kBeeSlot0);
        lap(kLapBees);
        // -- AND THE FOUR SMALL ONES -----------------------------------
        //
        // The same three predicates the marchers take, because they are
        // asking the same three questions: how high is the ground, is it
        // under water, and which wood is this. The LOOK is handed in as
        // well so a critter is not born in the middle of your view -- see
        // BirthGate::mayAt.
        // -- ON THE FLOOR THE PLAYER WALKS ON, NOT THE GENERATOR'S ----
        //
        // (user 2026-09-20: "I saw ants walking well above the ground.")
        //
        // heightVox IS THE GENERATOR'S TOP AND CANNOT SEE AN EDIT. That
        // is the identical bug the player's own walk had -- "I created a
        // hole, then when I try to go inside the hole the player still
        // floats above it" -- and the identical fix: walkGroundM routes
        // through TerrainProbe, which is this engine's one implementation
        // of "generated, then edited". Dig a pit and an ant strolled
        // across it at the height the ground used to be.
        //
        // WHY THE CRITTERS AND NOT THE BIRDS. The cost argument the flock
        // and the rabbits carry is real but it is about SAMPLE COUNT: a
        // bird probes its lookahead every frame and is thirty metres up,
        // where a hole is invisible. An ant is two centimetres tall,
        // stands on the ground the player is looking at, and there are
        // six of them. And the probe is not a scan -- topVox returns
        // heightVox the moment EditStore::get comes back empty, which is
        // every column bar the handful anyone has hit.
        //
        // THE CLIP TEST COULD NOT HAVE CAUGHT THIS. Its agl column asks
        // the same heightVox the animal was positioned with, so it
        // reported 0.05 m for the ant while the ant hung in the air: a
        // measurement taken with the instrument under test.
        // HOISTED, and it has to be: see groundWorld. Two pointers, no
        // query, shared by every probe this tick.
        critters_.update(dt, player_.pos,
                         [this](float x, float z) { return lifeGroundM(x, z); },   // see colcache.h
                         [this](float x, float z) { return lifeWet(x, z); },
                         [this](float x, float z) { return lifeWood(x, z); }, banksNear_,
                         perches_,
                         // AFTER DARK. v1 swaps its flyer band on the sun's
                         // own sign; this is the same test in degrees, a
                         // shade below the horizon so the fireflies come up
                         // as the light goes rather than the instant it
                         // crosses zero.
                         isNight(), forward(),
                         // ...AND THE LAKE'S OWN TOP, which the ground
                         // query cannot give -- see waterTopAt.
                         [this](float x, float z) { return waterTopAt(x, z); },
                         [this](float x, float z) { return lifeSand(x, z); });
        critters_.publish(world_, kCritterSlot0); gLifeProf.mark("critters");
        }
        // THE FROGS ON THE STREAMED MAP (user 2026-10-11: "import the frogs from v1.6 to the pine
        // forest around areas of water"): the critters, frogs alone, on the lake's banks -- which
        // exist while the lake does (lakeLive: [L]'s LIFE and water); gone the frame it goes.
        // ...AND THE ANTS on the floor, and v1.6's BEES (user 2026-10-12: "import the ... bees, ants"):
        // the bees from the hives hung on the lidar trees, out to the flowers -- TreeStream::hivesNear /
        // bloomsNear, the 30-frame gathers v1.6 spread the same way (hives 8, blooms 16, banks 24)
        else {
            const int tick30 = frameTick_ % 30;
            const double ewx = clip_.originX + double(player_.pos.x), ewz = clip_.originZ + double(player_.pos.z);
            if (tick30 == 8) trees_.hivesNear(ewx, ewz, kBeeHiveM, clip_.originX, clip_.originZ, &hivesNear_);
            if (tick30 == 16) trees_.bloomsNear(ewx, ewz, kBeeHiveM + kBeeFlowerM, clip_.originX, clip_.originZ, &bloomsNear_);
            // A HIVE CAME DOWN WITH ITS TREE (user 2026-10-19: "have the bees become hostile and start attacking the
            // player as a swarm"): the bees round it turn on you, and every free bee of the band pours out of it, angry
            for (const Vec3 &h : trees_.takeHivesDown()) {
                if (songOnly) continue;   // (no bees in a songbirds' place -- see songOnly)
                const int woke = bees_.anger(h, kBeeAngerM);
                const int out = bees_.swarm(h);
                std::printf("v2: a hive came down -- the swarm is up: %d angered, %d out of the hive\n", woke, out);
                std::fflush(stdout);
            }
            if (!songOnly) {
                bees_.update(dt, beeTarget(), hivesNear_, bloomsNear_, &perches_);
                beeStings();
                bees_.publish(world_, kBeeSlot0);
            }
            const bool frogsLive = lakeLive;
            if (!frogsLive && frogsShown_) critters_.dropFrogs();
            frogsShown_ = frogsLive;
            if (!frogsLive) banksNear_.clear();
            {
                if (frogsLive && tick30 == 24) lake_.bankSpots(uint32_t(frameTick_), 8, &banksNear_);
                critters_.frogsOnly = true;
                critters_.update(dt, player_.pos, [this](float x, float z) { return lifeGroundM(x, z); },
                                 [this](float x, float z) { return lifeWet(x, z); },
                                 [this](float x, float z) { return lifeWood(x, z); }, banksNear_, perches_,
                                 isNight(), forward(), [this](float x, float z) { return waterTopAt(x, z); },
                                 [this](float x, float z) { return lifeSand(x, z); });
                critters_.publish(world_, kCritterSlot0); gLifeProf.mark("critters");
                // V2_FROG_LOG=1: a TEST knob -- the banks found and the nearest frog, every ~4 s
                static const bool kFrogLog = std::getenv("V2_FROG_LOG") != nullptr;
                if (kFrogLog && frameTick_ % 240 == 0) {
                    Vec3 fa;
                    float fd = -1.0f;
                    const bool any = critters_.nearestFrog(player_.pos, &fa, &fd);
                    std::printf("[frogs] banks %zu  nearest frog %s %.0f m\n", banksNear_.size(), any ? "at" : "none", double(fd));
                    std::fflush(stdout);
                }
            }
        }
      }   // !arcadeLife
        lap(kLapCritters);
        // The sparks are on the same clock as everything else in the band.
        // update() only retires what has run out -- a particle's position
        // is a closed form off its birth, so nothing here integrates.
        particles_.update(simMs_);
        particles_.publish(world_, simMs_);
        gas_.update(simMs_);
        gas_.publish(world_, simMs_); gLifeProf.mark("particles");
        // WALKED INTO IT: the notice, once a spell -- see drawNoticeGui
        if (gas_.live() > 0) {
            // ...AND IT HURTS (user 2026-09-29: "make the skunk gas bubbles
            // damage the player"): one heart on the way in, then one every
            // two seconds while any bubble holds the eye or the chest, so a
            // crouch under a cloud is no shelter. A heart is the least
            // Vitals::hurt takes, and at one a second the five went in five
            // seconds -- a skunk would be deadlier than the bear. Flight is
            // spared by Vitals::hurt, as for all damage.
            // ...NOW ON FIRST CONTACT, ANYWHERE, AND EVERY SECOND AFTER, AS DROWNING (user 2026-10-19: "when the player
            // gets skunked make the player take damage on first contact with the skunk bubbles. if the player stays in
            // the skunk gas, they will continue to take damage, similar to that of drowning"): any bubble touching the
            // body's box (it was the eye and the chest only -- a cloud round the legs never counted), one heart at once,
            // then one every kDrownEverySec while any still touches
            const float hw = player_.halfWidth;
            const Vec3 bodyLo(player_.pos.x - hw, player_.pos.y, player_.pos.z - hw);
            const Vec3 bodyHi(player_.pos.x + hw, player_.pos.y + player_.eyeHeight() + 0.1f, player_.pos.z + hw);
            const bool inGas = gas_.touchesBox(bodyLo, bodyHi, simMs_);
            // ONCE A GAME (user 2026-09-30: "only have the 'you got
            // skunked' text only happen once per game") -- it was once
            // every 6 s spell; the gas still hurts every time
            if (inGas && !skunkedShown_) {
                skunkedShown_ = true;
                skunkedAtMs_ = simMs_;
                std::printf("v2: skunked\n");
                std::fflush(stdout);
            }
            if (inGas && simMs_ - gasHurtAtMs_ >= double(kDrownEverySec) * 1000.0) {
                gasHurtAtMs_ = simMs_;
                vitals_.hurt(1, "the skunk's gas got you");
                std::printf("v2: the skunk's gas got you (-1 heart)\n");
                std::fflush(stdout);
            }
        }
        lap(kLapParticles);
        hLife_ += hStop();
        // ...AND THE RED, AFTER EVERY POPULATION HAS PUBLISHED. It is
        // written onto instances the populations have just re-placed, and a
        // slot that stopped being drawn keeps what it last held -- see
        // World::setFlyerHurt.
        lifeHits_.publish(world_, simMs_); gLifeProf.mark("hits");
        bloodTrail(lifeHits_, world_, particles_, this, &ForestApp::lifeGroundM, simMs_);   // (a wounded one bleeds as it runs)
        bunnyBleedOutTick();   // (...and a bunny's arrow takes it a few seconds on -- player/app_actions.cpp)
        // ...AND THE ONE MATERIAL IN THE WORLD THAT EMITS. Set every frame
        // rather than once, because it costs one compare and because a
        // firefly that failed to load must not leave a live material id
        // pointing at whatever took its palette entry instead.
        // -- ...AND IT IS OFF WHEN THE FIREFLY IS AN EMBER ------------
        //
        // Two mechanisms must not claim one material. If the firefly wears
        // the SPARK's voxel then V6Params::emitters already lights it, and
        // leaving glowMtl pointing at the same id would mean whichever the
        // shader tests first decides how bright every ember in the world is
        // -- the glow branch runs before the emitter loop, so a firefly's
        // 26 nits would be handed to every spark a blow throws.
        // ...OR WHEN A FULL PALETTE PUT BOTH ON ONE ID (user 2026-10-04: "the
        // spark voxel still isnt correct" -- the reservation fell back to the
        // nearest entry and printed "spark 147 ... glow 147"): the same rule,
        // the spark's emitter wins, the fireflies go unlit until a launch
        // that can mint them apart (World::loadStructures now leaves room).
        const bool fireflyIsEmber = critters_.sharesSpark() ||
                                    (particles_.ready() && critters_.glowMtl() == particles_.sparkMtl());
        tracer_.glowMtl = (!fireflyIsEmber && critters_.glowMtl())
                              ? uint32_t(critters_.glowMtl())
                              : 0xFFFFFFFFu;
        tracer_.glowRadiance = Vec3(kGlowNits, kGlowNits * 0.85f, kGlowNits * 0.18f);
    }
    gLifeProf.done();   // (V2_LIFE_PROF)
    segEnd(kSegLife);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:ambience");   // (the frame's middle by its parts)
    const auto amb0 = std::chrono::steady_clock::now();   // (the ambience stage by its parts -- V2_HITCH_LIVE, below)

    // -- THE PENDANTS IN NUKETOWN'S ROOMS -------------------------------
    //
    // (user 2026-09-17: "put a lightbulb in the dark rooms".)
    //
    // EVERY FRAME, FOR THE FIREFLY'S REASON one line up, and for a second
    // one: the shader has a single point light, so which of the map's bulbs
    // is lighting the room is a function of where the eye is -- see
    // World::nearestBulb, which carries that argument.
    //
    // OFF EVERYWHERE BUT THE LEVEL. bulbMtl doubles as the on switch, so
    // clearing it here is what keeps the wood paying one compare -- and
    // what stops a material id from the level lighting up a pine.
    //
    // THE NUMBERS ARE THE PAUSE ROOM'S, unchanged: 15 cm of glass and a
    // warm 3000 K, because every other light in this engine is daylight and
    // a room lit by the same white as the sky reads as a void with walls.
    //
    // ALL OF THEM, EVERY FRAME, AND THE SHADER PICKS PER SHADING POINT.
    //
    // The first cut handed over the one bulb nearest the CAMERA, which is
    // a light that walks around with you: step out of a room and the room
    // goes dark behind you ("the lightbulb seems to turn off when the
    // player is away", user 2026-09-17). Publishing the whole set and
    // choosing per shaded vertex leaves every room lit by its own lamp for
    // as long as the level is open, and still costs one shadow ray -- see
    // kBulbSlots in Shared.slang.
    {
        if (world_.levelOn() && world_.levelBulbMtl() != mat::AIR &&
            !world_.levelBulbs().empty()) {
            tracer_.bulbs = world_.levelBulbs();
            if (tracer_.bulbs.size() > size_t(kBulbSlots))
                tracer_.bulbs.resize(size_t(kBulbSlots));
            // The fallback the shader uses if the array is ever empty, and
            // what a one-lamp caller would set on its own.
            tracer_.bulbPos = tracer_.bulbs.front();
            tracer_.bulbRadius = 0.15f;
            tracer_.bulbRadiance = Vec3(1.00f, 0.86f, 0.66f) * 12.0f;
            tracer_.bulbMtl = uint32_t(world_.levelBulbMtl());
        } else if (gHomeRoom && world_.staged()) {
            // THE PLAYER'S ROOM'S ONE LAMP (setHomeRoom): a soft white light just under the ceiling's panel, the panel
            // its glass (V2_HOME_LAMP=<gain> tunes it; V2_HOME_LAMP_R=<m> its softness)
            static const float kLamp = [] { const char *e = std::getenv("V2_HOME_LAMP"); return e && *e ? float(std::atof(e)) : 16.0f; }();
            static const float kLampR = [] { const char *e = std::getenv("V2_HOME_LAMP_R"); return e && *e ? float(std::atof(e)) : 0.5f; }();
            const Vec3 c = World::stageCentre();
            tracer_.bulbs.assign(1, Vec3(c.x, World::homeCeilingY() - 0.3f, c.z));
            tracer_.bulbPos = tracer_.bulbs.front();
            tracer_.bulbRadius = kLampR;
            tracer_.bulbRadiance = Vec3(1.0f, 0.98f, 0.95f) * kLamp;
            tracer_.bulbMtl = gHomeLampMtl != mat::AIR ? uint32_t(gHomeLampMtl) : 0xFFFFFFFFu;   // (no glass of its own: kNoBulb, the list still lights)
        } else {
            // (redstone.bat's deck: its lit bulb's lamp, set by publishRedstone, is left as it is -- written with ?: and
            //  no new block, which would rename frameBody's local structs below and blink would refuse the reload)
            const bool rsDeck = redstoneOn() && world_.staged();
            tracer_.bulbMtl = rsDeck ? tracer_.bulbMtl : 0xFFFFFFFFu;   // kNoBulb
            tracer_.bulbs.resize(rsDeck ? tracer_.bulbs.size() : size_t(0));
        }
        // ...AND THE EMBERS JOIN THEM. See publishSparkLights.
        publishSparkLights();
        publishCampfireLights();   // ...and the placed campfires (ui/app_room.cpp)
        publishPlacedTorchLights();   // ...and the placed torches (ui/app_room.cpp)
        publishCarLights();           // ...and your car's headlights (player/app_car.cpp)
        publishFireLights();          // ...and the explosions' fire (player/app_car.cpp, 2026-11-20)
        gAmbT[0] = std::chrono::steady_clock::now();
        tickSkidMarks();              // ...and the drift marks it leaves (player/app_car.cpp)
        gAmbT[1] = std::chrono::steady_clock::now();
        publishCaveLights();       // ...and the caves' glow mushrooms (world/app_cave.cpp)
        gAmbT[2] = std::chrono::steady_clock::now();
        tickCliffVines();          // the cliffs' swaying vines (world/app_cave.cpp) -- their berries' lights next
        gAmbT[3] = std::chrono::steady_clock::now();
        tickBridges();             // the map's bridges (world/app_bridge.cpp): their tiles, every frame
        gAmbT[4] = std::chrono::steady_clock::now();
        publishCliffMossLights();  // ...and those berries' golden lights (world/app_cave.cpp)
        gAmbT[5] = std::chrono::steady_clock::now();
        // ...AND A LEVEL'S SCREENS, animated (earth.bat's Times Square, 2026-11-10: "can you animate the bill boards") --
        // World::levelScreenMtl, the marker colour's own material; out of the table when no level is open
        {
            static uint8_t screenWas = mat::AIR;
            const uint8_t sm = world_.levelOn() ? world_.levelScreenMtl() : uint8_t(mat::AIR);
            if (screenWas != mat::AIR && screenWas != sm) tracer_.removeEmitter(screenWas);
            if (sm != mat::AIR) tracer_.addEmitter(sm, Vec3(2.4f, 2.4f, 2.4f), false, /*screen=*/true);
            screenWas = sm;
        }
        publishVrSpot();           // ...and the vr showcase's spotlight (ui/app_room.cpp)
        // (THE MENU LAMP -- a headlamp, then a torch's flame -- is gone: user 2026-10-12, "remove the torch")
    }

    // The bed follows the canopy. Fed the same dt as the walk and the day
    // cycle -- the shot clock when one is running -- so a scripted move
    // and a live one fade identically.
    // THE DAWN CHORUS (user 2026-09-30, point 3): the bird bed swells at
    // dawn, holds through the day and thins out at night -- ai/lifeclock.h.
    // ...and a snowy wood takes the birds over with its own (soundscape.h).
    // ...AND NOT IN THE TROPICS (user 2026-10-02: "get rid of the songbirds from
    // the tropics"): the bed is a temperate wood's songbirds; the tropics' birds
    // are its toucans and parrots, heard from where they sit (LifeVoices)
    // ...AND NOT IN THE GRAND CANYON (a 'life songbirds' place, user 2026-10-30: "replace the ambient sound files in the
    // grand canyon"): its own beds and ravens instead (Soundscape::enableCanyon) -- the wood's birds, its woods calls and
    // the desert's wind all go
    if (place().songbirdsOnly) scape_.enableCanyon();
    // ...a map with the canyon inside: its beds opened too, heard only in its square (setCanyonHere, above)
    else if (place().canyon && !scape_.canyon()) {
        scape_.enableCanyon();
        scape_.setCanyonHere(canyonHere_, true);
    }
    // (a merged canyon: only in its square, eased; Antarctica: no wood's birds at all)
    // (...nor the Superstitions: no birds live there, so none are heard -- 2026-11-23, sonoranLife)
    const float notCanyon = (1.0f - scape_.canyonMix()) * ((arcticHere_ || place().sonoranLife) ? 0.0f : 1.0f);
    // A LEVEL HEARD AS THE WOOD (--forest-sound, fps.bat 2026-11-09: "give me the ambient sounds of the run.bat forest. on
    // fps.bat"): there are no trees round it to measure, so it is stood in the wood outright -- the birds' bed at the
    // hour's chorus, the wind in the trees, the woods' calls; nothing else of the place (no water, desert, snow)
    const bool levelWood = world_.levelOn() && opt_.levelForestSound;
    gAmbT[6] = std::chrono::steady_clock::now();
    ambience_.update(dt, notCanyon * (levelWood ? 1.0f : forestGain()) * (0.25f + 0.75f * lifeclock::chorus(gDayHour)) *
                             (1.0f - 0.8f * scape_.winter()) *
                             (1.0f - clampf(world_.terrain.tropicsMapAt(pos_.x, pos_.z), 0.0f, 1.0f)) *
                             (1.0f - scape_.cave()));   // (none in a cave -- user 2026-10-26: "take the nature sounds out of the caves")
    // -- THE PLACE, MEASURED FOR THE SOUNDSCAPE ----------------------------
    //
    // Four times a second, and the beds ease between readings (each is a
    // two-second fade), so a coarse probe is all this needs. WATER is a
    // ring search: 8 bearings at 3, 9, 18 and 32 m, asking waterTopAt --
    // the same wet test the birds and the walk use -- and the nearest hit
    // sets how near the water is. WHETHER IT RUNS is the spread of the
    // surfaces it found: a lake is one level, a stream falls. 33 column
    // queries a quarter second is nothing next to a frame.
    const auto amb1 = std::chrono::steady_clock::now();
    static const bool scapeWhy = std::getenv("V2_SCAPE_WHY") != nullptr;   // a TEST knob: print the place
    scapeProbeAt_ += dt;
    if (scapeProbeAt_ >= 0.25f && (scape_.any() || scapeWhy)) {
        scapeProbeAt_ = 0.0f;
        const VoxelTerrain &tt = world_.terrain;
        Soundscape::Place pl;
        // THE BIRD BED'S OWN MEASURE, NOT THE RAW STAND FIELD: that is noise
        // over the whole world and reads 1.00 out in Lake Tahoe (measured,
        // V2_SCAPE_WHY). forestGain knows water, desert and ice have no trees.
        pl.woods = forestGain();
        pl.swamp = clampf(tt.swampMix(pos_.x, pos_.z), 0.0f, 1.0f);
        pl.desert = clampf(tt.desertMix(pos_.x, pos_.z), 0.0f, 1.0f);
        pl.snow = clampf(tt.snowDepthM(pos_.x, pos_.z) / 0.25f, 0.0f, 1.0f);
        const float ground = tt.heightM(pos_.x, pos_.z);
        pl.high = clampf((pos_.y - ground - 14.0f) / 50.0f, 0.0f, 1.0f);
        // WHETHER IT RUNS is the water's SLOPE between the wet samples:
        // the rise between two of them, less one voxel (the surface is
        // quantised to 0.1 m), over the distance between them. A lake is
        // level (Tahoe measures 0); the Smokies creek at 811 -633 falls a
        // few percent, which a raw hi-lo spread over the ring missed.
        struct WetAt { float x, z, y; } wetAt[33];
        int wet = 0, rings = 0;
        const float here = waterTopAt(pos_.x, pos_.z);
        if (here > -1.0e29f) pl.water = 1.0f, wetAt[wet++] = {pos_.x, pos_.z, here};
        static const float kRingM[4] = {3.0f, 9.0f, 18.0f, 32.0f};
        for (float r : kRingM)
            for (int k = 0; k < 8; ++k, ++rings) {
                const float a = float(k) * 0.785398f + r * 0.1f;   // a twist per ring
                const float sx = pos_.x + r * std::cos(a), sz = pos_.z + r * std::sin(a);
                const float y = waterTopAt(sx, sz);
                if (y < -1.0e29f) continue;
                wetAt[wet++] = {sx, sz, y};
                pl.water = maxf(pl.water, 1.0f - r / 40.0f);
            }
        float slope = 0.0f;
        for (int i = 0; i < wet; ++i)
            for (int j = i + 1; j < wet; ++j) {
                const float d = std::sqrt((wetAt[i].x - wetAt[j].x) * (wetAt[i].x - wetAt[j].x) +
                                          (wetAt[i].z - wetAt[j].z) * (wetAt[i].z - wetAt[j].z));
                if (d < 4.0f) continue;
                slope = maxf(slope, maxf(0.0f, std::fabs(wetAt[i].y - wetAt[j].y) - VOXEL_M) / d);
            }
        pl.wide = float(wet) / float(rings + 1);
        pl.flow = clampf((slope - 0.003f) / 0.009f, 0.0f, 1.0f);   // 0.3 % still .. 1.2 % running
        // ...AND HOW MUCH OF IT THERE IS (user 2026-10-18: "ocean/wave noises play on small puddles"): any one wet sample
        // made `water` near 1 -- a puddle 3 m off read 0.93 and the lake's lapping played at full. The lapping wants
        // water on several of the 33 samples (a lake's shore wets half of them), none to two is a puddle: silent at 1,
        // full from 8
        pl.lakeSize = clampf(float(wet - 1) / 7.0f, 0.0f, 1.0f);
        // ...AND OUT ON THE WATER THERE ARE NO TREES. forestGain asks the
        // band's line, which the mapped lake is not -- it read 1.00 standing
        // in Lake Tahoe -- so the ring's own answer takes the woods away:
        // gone in the water, half at 9 m out, all back by 18 m.
        pl.woods *= 1.0f - clampf((pl.water - 0.6f) / 0.4f, 0.0f, 1.0f);
        // (the needles or the leaves: how much of the wood within 40 m is aspen -- the last answer kept where no tree stands)
        if (clip_.ok && trees_.ok) {
            const float a = trees_.aspenShareNear(clip_.originX + double(pos_.x), clip_.originZ + double(pos_.z), 40.0f);
            pl.broad = a >= 0.0f ? a : scapeAt_.broad;
        }
        if (levelWood) pl = Soundscape::Place{}, pl.woods = 1.0f;   // (the level: the wood and nothing else -- see levelWood)
        scapeAt_ = pl;
        if (scapeWhy) {
            static int once = 0;
            if ((once++ & 3) == 0)
                std::printf("v2: scape at %.0f %.0f %.0f  woods %.2f water %.2f flow %.2f (slope %.4f) wide %.2f swamp %.2f "
                            "desert %.2f snow %.2f high %.2f  hour %.1f  crowns %d\n",
                            pos_.x, pos_.y, pos_.z, pl.woods, pl.water, pl.flow, slope, pl.wide, pl.swamp, pl.desert,
                            pl.snow, pl.high, gDayHour, streamCrowns_);
        }
    }
    const auto amb2 = std::chrono::steady_clock::now();
    scapeAt_.cave = caveInside_ ? 1.0f : 0.0f;   // (every frame: the probe's four a second would lag the doorway)
    // (the gust at the eye, for the leaves' rattle -- the crowns' own field)
    scapeAt_.gust = (clip_.ok && trees_.ok) ? trees_.gustAt(clip_.originX + double(pos_.x), clip_.originZ + double(pos_.z)) : 0.45f;
    // (the beds' dip for a loud moment eases back -- vb::duckAmbience)
    {
        static const bool kNoDuck = std::getenv("V2_NO_DUCK") != nullptr;
        vb::gAmbDuck = kNoDuck ? 0.0f : std::max(0.0f, vb::gAmbDuck - dt / 1.2f);
        const float f = 1.0f - 0.55f * vb::gAmbDuck;
        if (std::fabs(f - vb::gAmbDuckF) > 0.01f || (f == 1.0f && vb::gAmbDuckF != 1.0f)) {
            vb::gAmbDuckF = f;
            applyVolumes();
        }
    }
    // ...AND THE PLACE'S REVERB (sound design #1, 2026-11-24): its preset and how much goes in, by where you are --
    // a cave, indoors (gIndoorsAudio, the occluder's test), a canyon or among the high walls, a wood, the open
    if (audio_.ready()) {
        const bool canyonNow = scape_.canyonMix() > 0.5f;
        const int rp = scape_.cave() > 0.5f ? 3 : gIndoorsAudio ? 4 : (canyonNow || scapeAt_.high > 0.6f) ? 2
                     : scapeAt_.woods > 0.4f ? 1 : 0;
        static const float kSend[5] = {0.10f, 0.28f, 0.40f, 0.50f, 0.22f};
        audio_.setReverb(rp);
        audio_.setReverbSend(player_.submerged() ? 0.0f : kSend[rp]);
    }
    scape_.update(dt, scapeAt_, gDayHour, player_.submerged());
    // ...and under the surface the rest of the mix is heard through water
    {
        const float mh = scape_.muffleHz();
        ambience_.setMuffle(mh);
        desertBed_.setMuffle(mh);
        lifeVoices_.setMuffle(mh);
        toolSfx_.setMuffle(mh);
        feet_.setMuffle(mh);
    }
    const auto amb3 = std::chrono::steady_clock::now();
    // ...and every creature's own call, heard before it is seen -- platform/lifesound.h.
    {
        lifeHeardAt_ += dt;
        if (lifeHeardAt_ >= 0.25f) {
            lifeHeardAt_ = 0.0f;
            lifeHeard_.clear();
            critters_.livePoints(&lifeHeard_);
            bees_.livePoints(&lifeHeard_);
            flock_.livePoints(&lifeHeard_);
            bunnies_.livePoints(&lifeHeard_);
            flock2_.livePoints(&lifeHeard_);
            eagles_.livePoints(&lifeHeard_);
            if (place().songbirdsOnly || canyonHere_) {   // (heard only where they are shown)
                ravens_.livePoints(&lifeHeard_);
                flies_.livePoints(&lifeHeard_);
            }
            birds_.livePoints(&lifeHeard_);
            if (lakeShown_) lake_.livePoints(&lifeHeard_);   // (not while the lake life is hidden -- [L] water off: no quack from nowhere)
            caveLifePoints(&lifeHeard_);   // ...and the cave's frogs, deep in (world/app_cave.cpp)
            // (THE ASSET EDITOR SPEAKS FOR ITS ANIMAL ALONE -- user 2026-11-19, the turkey still gobbling on the next one's
            //  slot: the shown animal's call is publishDeckCow's; the census heard none of the deck's rows)
            if (deckCow()) lifeHeard_.clear();
        }
        const VoxelTerrain &tt = world_.terrain;
        // (the streamed ground has no stand field: the probe's woods, crowns faded by water)
        const float woods = levelWood ? 1.0f
                            : clip_.ok ? scapeAt_.woods
                                       : clampf((tt.standDensity(pos_.x, pos_.z) - 0.2f) / 0.4f, 0.0f, 1.0f);
        lifeVoices_.setListener(pos_, forward());   // every call placed against the eye -- see Sfx::playAt
        // ...AND WHAT IS IN THE WAY OF EACH (sound design #8, 2026-11-24): a RIDGE -- the ground standing a metre over the
        // line from the eye to the call anywhere along it -- or the CABIN'S WALLS round you (an interior solid you stand
        // in: every call outside is through them). V2_NO_OCCLUDE=1: none
        {
            static const bool kNoOcc = std::getenv("V2_NO_OCCLUDE") != nullptr;
            bool &indoors = gIndoorsAudio;
            if (frameTick_ % 15 == 0) {
                indoors = false;
                const WalkWorld ww = walkWorld();
                for (int i = 0; i < ww.solidCount && !indoors; ++i) {
                    const Solid &s = ww.solids[i];
                    if (!s.interior) continue;
                    indoors = std::fabs(player_.pos.x - s.cx) < s.hx && std::fabs(player_.pos.z - s.cz) < s.hz &&
                              player_.pos.y >= s.baseY - 0.2f && player_.pos.y < s.top;
                }
            }
            static bool occSet = false;   // (set once: the test reads `indoors` and the ground as they are)
            if (!kNoOcc && clip_.ok && !occSet && (occSet = true))
                lifeVoices_.setOccluder([this](const float *a, const float *b) {
                    float occ = gIndoorsAudio ? 0.75f : 0.0f;
                    const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
                    const float len = std::sqrt(dx * dx + dz * dz);
                    if (len < 6.0f) return occ;
                    // (only within kOccludeM: past it the line's far end is over ground that may not be loaded -- a 450 m
                    //  eagle call read tiles from disk on the frame; a call that far is faint, and dulled by the air anyway)
                    constexpr float kOccludeM = 120.0f;
                    if (len > kOccludeM) return occ;
                    const int n = std::clamp(int(len / 6.0f), 4, 24);
                    for (int k = 1; k < n; ++k) {
                        const float t = float(k) / float(n);
                        const float x = a[0] + dx * t, z = a[2] + dz * t, y = a[1] + dy * t;
                        if (lifeGroundM(x, z) > y + 1.0f) return 1.0f;
                    }
                    return occ;
                });
        }
        // (IN A CAVE THE OUTDOORS' CALLS ARE NOT HEARD -- the woods', the swamp's, the desert's, the water's birds all
        //  read nothing there; an animal in the cave with you is still heard)
        const float out = 1.0f - scape_.cave();
        const float place = levelWood ? 0.0f : 1.0f;   // (the level's wood: no swamp, desert or tropics under it)
        // (asset.bat: the shown animal alone -- the raven cawed over the cardinal)
        // ...AND EVERYWHERE NOW (user 2026-11-23: "can you remove that background bird ambience?" -> "just keep the 3 bird
        //  sounds that in the bird itself"): no call from nowhere -- the ambient raven, goshawk, owls, geese and the rest
        //  off, as the bird bed is (app_load); a bird you can see is heard with its own calls. V2_AMBIENT_CALLS=1: as before
        static const bool kAmbientCalls = std::getenv("V2_AMBIENT_CALLS") != nullptr;
        gLifeAmbientOff = deckCow() || !kAmbientCalls;
        gLifeCallAmb = clampf(opt_.ambience / defaults::kAmbience, 0.0f, 2.0f);   // (the birds on the ambience slider, x1 at its default -- lifesound.h)
        lifeVoices_.tick(dt, pos_, gDayHour, lifeHeard_, woods * out * notCanyon, clampf(tt.swampMix(pos_.x, pos_.z), 0.0f, 1.0f) * out * place,
                         clampf(tt.desertMix(pos_.x, pos_.z), 0.0f, 1.0f) * out * notCanyon * place, scapeAt_.water * out,
                         clampf(tt.tropicsMapAt(pos_.x, pos_.z), 0.0f, 1.0f) * out * place);
        hissWithTongues(lifeVoices_, bunnies_, pos_, deckCow());   // (a snake hisses as its tongue comes out)
        // ...AND THE LIFE MOVING (sound design #5, 2026-11-24): a flushed bird's wings, a big animal's bolt through the
        // brush (the deer, elk, moose, the horses, a boar or a bear -- not a rabbit's), a fish breaking the surface
        for (const Vec3 &f : birds_.takeFlushes()) lifeVoices_.wingsAt(f);
        for (const Bunnies::Bolt &b : bunnies_.takeBolts()) {
            const std::string nm = bunnies_.marchName(b.kind);
            const bool big = nm.find("deer") != std::string::npos || nm.find("doe") != std::string::npos ||
                             nm.find("buck") != std::string::npos || nm.find("elk") != std::string::npos ||
                             nm.find("moose") != std::string::npos || nm.find("horse") != std::string::npos ||
                             nm.find("boar") != std::string::npos || nm.find("bear") != std::string::npos ||
                             nm.find("caribou") != std::string::npos || nm.find("goat") != std::string::npos;
            if (big) lifeVoices_.boltAt(Vec3(b.x, b.y, b.z));
        }
    }
    const auto amb4 = std::chrono::steady_clock::now();
    desertBed_.update(dt, clampf(world_.terrain.desertMix(pos_.x, pos_.z), 0.0f, 1.0f) * (1.0f - scape_.cave()) * notCanyon *
                              (levelWood ? 0.0f : 1.0f));
    // A TREE COMING DOWN CRACKS, AND THUDS WHEN IT LANDS (user 2026-10-19) -- life on or off (World::takeFellSounds):
    // its crack from the cut, small trees their own; at the ground the crack stops and the thud plays where it lies
    {
        struct Cracking { double born; int slot; int voice; };
        static std::vector<FellSound> fells;
        static std::vector<Cracking> cracking;
        world_.thudWatchTick(dt);   // (the thuds: each tree's fall arrested -- see World::thudWatchTick)
        world_.takeFellSounds(&fells);
        if (!fells.empty()) lifeVoices_.setListener(pos_, forward());
        for (const FellSound &f : fells) {
            if (!f.landed) {
                // ...NOT A MUSHROOM'S (user 2026-10-20: "you applied the tilting tree sound to the mushrooms as well.
                // remove that sound from the mushrooms") -- a cut one goes over through the same fell, silently
                if (trees_.isMushroomKind(f.kind)) continue;
                const int v = lifeVoices_.treeFalls(f.at, f.heightM);
                vb::duckAmbience(0.6f * std::clamp(1.0f - length(f.at - pos_) / 80.0f, 0.0f, 1.0f));
                if (cracking.size() >= 32) cracking.erase(cracking.begin());
                cracking.push_back({f.born, f.slot, v});
                std::printf("v2: a %.0f m tree cracks as it goes\n", double(f.heightM));
            } else {
                int v = 0;
                bool matched = false;
                for (size_t i = 0; i < cracking.size(); ++i)
                    if (cracking[i].born == f.born && cracking[i].slot == f.slot) {
                        v = cracking[i].voice, matched = true;
                        cracking.erase(cracking.begin() + std::ptrdiff_t(i));
                        break;
                    }
                lifeVoices_.treeLands(f.at, f.heightM, v);
                vb::duckAmbience(std::clamp(1.0f - length(f.at - pos_) / 80.0f, 0.0f, 1.0f));
                std::printf("v2: a %.0f m tree hits the ground -- thud%s\n", double(f.heightM),
                            !matched ? " (no crack heard for it)" : v ? ", its crack stopped" : ", its crack (silent here) stopped");
            }
        }
        if (!fells.empty()) std::fflush(stdout);
    }

    // Simulation is over: the camera is where it is going to be and the ring
    // has streamed. Everything after this is the GPU's frame.
    //
    // ...AND THE BREADCRUMB IS DROPPED HERE FOR THAT REASON: this is the
    // last point in the frame at which the player is where the frame will
    // draw them. Four plain stores -- see platform/crashlog.h -- so that a
    // fault anywhere in the GPU half, including on a driver thread we do
    // not own, still knows which frame and which place it died in.
    v2::crumbFrame(long(frameTick_), player_.pos.x, player_.pos.y, player_.pos.z, simMs_);
    // -- THE AMBIENCE STAGE BY ITS PARTS (user 2026-11-24, live-watched: a 378 ms frame flying, 350 of it here): with
    //    V2_HITCH_LIVE on, a stage over 30 ms says which part -- the beds and their probe, the place's reverb and
    //    soundscape, the life's calls (their census, the occluder's ground samples), the rest
    if (static const bool kLive = std::getenv("V2_HITCH_LIVE") != nullptr; kLive) {
        const auto amb5 = std::chrono::steady_clock::now();
        auto ms = [](std::chrono::steady_clock::time_point a, std::chrono::steady_clock::time_point b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        if (ms(amb0, amb5) > 30.0)
            std::printf("hitch-ambience: %.1f ms -- lights %.1f skid %.1f cave lights %.1f cliff vines %.1f BRIDGES %.1f moss %.1f "
                        "vr+canyon %.1f bird bed %.1f | place probe %.1f | reverb + soundscape %.1f | life calls %.1f | desert bed, rest "
                        "%.1f%c",
                        ms(amb0, amb5), ms(amb0, gAmbT[0]), ms(gAmbT[0], gAmbT[1]), ms(gAmbT[1], gAmbT[2]), ms(gAmbT[2], gAmbT[3]),
                        ms(gAmbT[3], gAmbT[4]), ms(gAmbT[4], gAmbT[5]), ms(gAmbT[5], gAmbT[6]), ms(gAmbT[6], amb1), ms(amb1, amb2),
                        ms(amb2, amb3), ms(amb3, amb4), ms(amb4, amb5), 10);
    }
    segEnd(kSegAmbience);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:setup");   // (the frame's middle by its parts)
    sl_.markSimulationEnd();


    uint32_t fw = target->getWidth(), fh = target->getHeight();
    // A minimised window reports nothing to draw into, and idling on that
    // is right for a person's game -- but a background instance is
    // minimised ON PURPOSE and exists to be measured, so it keeps drawing
    // at the size it was asked for instead of collapsing to the floor.
    if (opt_.background && (fw == 0 || fh == 0)) {
        fw = uint32_t(maxi(16, opt_.r.width));
        fh = uint32_t(maxi(16, opt_.r.height));
    }
    if (fw == 0 || fh == 0) return;

    // -- three sizes, and only one of them is the window ------------------
    //
    // THE GAME'S RESOLUTION IS NOT THE WINDOW'S. --scale, and the Resolution
    // row in the menu, set how big a frame the renderer PRODUCES; the
    // swapchain blit then stretches that up to whatever the window happens
    // to be. Nothing here resizes a window, and nothing about the world or
    // the integrator changes with it -- it is the one frame-rate control
    // that costs only sharpness.
    //
    // WITH RECONSTRUCTION there is a third size underneath that one. DLSS
    // owns the relationship between what is traced and what comes out: the
    // quality mode picks the input for a given output, and it is asked
    // rather than assumed because the optimal ratio for a mode is the
    // model's business and has changed between versions. What it is asked
    // ABOUT is the produced size above, NOT the window -- which is what lets
    // the slider go on meaning what it says with the denoiser running,
    // instead of being a control the quality mode overrules.
    //
    // WITHOUT IT the traced size and the produced size are one number, and
    // --scale is the plain fraction it always was.
    bool useDlss = opt_.dlss && dlss_.available();
    // ...or AMD FSR in its place (render/fsr.h, app_load): the same render size from the same [Y] rung
    bool useFsr = !useDlss && useFsr_ && fsr_.available();
    const int ow = maxi(16, int(float(fw) * opt_.scale));
    const int oh = maxi(16, int(float(fh) * opt_.scale));
    int rw = ow, rh = oh;
    if (useFsr) {
        uint2 rs{0, 0};
        if (fsr_.optimalRenderSize(uint2(uint32_t(ow), uint32_t(oh)), opt_.dlssQuality, &rs) && rs.x && rs.y) {
            rw = int(rs.x);
            rh = int(rs.y);
        } else {
            useFsr = false;
        }
    }
    if (useDlss) {
        uint2 rs{0, 0};
        if (dlss_.optimalRenderSize(uint2(uint32_t(ow), uint32_t(oh)), opt_.dlssQuality, &rs) &&
            rs.x && rs.y) {
            rw = int(rs.x);
            rh = int(rs.y);
        } else {
            useDlss = false;
        }
    }
    // Before resize(), because the hint is read when the FEATURE is
    // created and a feature already built ignores it.
    dlss_.preset = opt_.rrPreset;
    tracer_.setDenoising(useDlss || useFsr);
    tracer_.resize(rw, rh, ow, oh);
    // -- DYNAMIC RESOLUTION (platform/dynres.h) -----------------------------
    //
    // A subrect of the film just sized, never a new size: Ray Reconstruction
    // and frame generation are told what was traced. The target is 90 SHOWN
    // with frame generation presenting 2 (92.5, a little under the frame, so
    // the band holds 90), and 62 real without it -- 90 real is not something
    // fewer pixels can reach at this size, and chasing it would sit at the floor.
    // Only on the plain route: ReSTIR, demodulation and NVIDIA's cache index
    // their own buffers by the full width.
    {
        const bool dynOk = opt_.dynRes && useDlss && !tracer_.demodulating() && !opt_.restir &&
                           !opt_.nrcSdk;
        const int presented = sl_.framesPresented();
        const float targetMs = presented >= 2 ? 1000.0f * float(presented) / 92.5f : 1000.0f / 62.0f;
        dynres_.update(dynOk, wallDt * 1000.0f, float(segFrame_[kSegPre]), targetMs);
        // V2_DYNRES_FIX=<scale>: a TEST knob -- pin the scale, so a still can show the subrect path
        static const float kFix = std::getenv("V2_DYNRES_FIX") ? float(std::atof(std::getenv("V2_DYNRES_FIX"))) : 0.0f;
        // THE FLOOR IS RAY RECONSTRUCTION'S, NOT OURS. NGX refuses a subrect
        // outside the mode's range (0xbad00005), and measured 2026-10-07 at
        // 3820x1990 out every mode's range starts at HALF the output: Performance
        // 1910x995 .. 3820x1990, Balanced and Quality the same range, Ultra
        // Performance fixed at 1273x663. So below Performance there is nowhere
        // to go; above it (Balanced, Quality) the frame may drop to 50% when heavy.
        const uint2 rmin = dlss_.rangeMin();   // of the optimalRenderSize call above -- the mode's
        const float floorS = (rmin.x && rmin.y) ? maxf(float(rmin.x) / float(rw), float(rmin.y) / float(rh)) : 1.0f;
        dynres_.setFloor(floorS);
        const float s = dynOk ? (kFix > 0.0f ? maxf(floorS, kFix) : dynres_.scale()) : 1.0f;
        tracer_.setActiveSize(int(float(rw) * s + 0.5f), int(float(rh) * s + 0.5f));
    }


    RenderSettings cfg = opt_.r;
    // THE PLAYER'S ROOM READS WHITE, NOT LIGHT GREY (setHomeRoom): the auto exposure aims its walls at mid grey (~175 of 255
    // measured), so in there the frame's own copy is lifted x2.8 (~215 of 255) -- the saved brightness is not touched (V2_HOME_EXPOSURE=<x>)
    if (gHomeRoom && world_.staged()) {
        static const float kHomeExposure = [] { const char *e = std::getenv("V2_HOME_EXPOSURE"); return e && *e ? float(std::atof(e)) : 2.8f; }();
        cfg.exposure *= kHomeExposure;
    }
    // Shorter paths while moving are a frame-rate trade, but they also
    // change the ESTIMATOR -- fewer bounces is a different amount of noise
    // and a different amount of light. With constant grain that would leave
    // a visible step between standing and walking even with the sample
    // counts matched, so the path length is pinned too. Bounces are nearly
    // free here, so this costs very little of what the trade was buying.
    if (moving_ && !opt_.constantGrain)
        cfg.maxDepth = mini(opt_.r.maxDepth, opt_.movingDepth);

    // HOW MUCH THE FILM REMEMBERS, which is the same thing as how much
    // grain it keeps: a rolling average of N samples never converges, so N
    // IS the noise floor.
    const float rate = fabsf(clock_.cycleSpeed);
    if (opt_.constantGrain) {
        // NO CAP, because a cap is the wrong tool and was subtly wrong.
        //
        // Capping the film at N samples does not give N samples: once full
        // it becomes an exponential moving average with weight N, and an
        // EMA's variance is sigma^2/(2N+1) rather than sigma^2/N. So a
        // standing camera came out about sqrt(2) QUIETER than a walking
        // one. The film is instead thrown away every displayed frame below,
        // so still and moving are both the mean of the same N fresh samples
        // and the noise is identical rather than merely close.
        cfg.maxAccum = 0u;
    } else if (clock_.paused || rate == 0.0f) {
        cfg.maxAccum = 0u;  // nothing moving: converge without limit
    } else {
        // Otherwise the window is sized in TIME rather than in samples, so
        // it does not change meaning with the frame rate. An N-sample
        // rolling mean lags by about N/2 frames, and the sun moves 0.15
        // deg/s of azimuth at cycleSpeed 1, so a couple of seconds is a
        // fraction of a degree and invisible on soft shadows.
        const float n = 2.0f * maxf(30.0f, fps_) * 1.2f / maxf(1.0f, rate);
        cfg.maxAccum = uint32_t(clampf(n, 32.0f, 8192.0f));
    }
    liveMaxAccum_ = cfg.maxAccum;
    liveDepth_ = cfg.maxDepth;

#if V2_HAS_NRCSDK
    // -- NVIDIA'S NEURAL CACHE: the frame opens here ---------------------
    //
    // Configure() first, and it costs nothing unless the frame size or the
    // SNAPPED scene box has actually moved -- see nrcsdk.h for why the box
    // is a kilometre wide and why it is snapped rather than centred.
    //
    // BeginFrame has to precede the path tracing passes: it is what clears
    // the record counters the tracer then appends to.
    if (nrcSdk_.available() && nrcSdk_.enabled) {
        // The same position the camera is built from, twenty lines below.
        const Vec3 cp = pos_;
        if (nrcSdk_.configure(uint32_t(tracer_.width()), uint32_t(tracer_.height()), cp,
                              uint32_t(maxi(2, opt_.r.maxDepth))))
            nrcSdk_.beginFrame(ctx, 1.0f);
    }
#endif

    // THE CINEMA RIG MAY HAVE THE CAMERA -- see ui/app_cinema.inl. After
    // life has published this frame's boxes, so it follows where the animal
    // IS; and into locals, so pos_ and the player's own look stay the
    // player's for everything else that reads them.
    Vec3 camPos = pos_, camDir = forward();
    tickCinema(dt, &camPos, &camDir);
    if (deckApple() && appleCamOn_ && cinema_) camPos = appleCamPos_, camDir = appleCamDir_;   // (apple.bat: its own still camera -- publishDeckApple)
    // -- DEAD: THE CAMERA RISES OFF THE BODY, LOOKING AT IT (user 2026-10-18: "then when the player starts floating
    //    upwards, the camera is looking at the body") -- from the rising eye (first person, whatever F5 was), turned
    //    toward the ragdoll's chest: eased in from where you were looking over the first half second, then held on it
    //    as the body falls and the eye climbs. Never quite straight down (the camera's up is the world's).
    static Vec3 sDeadLook(0.0f, 0.0f, -1.0f);
    static bool sDeadLookOn = false;
    // (the ragdoll's chest, or -- broken into meat -- where the body came apart: PlayerBody::deadFocus)
    const bool deadLook = player_.dead && playerBody_.deadShown() && !cineRig_;
    if (deadLook) {
        Vec3 want = playerBody_.deadFocus() - pos_;
        const float wl = sqrtf(dot(want, want));
        want = wl > 1e-3f ? want * (1.0f / wl) : Vec3(0.0f, -1.0f, 0.0f);
        // (at most 85 degrees down)
        const float hz = sqrtf(want.x * want.x + want.z * want.z), kMinHz = 0.087f;
        if (hz < kMinHz) {
            const Vec3 f = forward();
            const float fl = sqrtf(f.x * f.x + f.z * f.z);
            const float hx = hz > 1e-4f ? want.x / hz : (fl > 1e-4f ? f.x / fl : 0.0f);
            const float hzz = hz > 1e-4f ? want.z / hz : (fl > 1e-4f ? f.z / fl : -1.0f);
            want = Vec3(hx * kMinHz, want.y < 0.0f ? -0.9962f : 0.9962f, hzz * kMinHz);
        }
        if (!sDeadLookOn) sDeadLook = camDir;
        sDeadLookOn = true;
        const float k = 1.0f - expf(-6.0f * dt);
        Vec3 d = sDeadLook + (want - sDeadLook) * k;
        const float dl = sqrtf(dot(d, d));
        sDeadLook = dl > 1e-4f ? d * (1.0f / dl) : want;
        camPos = pos_;
        camDir = sDeadLook;
    } else {
        sDeadLookOn = false;
    }
    // -- F5: THE PLAYER SEEN FROM OUTSIDE (user 2026-10-12, "similar to how minecraft does it") --
    // 1 behind, 2 in front looking back at him; four metres off the eye along the look, as
    // Minecraft's four blocks, PULLED IN where the line meets the ground so the camera never
    // sits under the hill. The look itself is the player's: the crosshair still means the blow.
    // ...AND SHORT OF A TRUNK OR A ROCK: the first front view stood the camera inside the pine
    // in front of him and the whole frame was black.
    // [M]'s RISE AND FALL, the clock and which view (see the map view's block below): run first, so the F5 camera here
    // knows whether it is the player's own or only the map's. view_ is the map's 1 (the body drawn) only once the camera
    // is a few metres up -- under that the player's own view, so the swap is never seen; and a first-person player's
    // camera rises from, and comes back down to, the EYE itself -- not F5's camera four metres back, which the fall used
    // to end at and then jump in from ("when the transition comes back down and resumes the players pov, the transition is
    // a little jerky", user 2026-10-25)
    mapBlend_ = clampf(mapBlend_ + (mapView_ ? dt : -dt) / kMapBlendS, 0.0f, 1.0f);
    if (mapViewHeld_) {
        // (THE HAND STAYS ON THE PLAYER, user 2026-10-30: "dont take the object with you. keep it on the player. just when
        //  the camera pans upwards, dont have the hand object instantly dissapear": a first-person player's hand and its
        //  tool stay where his eye is -- posed off his own camera, drawn as a thing in the world (below, the held
        //  instance) -- while the camera rises away from them; the body's view (1, the tool in its fist) only once the
        //  camera is well up (kMapBodyAt), where the swap is a few pixels. It was the body from 4 % of the rise: the hand
        //  vanished the moment the camera moved, and popped back the moment it was home.)
        view_ = mapBlend_ > (mapPrevView_ == 0 ? kMapBodyAt : 0.04f) ? 1 : mapPrevView_;
        if (!mapView_ && mapBlend_ <= 0.0f) mapViewHeld_ = false;
    }
    const bool mapFromEye = mapViewHeld_ && mapPrevView_ == 0;
    if (view_ != 0 && !cineRig_ && !deadLook && !mapFromEye) {
        const float s = view_ == 1 ? -1.0f : 1.0f;
        // (C held: the camera's look is the orbit's, round the player's held one -- see gFreeLook)
        if (gFreeLook.on)
            camDir = Camera::direction(gFreeLook.yaw + gFreeLook.oy, clampf(gFreeLook.pitch + gFreeLook.op, -89.0f, 89.0f));
        const Vec3 eye = pos_;
        std::vector<Solid> nearby;
        world_.collidersNear(eye, thirdDistM_ + 2.0f, &nearby);   // (the wheel's distance -- thirdDistM_)
        auto blocked = [&](const Vec3 &p) {
            if (p.y < walkGroundM(walkWorld(), p.x, p.z) + 0.3f) return true;
            if (clip_.ok && trees_.trunkAt(double(p.x) + clip_.originX, double(p.z) + clip_.originZ, 0.35f))
                return true;
            for (const Solid &so : nearby)
                if (solidAtWorld(so, p.x, p.y, p.z, VOXEL_M)) return true;
            return false;
        };
        float d = thirdDistM_;
        for (float t = 0.3f; t <= thirdDistM_; t += 0.1f) {
            const Vec3 p = eye + camDir * (s * t);
            if (blocked(p)) {
                d = maxf(0.3f, t - 0.2f);
                break;
            }
        }
        camPos = eye + camDir * (s * d);
        if (view_ == 2) camDir = camDir * -1.0f;
    }
    // -- [M], THE MAP VIEW (user 2026-10-25, see mapView_): kMapViewM straight up over the player, looking down -- tipped a
    //    fiftieth toward -z so the camera's up (the world's, crossed) is north at the top of the screen
    // ...RISING TO IT AND FALLING BACK SMOOTHLY ("have the transition be smooth though when pressing m"): mapBlend_ runs to
    //    1 or 0 over kMapBlendS, and the camera is the player's own view (as built above) eased to the map's by a
    //    smoothstep of it -- position and look alike; the player's view (view_) put back once it is all the way down
    mapEyePos_ = camPos, mapEyeDir_ = camDir;   // (the player's own camera, before the map takes it -- the hand stays on it)
    {
        if (mapBlend_ > 0.0f && !cineRig_ && !deadLook) {
            const float e = mapBlend_ * mapBlend_ * (3.0f - 2.0f * mapBlend_);
            const float tt = clampf(mapBlend_ / kMapTurnShare, 0.0f, 1.0f);   // (the heading's: low down only)
            const float te = tt * tt * (3.0f - 2.0f * tt);
            const Vec3 overPos = pos_ + Vec3(0.0f, kMapViewM, 0.0f);
            // THE HEIGHT ON A CURVE THAT ZOOMS OUT AT A STEADY RATE (user 2026-10-25: "it blurred when going into the map
            // but seems fine when coming back down"): the picture is rebuilt from the frames before it, which takes a
            // zoom IN in its stride and smears a fast zoom OUT -- and a straight climb doubled the height every frame
            // for its first few metres (export v2_edit_001: sharpness 2700 -> 43 on the way up, ~2000 on the way down).
            // Exponential in height: about the same small zoom out a frame all the way up, the same 1.2 s to the top.
            constexpr float kMapRiseFromM = 3.0f;
            const float kz = std::log(1.0f + kMapViewM / kMapRiseFromM);
            const float up = (std::exp(e * kz) - 1.0f) / (std::exp(kz) - 1.0f);
            camPos = Vec3(camPos.x + (overPos.x - camPos.x) * e, camPos.y + (overPos.y - camPos.y) * up,
                          camPos.z + (overPos.z - camPos.z) * e);
            // THE LOOK AS A HEADING AND A PITCH, each eased on its own (the direction blended straight to "down, north up"
            // kept the player's heading until the last moment and then spun the map round to north in a few frames):
            // the pitch down by the rise's clock, the heading round to north (yaw 0) in its low part (kMapTurnShare)
            const float yawB = std::atan2(camDir.x, -camDir.z) * (180.0f / PI);
            const float pitchB = std::asin(clampf(camDir.y, -1.0f, 1.0f)) * (180.0f / PI);
            float dYaw = std::fmod(0.0f - yawB, 360.0f);
            if (dYaw > 180.0f) dYaw -= 360.0f;
            if (dYaw < -180.0f) dYaw += 360.0f;
            camDir = Camera::direction(yawB + dYaw * te, pitchB + (-89.5f - pitchB) * e);
        }
    }
    Camera cam;
    cam.origin = camPos;
    cam.target = camPos + camDir * 50.0f;
    gViewPos = camPos, gViewDir = camDir;   // (the T console's words are laid on THIS view -- see tickConsole3d)
    cam.fovDeg = viewFov();   // zoomed down the sights -- see adsZoom
    held_.viewZoom = adsZoom();
    // A PINHOLE, AND IT WENT BACK TO BEING ONE ON PURPOSE. The viewer did
    // briefly drive the thin lens from a "Depth of field" slider, and the
    // lens itself was correct -- but Ray Reconstruction assumes every sample
    // in a pixel comes from a single point, and an open lens is exactly what
    // breaks that. The result was not shallow focus, it was a smear the
    // denoiser could not resolve, which is what the note at the top of
    // render/camera.h warned about before it was tried.
    //
    // The lens is still driven by --aperture and --focus, which are OFFLINE
    // and accumulate with no denoiser in the way. That is where it works.
    cam.aperture = 0.0f;
    cam.focusDist = 40.0f;
    const V6Camera gcam = cam.gpu(tracer_.activeWidth(), tracer_.activeHeight());   // the traced subrect's aspect
    webCam_ = gcam, webCamOk_ = true;   // (the web page in the world is put on the screen through it -- ui/app_web.cpp)



    // -- the tool in the hand, for the tracer to hit ---------------------
    //
    // HERE AND NOT IN processInput, because the pose is expressed in the
    // CAMERA'S frame and referenced to its field of view -- it cannot be
    // built until the camera for this frame exists. The bob is read off the
    // player so the head and the hand ride one stride.
    //
    // renderOffline sets it separately, in its own sample loop, for the
    // reason it has to set the fog and the sky separately: it runs none of
    // the per-frame systems, so anything hung off this tick is absent from
    // every --out image.
    segEnd(kSegSetup);
    if (simScope) simScope.reset(), simScope.emplace(ctx, "sim:publish");   // (the frame's middle by its parts)
    lapBegin();   // ("publish + refit" by its parts -- kLapPubHand on)
    keepBareArmSlot(held_, world_.levelOn());
    reloadStoneTools();   // a stone_tools .vox saved since: read again into the hand (ui/app_room.cpp)
    {
        // ([M] rising from a first-person player: the hand posed off HIS camera, not the one going up -- see kMapBodyAt)
        const bool mapHand = mapViewHeld_ && mapPrevView_ == 0 && mapBlend_ > 0.0f && view_ == 0;
        V6Camera eyeG = gcam;
        if (mapHand) {
            Camera ec = cam;
            ec.origin = mapEyePos_, ec.target = mapEyePos_ + mapEyeDir_ * 50.0f;
            eyeG = ec.gpu(tracer_.activeWidth(), tracer_.activeHeight());
        }
        const HeldXform hx = held_.xform(mapHand ? eyeG : gcam, player_.bobPhase, player_.bobAmp);
        // KEPT FOR THE NEXT FRAME'S RELEASE. loose() runs in processInput,
        // before the hand is placed, so what it can read is where the bow
        // was last frame -- which is what the JS engine reads too, off its
        // own prevCam. A frame of lag on a launch point that moves with the
        // bob is not something an eye can see.
        lastHeld_ = hx;
        tickBiteFlights(world_, held_, hx, simMs_);   // the bites fly to the mouth, the bench's way -- ui/app_room.cpp (user 2026-12-03)
        // AFTER THE POSE, because it reads it. The badge is rewritten every
        // frame rather than on a change: the hand bobs and sways, so the
        // point it hangs off moves whether or not the COUNT does.
        setStackBadge();
        setDropBadges();   // the x2 over a stack of steak -- see ui/app_room.inl
        tickVolume3d();    // the 3D sound slider, settings menu only -- after the hand's badge cleared its slot
        tickTeleport3d();  // the compass's biome list as gold 3D text (2026-10-07)
        tickCredits3d();   // the book's credits, the same gold 3D text (2026-11-01)
        tickLoadBar3d();   // a hop loading: the voxel loading bar (2026-10-07)
        setCineName(camPos, camDir, dt);   // Right Shift in cinema -- see ui/app_cinema.inl
        botLabel(camPos, camDir);          // "bot" over the bot's head -- see player/app_bot.cpp
        netLabels(camPos, camDir);         // the other players' names over theirs -- player/app_net.cpp
        benchLabels(tracer_.holo, peers_.empty());   // /bench's voxels' names and counts, in those slots -- player/app_mapedit.cpp
        // V2_TEST_STACK: a TEST knob -- at frame 40 a stack of two steaks is
        // spilled three metres ahead, so a headless shot can see the x2.
        // --room ON A STREAMED MAP: the settle block's chunkAt never answers on the clip ground, so the panel opens
        // at frame 200 instead (2026-11-01, for the globe and the book's shots)
        if (opt_.roomAtStart && !pauseOpen_ && shotFrames_ == 200) setRoomOpen(true);
        // (V2_HOME_START=1: the player's room opened at the same frame -- a headless look at it, setHomeRoom)
        if (std::getenv("V2_HOME_START") && !gHomeRoom && shotFrames_ == 200) {
            setHomeRoom(true);
            float hy = 0.0f, hp = 0.0f;   // (V2_HOME_LOOK=<yaw>,<pitch>: where the look faces once in)
            if (const char *l = std::getenv("V2_HOME_LOOK"); l && std::sscanf(l, "%f,%f", &hy, &hp) == 2) yaw_ = hy, pitch_ = hp;
        }
        if (std::getenv("V2_TEST_STACK") && shotFrames_ == 40) {
            const Vec3 f = forward();
            dropMeatAt(player_.pos + Vec3(f.x * 3.0f, 1.2f, f.z * 3.0f), 2);
        }
        // CINEMA HIDES THE TOOL HERE, AT THE DRAW, and nowhere else -- see
        // toggleCinema for why it no longer touches held_.shown.
        // (the crafting grid puts the FEATHER in the hand instead -- setCraftOpen, user 2026-10-12)
        // (...but IN THE CANOE the hand keeps what it holds -- user 2026-11-28: "when I go in first person on the boat. let he
        //  keep holding whatevers in my hand in first person" + "I want be able to fish in third person": first person, the
        //  hand at the seat's eye; F5, the body's fist -- below)
        const bool canoeHand = car_.on && car_.shown && carSpec_.name == "canoe";
        const bool handDrawn = hx.show && !cinema_ && view_ == 0 && !bootLoading_ && (!car_.on || canoeHand) && !editOn_;   // F5's outside views show the body instead (and nothing in the hand at the wheel)
                                                                                       // (and the boot's 3D finish: a view, no hand)
        // ...AND THE BODY HOLDS IT THERE (user 2026-10-12: "the hand held items dont show in third person"): in its
        // right fist, as a thing in the world (heldInFist; World::setHeldInstance inWorld). The tracer is still told
        // handDrawn below -- false out here -- so the camera's own held trace stays off.
        HeldXform fist;
        const Vec3 lookDir = forward();
        const bool inFist = heldInFist(playerBody_, held_, &fist, &lookDir);
        // FIRST PERSON (user 2026-10-13: "make the shadows correctly in relation to the players body"): the drawn
        // tool is the camera's and casts nothing; its shadow comes from this fist pose on the shadow-only body. The
        // empty hand has no fist pose -- the body's own arm is its shadow.
        gHeldFistOn = handDrawn && world_.playerBodyShadowOnly && inFist;
        if (gHeldFistOn) {
            for (int k = 0; k < 9; ++k) gHeldFistM[k] = fist.m[k];
            gHeldFistT[0] = fist.tx, gHeldFistT[1] = fist.ty, gHeldFistT[2] = fist.tz;
        }
        // (heldDrawModel: the fishing rod's pole alone -- its line is drawn row by row by tickRodLine, below)
        if (view_ != 0 && inFist)
            world_.setHeldInstance(heldDrawModel(fist.m), fist.m, fist.tx, fist.ty, fist.tz, true, /*inWorld*/ true);
        else
            world_.setHeldInstance(heldDrawModel(hx.m), hx.m, hx.tx, hx.ty, hx.tz, handDrawn, /*inWorld*/ mapHand);
        tickRodLine(gcam, hx, fist, handDrawn, inFist, float(dt));   // ...and its line, swinging in the wind (ui/app_room.cpp)
        world_.flushFlyerInstances();   // (the band went up at the flock's flush; the fist's shadow slot after it)
        tickTorch(gcam, dt);   // ...and the LEFT hand's torch, at night in the ESC menu or the crafting grid
        // ...AND IN THIRD PERSON, WHERE THE BODY'S FIST HOLDS IT (user 2026-10-27: "in third person, when holding a torch, I
        // don't see any emmissive light"): handDrawn is the camera's hand only, so out in F5's views the flame and the
        // spark lit nothing -- there they are lit from the fist's pose, the one the item is drawn in
        const bool fistDrawn = view_ != 0 && inFist && !cinema_ && !bootLoading_;
        const HeldXform &litAt = fistDrawn ? fist : hx;
        publishHeldCampfireLight(litAt, handDrawn || fistDrawn);   // ...and a campfire in the right hand (ui/app_room.cpp)
        publishHeldFlintLight(litAt, handDrawn || fistDrawn);      // ...and the flint and steel's spark (ui/app_room.cpp)
        // -- AND NOTHING IS RESET HERE. READ THIS BEFORE ADDING IT BACK --
        //
        // (user 2026-09-20: "when pulling the bow back or switching weapons
        //  there seems to be noise on the entire screen.")
        //
        // A `resetHistoryNextFrame()` used to sit on this line, on the
        // frame the held MODEL changed, put there to chase the steak's
        // residue. It is gone, and the reason is that it was never a local
        // fix: that flag is the same one a resize, a teleport and a quality
        // change set, and it throws away RAY RECONSTRUCTION'S WHOLE
        // HISTORY -- every pixel of the screen, not the tool's. What comes
        // back is one un-denoised frame of the entire wood, which is the
        // noise that was reported.
        //
        // AND IT FIRED CONSTANTLY, because a held model changes far more
        // often than a held OBJECT does: the bow steps through three models
        // as it is drawn and more as it settles, a gun steps through its
        // reload strip, a food steps through its bite frames. So the two
        // actions in the report are exactly the two that stepped a strip.
        //
        // THE TOOL'S OWN PIXELS ARE ALREADY HANDLED, and by the right
        // mechanism: V6Params::heldPrevValid drops to 0 when the held
        // OBJECT changes, which invalidates the motion vector for the item
        // and for nothing else. Its note says why the same must not be done
        // per model -- the frames of a strip share an origin and a pose by
        // construction, so their motion vector stays good, and invalidating
        // it would throw one away on every frame of a draw.
        //
        // If the residue comes back, it belongs there or in the guide
        // buffers, per pixel. It does not belong on a flag that means "the
        // world the history describes no longer exists".
        // ...and the tracer is told the same pose, because it is the one
        // thing in this scene whose motion vector cannot be worked out from
        // where it is in the world -- see V6Params::heldPrev0. It keeps its
        // own previous copy and steps it with prevCam_, which is the only
        // way the two can be guaranteed to describe the same frame.
        // ...AND WHICH TOOL IT IS, so a change of hands does not carry the
        // last one's motion vector onto this one. See heldPrevValid.
        // drawnTool(), NOT selected(). This is the identity the motion
        // vector is invalidated on (V6Params::heldPrevValid), so it has to
        // name the geometry that is on screen -- during a swap the hand
        // holds the new tool and the old one is still falling out of frame,
        // and telling the tracer the new one's name there would throw away
        // a perfectly good vector for every frame of the drop.
        tracer_.setHeldXform(hx.m, hx.tx, hx.ty, hx.tz, handDrawn, held_.drawnTool());
        // THE FLINT AND STEEL'S PIECES (V6Params::heldPartLo): on a frame its strike stepped, each piece's box now and how
        // far it moved since the frame shown before -- the striker's sweep and the spark's flight get motion vectors
        {
            const int fNow = handDrawn ? flintShown_ : -1, fWas = flintPrevShown_;
            for (int k = 0; k < 2; ++k) tracer_.setHeldPart(k, false);
            if (fNow >= 0 && fWas >= 0 && fNow != fWas && fNow < int(flintParts_.size()) && fWas < int(flintParts_.size()))
                for (int k = 0; k < 2; ++k) {
                    const float *c = flintParts_[size_t(fNow)].data() + k * 7, *p = flintParts_[size_t(fWas)].data() + k * 7;
                    if (c[6] < 0.5f || p[6] < 0.5f) continue;   // (the spark's first frame: nothing to come from)
                    const float d[3] = {c[0] - p[0], c[1] - p[1], c[2] - p[2]};
                    tracer_.setHeldPart(k, true, c, c + 3, d);
                }
            flintPrevShown_ = fNow;
        }
        lap(kLapPubHand);
        hStart();
        arrows_.publish(world_);
        bullets_.publish(world_);
        drops_.publish(world_);
        // ...AND THE TWO THAT ARE PUBLISHED HERE RATHER THAN BESIDE THEIR
        // OWN TICK. They were gated on the pause room along with the tick
        // -- a publish without a tick writes the population back into the
        // band at the position it last held in the wood, undoing the
        // hideFlyerBand the room did on the way in. Both the room and that
        // hide are gone; the wood ticks while the buttons are up, so these
        // two publish with it.
        if (!world_.levelOn()) {   // see arcadeLife
            // (not where they do not tick: the canyon's flies and Antarctica hold their slots -- see songOnly)
            if (!place().songbirdsOnly && !canyonHere_ && !arcticHere_) flock_.publish(world_);
            if (!arcticHere_ && !place().sonoranLife) birds_.publish(world_);
        }
        hPub_ += hStop();
        lap(kLapPubMovers);
        // the top level's device cost, rebuild or refit (2026-10-04 pass)
        simScope.reset();   // (the frame's middle ends here -- see where it began)
        FALCOR_PROFILE(ctx, "tlas");
        if (++lastPosTick_ >= 600) lastPosTick_ = 0, saveLastPos(), saveWindowPlacement(), saveInventory();   // ~10 s: a crash keeps it too (the window's spot and the kit as well)
        if (++worldSaveTick_ >= 1800) worldSaveTick_ = 0, saveWorld();   // ~30 s: the world as it is (only if it changed)
        // THE GRASS IN THE WIND, v1.6's WAY (2026-10-11, user: "implement the v1.6 grass sway
        // approach"): the blades near the eye are TreeStream's instances, leaned with the trees'
        // (TreeStream::grassUpdate); the walk leaves their disc to them (tracer_.grassWind).
        // Always on (user 2026-10-11, the [\] toggle removed); V2_GRASS_SWAY=0 turns it off for a test.
        // (not on the deck or in the level -- see tickClip: the wood waits as you left it)
        const bool inWood = clip_.ok && !world_.staged() && !world_.levelOn();
        if (inWood) {
            // OFF (user 2026-10-11: "turn off all foilage sway" -- trees, bushes, flowers and grass alike;
            // TreeStream's V2_TREE_SWAY=1 and this V2_GRASS_SWAY=1 bring them back)
            // ...SWITCHED ON [L]'s wind box (opt_.swayOn); V2_GRASS_SWAY=1 forces it on (a test)
            static const bool kGrassForce = std::getenv("V2_GRASS_SWAY") && std::atoi(std::getenv("V2_GRASS_SWAY")) == 1;
            // (NOT paused with the trees' sway at a jet's speed -- TreeStream::swayPaused: the disc going to nothing flips the
            //  trace's V2_GRASS_SWAY define, a variant compiled on the spot -- one 157 s frame, measured 2026-11-15)
            const bool on = kGrassForce || (opt_.swayOn && opt_.showGrass);   // (no blades to sway with the grass off)
            static const bool kGrassStats = std::getenv("V2_GRASS_STATS") != nullptr;
            const auto gt0 = std::chrono::steady_clock::now();
            // ONE WIND FOR EVERY PLANT (2026-10-11): the shared gust moves on first -- the grass
            // here and the trees, shrubs and flowers in sway() below all lean by it
            trees_.windTick(clip_.originX + double(pos_.x), clip_.originZ + double(pos_.z), windField().prevailing(), float(dt));
            // (not while the boot's models go in: the blades' and the beds' models are minted after the trees', as ever)
            if (!trees_.modelsLoading())
                tracer_.grassWind = trees_.grassUpdate(clip_, pos_, world_, windField().prevailing(), float(dt), on);
            // ...AND THE SEAWEED ON THE LAKES' BEDS (TreeStream::weedUpdate): drawn with the water, swaying with the wind box
            if (!trees_.modelsLoading())
                trees_.weedUpdate(clip_, pos_, world_, float(dt), opt_.showWater, (opt_.swayOn || kGrassForce) && !trees_.swayPaused());
            if (kGrassStats) {   // V2_GRASS_STATS=1: the sway's CPU cost and its disc, every 300 frames
                static double sum = 0.0, worst = 0.0;
                static int n = 0;
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gt0).count();
                sum += ms, worst = std::max(worst, ms);
                if (++n == 300) {
                    std::printf("[grass] blades %d  disc %.1f m  cpu avg %.2f ms  worst %.2f ms\n", trees_.grassBlades,
                                double(tracer_.grassWind.z), sum / n, worst);
                    sum = worst = 0.0, n = 0;
                }
            }
        }
        lap(kLapPubGrass);
        // THE STREAMED WOOD IN THE WIND (TreeStream::sway): its leans go up before the refit
        // ([L]'s wind box: one switch for the trees, bushes and flowers; V2_TREE_SWAY=1 forces it on for a test)
        static const bool kSwayForce = std::getenv("V2_TREE_SWAY") && std::atoi(std::getenv("V2_TREE_SWAY")) == 1;
        trees_.treeSwayOn = trees_.plantSwayOn = kSwayForce || opt_.swayOn;
        // [L]'s WORLD box: which layers of the wood stream in (a layer switched off gives its regions back)
        trees_.setShown(opt_.showTrees, opt_.showShrubs, opt_.showFlowers, opt_.showBoulders, opt_.showMushrooms);
        // ...and what the ground paints: the grass blades and the lakes (a change repaints every level)
        // [L]'s SHADOWS box: the shader's numbers every frame, and the rings that carry blades (a change repaints)
        tracer_.shadowCfg = Falcor::float4(opt_.longShadows ? std::clamp(opt_.longShadowX, 1.0f, 6.0f) : 1.0f,
                                           std::clamp(opt_.grassShadeM, 0.3f, 3.2f), std::clamp(12.0f * opt_.grassShadeM, 4.0f, 24.0f),
                                           opt_.slopeSmooth ? 1.0f : 0.0f);
        {   // THE FADES: the grass's strands by how many rings carry them (their half widths ~102 / 205 / 410 m, less room
            // for the level's re-centring), the plant layers' from the stream
            static const float kStrandGone[3] = {82.0f, 175.0f, 350.0f};
            const float sg = clip_.ok ? kStrandGone[std::clamp(clip_.strandRings, 1, 3) - 1] : 0.0f;
            tracer_.strandFade = Falcor::float4(pos_.x, pos_.z, 0.62f * sg, sg);
            float f[4] = {0, 0, 0, 0}, g[4] = {0, 0, 0, 0};
            if (trees_.ok)
                for (int q = 0; q < 4; ++q) trees_.plantFade(q, &f[q], &g[q]);
            tracer_.plantFade0 = Falcor::float4(f[0], g[0], f[1], g[1]);
            tracer_.plantFade1 = Falcor::float4(f[2], g[2], f[3], g[3]);
        }
        // (V2_LONG_X / V2_GRASS_SHADE_M, MEASURING: the long shadows' length and the grass's shadow height over the settings --
        //  a headless run reads no settings file, 2026-11-22's frame-time A/B)
        if (const char *e = std::getenv("V2_LONG_X")) tracer_.shadowCfg.x = std::clamp(float(std::atof(e)), 1.0f, 6.0f);
        if (const char *e = std::getenv("V2_GRASS_SHADE_M")) {
            const float m = std::clamp(float(std::atof(e)), 0.1f, 3.2f);
            tracer_.shadowCfg.y = m, tracer_.shadowCfg.z = std::clamp(12.0f * m, 1.0f, 24.0f);
        }
        tracer_.shadowCfg2 = Falcor::float4(std::cos(std::clamp(opt_.sunSizeDeg, 0.265f, 1.5f) * 0.01745329f), opt_.lampShadows ? 1.0f : 0.0f,
                                            opt_.farTreeShadows ? 1.0f : 0.0f, opt_.bodyShadow ? 1.0f : 0.0f);
        if (clip_.ok && clip_.strandRings != std::clamp(opt_.grassShadeRings, 1, 3)) {
            clip_.strandRings = std::clamp(opt_.grassShadeRings, 1, 3);
            clip_.repaintAll();
        }
        if (clip_.ok && (clip_.showStrands != opt_.showGrass || clip_.showWater != opt_.showWater)) {
            // ...and the secondary rays' mesh under the lakes follows the water (GroundMesh::dropLakes),
            // every tile regathered a few a frame -- left drained under a filled lake, its half-dropped
            // triangles shadowed the shallows in dark blots (user 2026-10-11)
            if (clip_.showWater != opt_.showWater && gmesh_.ok) {
                gmesh_.dropLakes = !opt_.showWater;
                gmesh_.regatherAll();
            }
            clip_.showStrands = opt_.showGrass, clip_.showWater = opt_.showWater;
            clip_.repaintAll();
        }
        if (inWood && !trees_.modelsLoading())
            trees_.sway(world_, pos_, clip_.originX, clip_.originZ, clip_.datumY, windField().view(), float(dt));
        lap(kLapPubSway);
        world_.refitTlas();
        lap(kLapPubTlas);
    }
    segEnd(kSegPublish);

    // Constant grain: start from nothing EVERY frame, not just when the
    // camera moves. Moving already did this -- it is what made a walking
    // frame noisy -- so doing it always is what makes the two identical.
    // -- V2_ABLATE -- see kAblFirst -------------------------------------
    //
    // BOOKED BEFORE THIS FRAME'S WORK: getGpuTime is the PREVIOUS frame's,
    // so it goes to the phase that frame ran in. Every switch is restored
    // and then this phase's one thing is turned off, so no phase can leak
    // into the next.
    if (opt_.profile && ablateOn()) {
        static const bool fog0 = volfog_.enabled, cloud0 = clouds_.enabled,
                          atmo0 = atmo_.enabled;
        Falcor::Profiler *ap = getDevice()->getProfiler();
        if (ap && !ablCam_) {
            for (Falcor::Profiler::Event *e : ap->getEvents()) {
                if (!e) continue;
                const std::string nm = e->getName();
                const auto ends = [&nm](const std::string &tail) {
                    return nm.size() >= tail.size() &&
                           nm.compare(nm.size() - tail.size(), tail.size(), tail) == 0;
                };
                if (ends("/camera")) ablCam_ = e;
                else if (ends("/fog")) ablFogEv_ = e;
                else if (ends("/onFrameRender")) ablRoot_ = e;
            }
        }
        const int f = ablFrame_++;
        const int prev = f - 1;
        if (prev >= kAblFirst && ablCam_) {
            const int pp = (prev - kAblFirst) / kAblLen;
            if (pp < kAblCount && (prev - kAblFirst) % kAblLen >= kAblSkip) {
                ablSum_[pp] += ablCam_->getGpuTime();
                ablFog_[pp] += ablFogEv_ ? ablFogEv_->getGpuTime() : 0.0f;
                ablAll_[pp] += ablRoot_ ? ablRoot_->getGpuTime() : 0.0f;
                ++ablN_[pp];
            }
        }
        volfog_.enabled = fog0;
        clouds_.enabled = cloud0;
        atmo_.enabled = atmo0;
        const int phase = f < kAblFirst ? -1 : (f - kAblFirst) / kAblLen;
        if (phase != ablPrevPhase_ && phase >= 0 && phase < kAblCount) {
            std::printf("  ablate   phase %d: %s\n", phase, kAblName[phase]);
            std::fflush(stdout);
        }
        ablPrevPhase_ = phase;
        switch (phase) {
            case kAblNoFog: volfog_.enabled = false; break;
            case kAblNoClouds: clouds_.enabled = false; break;
            case kAblNoSky: cfg.skyRays = 0; break;
            case kAblDepth1: cfg.maxDepth = 1; break;
            case kAblDepth3: cfg.maxDepth = mini(cfg.maxDepth, 3); break;
            case kAblNoAtmo: atmo_.enabled = false; break;
            default: break;
        }
    }

    const int spf = maxi(1, opt_.samplesPerFrame);
    cfg.samplesPerFrame = spf;
    // GPU TIMESTAMPS, and only under --profile. The whole point is to be
    // able to say "the denoiser is two thirds of the frame" as a
    // measurement rather than as the difference between two runs with
    // different settings, which is a comparison of two different frames.
    Falcor::Profiler *prof = opt_.profile ? getDevice()->getProfiler() : nullptr;
    bool reconstructed = false;

    // -- the sky, before anything that reads IT --------------------------
    //
    // Ahead of the probes as well as the trace: both read skyDome(), and a
    // table rebuilt after the probes had already sampled it would light the
    // indirect fill from the PREVIOUS sun position. Almost always a no-op --
    // see the movement test in Atmosphere::update.
    if (atmo_.enabled && atmo_.available()) {
        FALCOR_PROFILE(ctx, "atmosphere");
        atmo_.update(ctx, world_.sky.gpu(), pos_.y,
                     Sky::SUN_IRRADIANCE * world_.sky.sunScale);
    }

    // -- the probes, before anything that reads them ---------------------
    //
    // THE VOLUME FOLLOWS THE PLAYER, snapped to whole probe spacings inside
    // setOrigin. An unsnapped origin would slide the grid a fraction of a
    // cell every frame, and since a probe's irradiance is a moving average
    // over about thirty frames, sliding it means every probe is permanently
    // averaging light from somewhere it no longer is. The symptom is
    // indirect light that smears along behind you as you walk.
    //
    // Traced BEFORE the camera sample, so the atlas the tracer reads
    // already holds this frame's rays rather than last frame's.
    // ...AND UNDER THE VIDEO EDITOR (user 2026-11-16: "the playback on the video is laggy. not smooth at all"): it covers
    // the screen, and the world was path-traced behind it at full price -- the Rockies at 4K, ~30 ms a frame -- so the
    // editor, drawn in the same frame, could not show more than the game's 17-21 frames a second of a 60 fps take.
    // Frozen, every pass of the world returns at once and the last frame stays behind the editor's dimmed backdrop.
    // V2_EDIT_LIVE=1: traced as before
    static const bool kEditLive = std::getenv("V2_EDIT_LIVE") != nullptr;
    // (NOT FOR THE WEB PAGE ANY MORE -- user 2026-11-19: "I still cant move my player while in the internet": the world was
    //  held still while a page had the pointer, a picture walked past unseen; the window is drawn in the live frame now)
    tracer_.frozen = videoEdit_.isOpen() && !kEditLive;   // (Tracer::frozen)
    tickFireLive();   // V2_FIRE_LIVE only; app_tests_interaction.inl
    if (opt_.r.giMode == 1 && ddgi_.available()) {
        FALCOR_PROFILE(ctx, "probes");
        ddgi_.setOrigin(pos_);
        tracer_.traceProbes(ctx);
    }

    // Fill the next band of the cloud cache. Does nothing once the volume
    // is complete, which is the normal state after the first few frames --
    // the deck is a periodic TILE and has no evolution clock, so there is
    // never anything to refill for either movement or time.
    // (the Cumulus port's light cache follows the key light -- clouds.h tickLight: marched again, a few slices a frame,
    //  once the sun or moon has moved half a degree)
    if (clouds_.available()) {
        const Vec3 kd = world_.sky.sunDir().y > 0.0f ? world_.sky.sunDir() : world_.sky.moonDir();
        clouds_.setKeyDir(kd.x, kd.y, kd.z);
    }
    if (clouds_.available() && !clouds_.filled()) {
        FALCOR_PROFILE(ctx, "cloudfill");
        clouds_.update(ctx);
    } else if (clouds_.available()) {
        FALCOR_PROFILE(ctx, "cloudlight");
        clouds_.tickLight(ctx);
    }
    // THE WAVE SPECTRUM, this frame's tiles -- render/waterwaves.h
    // ONLY WHILE THE WATER IS DRAWN WITH IT (2026-10-06, "it seems my current build
    // is slower"): with every wave model off -- still water, the default -- it
    // still built its tiles every frame for nothing to read, 0.08 ms of GPU and
    // 0.2 ms of main thread. Swell (the march) or the spectrum off: nobody reads it.
    if (waves_.available() && (tracer_.waterFlags & kWFSpectrum) != 0u && (tracer_.waterFlags & kWFSwell) != 0u) {
        FALCOR_PROFILE(ctx, "waves");
        waves_.update(ctx, double(waveClock_));
    }
    // THE SMOOTH WATER (2026-10-11, TraceGround.slang's V2_SMOOTH_WATER; [\] swaps it with the
    // v1.6 water): the FFT ocean at a LAKE's sea state -- fetch-limited, V2_WATER_FETCH metres
    // upwind (Tahoe ~15 km) -- marched by the camera as one continuous surface. Its reach either
    // side of the still line is the significant height (4 sigma); full height from 3 m deep.
    tracer_.smoothWater.x = 0.0f;
    tracer_.smoothTiles = Falcor::float4(0.0f);
    if (smoothWater_ && waterMode_ == 2 && ww_.available() && clip_.ok) {
        // ...NVIDIA WAVEWORKS 2 MAKES THE WAVES (render/waveworks.h): the same lake sea state -- Flow's wind, the fetch --
        // simulated by WaveWorks and written into the ocean's cascades; the march takes its tiles (gClip34)
        FALCOR_PROFILE(ctx, "waveworks");
        static const float kFetchW = std::getenv("V2_WATER_FETCH") ? float(std::atof(std::getenv("V2_WATER_FETCH"))) : 15000.0f;
        static const float kWindW = std::getenv("V2_SMOOTH_WIND") ? float(std::atof(std::getenv("V2_SMOOTH_WIND"))) : -1.0f;
        // A ROUGHER SEA (user 2026-11-14, "do all 3" -- WaveWorks' foam, a rougher sea, new water shading): the lake's waves
        // at a fresh breeze at least -- 10 m/s, or Flow's wind x1.6 when it blows harder -- so WaveWorks' whitecaps and
        // its foam streaks have a sea to come from (Flow's own ~5 m/s raised a 0.3 m chop that read as our FFT's).
        // V2_WW_WIND_MIN sets the floor (0: Flow's wind as it is)
        static const float kWindMin = std::getenv("V2_WW_WIND_MIN") ? float(std::atof(std::getenv("V2_WW_WIND_MIN"))) : 10.0f;
        const float ws = kWindW >= 0.0f ? kWindW : std::max(kWindMin, ocean_.windSpeed() * 1.6f);
        ww_.update(ctx, double(simMs_) * 0.001, ws, ocean_.windDirX(), ocean_.windDirZ(), kFetchW, ocean_);
        tracer_.smoothWater = Falcor::float4(1.0f, std::max(ww_.reach(), 0.02f), 3.0f, 16.0f);
        tracer_.smoothTiles = Falcor::float4(ww_.tile(0), ww_.tile(1), ww_.tile(2), 1.0f);
    } else if (smoothWater_ && ocean_.available() && clip_.ok) {
        FALCOR_PROFILE(ctx, "ocean");
        static const float kFetch = std::getenv("V2_WATER_FETCH") ? float(std::atof(std::getenv("V2_WATER_FETCH"))) : 15000.0f;
        // (the NEW WATER's sea -- [L], applyNewWater -- unless the env says otherwise: the same on every map)
        ocean_.setFetch(opt_.newWater && !std::getenv("V2_WATER_FETCH") ? kNewWaterFetchM : kFetch);
        // V2_SMOOTH_WIND=<m/s>: a MEASURING override of the wind the sea is built by (Flow's direction kept)
        static const float kWind = std::getenv("V2_SMOOTH_WIND") ? float(std::atof(std::getenv("V2_SMOOTH_WIND"))) : -1.0f;
        const float windNow = kWind >= 0.0f ? kWind : opt_.newWater ? kNewWaterWindMps : -1.0f;
        if (windNow >= 0.0f) ocean_.setWind(windNow * ocean_.windDirX(), windNow * ocean_.windDirZ(), 1.0e3f);
        ocean_.update(ctx, dt);
        // (the march: at most 16 steps -- 24 cost more than it showed, the perf pass 2026-10-11)
        tracer_.smoothWater = Falcor::float4(1.0f, std::max(ocean_.significantHeight(), 0.02f), 3.0f, 16.0f);
        static const bool kLog = std::getenv("V2_SMOOTH_LOG") != nullptr;
        static int logTick = 0;
        if (kLog && ++logTick >= 300) {
            logTick = 0;
            const int lt = clip_.lakeTopVox(int(std::floor(pos_.x / ClipGround::kCell0)), int(std::floor(pos_.z / ClipGround::kCell0)));
            std::printf("[water] smooth: wind %.1f m/s (%.2f, %.2f), fetch %.0f m -> Hs %.2f m, peak %.1f m | eye y %.2f, "
                        "lake under it %.2f\n",
                        ocean_.windSpeed(), ocean_.windDirX(), ocean_.windDirZ(), ocean_.fetch(),
                        ocean_.significantHeight(), ocean_.peakLength(), pos_.y,
                        lt == ClipGround::kNoLake ? -1.0f : clip_.datumY + float(lt + 1) * ClipGround::kCell0);
            std::fflush(stdout);
        }
    }
    // THE POND'S RIPPLES (render/ripplesim.h -- Crest's dynamic waves; user 2026-11-28, water.bat: "simulate a pond"): the
    // window follows the player; what moves through the water pushes it -- the legs wading (a dip under each stride, and the
    // bow ahead of them), a body swimming (wider), and now and then a fish rising for a fly somewhere round you
    tracer_.ripple = Falcor::float4(0.0f);
    tracer_.rippleTex = nullptr;
    if (ripple_.available() && opt_.newWater && tracer_.smoothWater.x > 0.5f && clip_.ok) {   // (the new water's -- [L])
        FALCOR_PROFILE(ctx, "ripples");
        const double wx = clip_.originX + double(pos_.x), wz = clip_.originZ + double(pos_.z);
        // the still water's surface at local (x, z) (y, local), or a NaN where it is dry
        auto surfaceAt = [&](float x, float z) {
            const int lt = clip_.lakeTopVox(int(std::floor(x / ClipGround::kCell0)), int(std::floor(z / ClipGround::kCell0)));
            return lt == ClipGround::kNoLake ? std::nanf("") : clip_.datumY + float(lt + 1) * ClipGround::kCell0;
        };
        // A FISH'S LEAP, OUT AND BACK IN (user 2026-12-01: "can you make the fish cause ripples in the water whne they jump
        // out and back in?" -> "an actual ripple in the water, something like the canoe does. but make the ripple
        // circular"): each surface the lake's fish broke this tick (LakeLife::splashesThisTick -- leaving it and landing
        // again, the same points the spray and the splash sound take) drops a round dent into the ripple sim, so a ring runs
        // out from it, fades and crosses the others. First in the frame, so the swimmers' wakes below never crowd them out
        // (push takes kMaxDrops a frame). Inside the sim's window only (51 m round you)
        {
            const float reachM = 0.5f * RippleSim::kCell * float(RippleSim::kN) - 1.0f;
            for (const Vec3 &sp : lake_.splashesThisTick()) {
                const float dx = sp.x - pos_.x, dz = sp.z - pos_.z;
                if (std::fabs(dx) > reachM || std::fabs(dz) > reachM) continue;
                ripple_.push(float(clip_.originX + double(sp.x)), float(clip_.originZ + double(sp.z)), 0.35f, -0.045f);
            }
        }
        static Vec3 lastRip = pos_;
        const float sdt = std::max(1e-3f, dt);
        const float vx = (pos_.x - lastRip.x) / sdt, vz = (pos_.z - lastRip.z) / sdt;
        lastRip = pos_;
        const float speed = std::sqrt(vx * vx + vz * vz);
        const float surf = surfaceAt(pos_.x, pos_.z);
        const float feet = pos_.y - 1.62f;
        if (!std::isnan(surf) && feet < surf && pos_.y > surf - 0.6f && speed < 12.0f) {
            const float sub = std::clamp(surf - feet, 0.0f, 1.6f);   // how deep the body stands in it
            const bool swim = sub > 1.3f;
            if (speed > 0.15f) {
                const float a = std::min(0.03f, (swim ? 0.010f : 0.007f) * speed * (0.4f + 0.6f * std::min(sub, 1.0f)));
                ripple_.push(float(wx), float(wz), swim ? 0.45f : 0.3f, -a);   // the dip the legs / the body leave
                const float ux = vx / speed, uz = vz / speed;
                ripple_.push(float(wx) + ux * 0.45f, float(wz) + uz * 0.45f, swim ? 0.35f : 0.25f, 0.6f * a);   // the bow
            } else {
                static float bob = 0.0f;   // standing still: the odd small ring as the body sways
                bob += dt;
                if (bob > 1.7f) bob = 0.0f, ripple_.push(float(wx), float(wz), 0.25f, -0.004f);
            }
        }
        // THE FISH THEMSELVES (user 2026-11-28: "have the fish cause ripples in the water, like the player seems to cause
        // ripples" -- was a ring at a random spot every few seconds, no fish there): every live fish of the lake's within
        // the sim's window that swims near the top pushes the water as it goes -- the dip its back leaves, harder the
        // faster it swims and the nearer the surface it is (none past 0.8 m down; a leap that breaks the surface the
        // most). The nearest first, as many as the frame's drops leave room for. V2_RIPPLE_FISH=0: none.
        static const bool kFish = !(std::getenv("V2_RIPPLE_FISH") && std::atoi(std::getenv("V2_RIPPLE_FISH")) == 0);
        if (kFish) {
            constexpr float kFishWakeDepthM = 0.8f;
            struct Wake { float d2, x, z, a; };
            Wake wk[RippleSim::kMaxDrops];
            int nw = 0;
            const float reachM = 0.5f * RippleSim::kCell * float(RippleSim::kN) - 1.0f;   // (inside the 51 m window)
            lake_.forEachFishNear(pos_.x, pos_.z, reachM, [&](float fx, float fy, float fz, float spd) {
                const float fs = surfaceAt(fx, fz);
                if (std::isnan(fs)) return;
                const float depth = fs - fy;   // (negative: a leap, out of the water)
                if (depth > kFishWakeDepthM || depth < -1.5f) return;
                const float up = std::clamp(1.0f - depth / kFishWakeDepthM, 0.0f, 1.5f);   // (how near the top)
                const float a = std::min(0.02f, 0.0035f * std::clamp(spd, 0.3f, 5.0f) * up * up);
                if (a < 2.0e-4f) return;
                const float dx = fx - pos_.x, dz = fz - pos_.z;
                Wake w{dx * dx + dz * dz, fx, fz, a};
                if (nw < RippleSim::kMaxDrops) wk[nw++] = w;
                else {   // (keep the nearest)
                    int fi = 0;
                    for (int q = 1; q < nw; ++q) if (wk[q].d2 > wk[fi].d2) fi = q;
                    if (w.d2 < wk[fi].d2) wk[fi] = w;
                }
            });
            std::sort(wk, wk + nw, [](const Wake &p, const Wake &q) { return p.d2 < q.d2; });
            for (int q = 0; q < nw; ++q)   // (push drops the ones past kMaxDrops -- the player's own went first)
                ripple_.push(float(clip_.originX + double(wk[q].x)), float(clip_.originZ + double(wk[q].z)), 0.18f, -wk[q].a);
        }
        ripple_.update(ctx, dt, wx, wz);
        const Falcor::float2 wc = ripple_.worldCorner();
        tracer_.ripple = Falcor::float4(wc.x, wc.y, RippleSim::kCell, float(RippleSim::kN));
        tracer_.rippleTex = ripple_.result();
    }
    // THE SHORE'S SURF (user 2026-11-15: "finish the shore surf" -- TraceGround's surfWave): the waves that reach every
    // shore, from the same wind and fetch as the lake's own -- JONSWAP's fetch-limited height and peak period
    // (g Hs / U^2 = 1.6e-3 (g F / U^2)^1/2, g Tp / U = 0.286 (g F / U^2)^1/3, capped at a fully developed sea) -- and the
    // run-up up the beach about the waves' height. V2_SURF=0 turns it off (the A/B); V2_SURF_H=<m> sets the height
    tracer_.surf = Falcor::float4(0.0f);
    if (tracer_.smoothWater.x > 0.5f) {
        static const bool kSurfOff = std::getenv("V2_SURF") && std::atoi(std::getenv("V2_SURF")) == 0;
        static const float kSurfH = std::getenv("V2_SURF_H") ? float(std::atof(std::getenv("V2_SURF_H"))) : -1.0f;
        static const float kFetchEnvS = std::getenv("V2_WATER_FETCH") ? float(std::atof(std::getenv("V2_WATER_FETCH"))) : 15000.0f;
        const float kFetchS = opt_.newWater && !std::getenv("V2_WATER_FETCH") ? kNewWaterFetchM : kFetchEnvS;   // (the new water's)
        static const float kWindMinS = std::getenv("V2_WW_WIND_MIN") ? float(std::atof(std::getenv("V2_WW_WIND_MIN"))) : 10.0f;
        if (!kSurfOff) {
            const float U = std::max(waterMode_ == 2 ? std::max(kWindMinS, ocean_.windSpeed() * 1.6f) : ocean_.windSpeed(), 1.0f);
            const float g = 9.81f, gF = g * kFetchS / (U * U);
            const float Hs = std::min(1.6e-3f * std::sqrt(gF), 0.243f) * U * U / g;
            const float Tp = std::min(0.286f * std::cbrt(gF), 8.13f) * U / g;
            // (half the lake's significant height: the swell that outruns the chop to the shore -- 0.8 x was a 0.5 m surf
            //  on a 400 m arm, the first shot all foam)
            const float H0 = kSurfH >= 0.0f ? kSurfH : 0.45f * Hs;
            tracer_.surf = Falcor::float4(1.0f, H0, std::max(Tp, 1.2f), 0.15f + 1.1f * H0);
        }
    }
    // WATER v3 (render/oceanfft.h, render/watergrid.h): the ocean, then every
    // level's columns from it -- before the trace reads them
    else if (ocean_.available() && grid_.available() && (tracer_.waterFlags & kWFOcean) != 0u) {
        FALCOR_PROFILE(ctx, "ocean");
        ocean_.setFetch(0.0f);   // the open sea
        ocean_.update(ctx, dt);
        grid_.follow(world_.terrain, pos_.x, pos_.z, ctx, pos_.y);
        grid_.update(ctx, ocean_, tracer_.waterWaveGain, opt_.r.swampWaterX, opt_.r.tropicsWaterX, dt);
    } else if (grid_.available()) {
        // THE SURF IS OFF, BUT THE SHORE FOAM STILL NEEDS LEVEL 0'S MAP -- see
        // WaterGrid::measure (the bank distances) and TraceWater's foamOnAt
        grid_.follow(world_.terrain, pos_.x, pos_.z, ctx, pos_.y, 1);
    }
    // THE LAKE AS REAL WATER (render/watersim.h): the square follows the
    // player; a stride through the water pushes it aside; then the step
    if (sim_.available()) {
        FALCOR_PROFILE(ctx, "watersim");
        sim_.follow(world_.terrain, pos_.x, pos_.z, ctx);
        // WADING: the feet are under the still surface and moving -- the
        // faster, the bigger the wake. kEyeM up from the soles.
        static Vec3 lastPos = pos_;
        const float stepDt = std::max(1e-3f, dt);
        const float vx = (pos_.x - lastPos.x) / stepDt, vz = (pos_.z - lastPos.z) / stepDt;
        lastPos = pos_;
        const float speed = std::sqrt(vx * vx + vz * vz);
        const float feet = pos_.y - 1.62f;
        if (speed > 0.3f && speed < 15.0f && sim_.restDepthAt(pos_.x, pos_.z) > 0.05f &&
            feet < sim_.restSurfaceAt(pos_.x, pos_.z))
            sim_.push(pos_.x, pos_.z, 0.35f, std::min(0.04f, 0.012f * speed));
        sim_.step(ctx, stepDt, pos_.x, pos_.z, &waves_);
    }

    if (useDlss || useFsr) {
        // ONE FRAME'S WORTH OF SAMPLES, AND NO FILM. The reconstruction IS
        // the history, so accumulating underneath it would be two temporal
        // filters fighting: the film would hand DLSS an image whose age
        // varies with how long you stood still, while the motion vectors
        // beside it describe this frame only.
        //
        // spf still means what it says -- the samples land in the
        // accumulator and their mean is what gets handed over -- so raising
        // it lowers the input noise rather than the output lag.
        cfg.maxAccum = 0u;
        tracer_.resetAccumulation();
        {
            FALCOR_PROFILE(ctx, "trace");
            world_.flushFlyerInstancesNow();   // (anything published since the refit -- see World::flushFlyerInstances)
            for (int i = 0; i < spf; ++i) tracer_.renderSample(ctx, gcam, cfg);
        }
        {
            FALCOR_PROFILE(ctx, "reconstruct");
            reconstructed = useFsr ? tracer_.reconstruct(ctx, fsr_, wallDt * 1000.0f) : tracer_.reconstruct(ctx, dlss_);
        }
    } else {
        // Constant grain: start from nothing EVERY frame, not just when the
        // camera moves. Moving already did this -- it is what made a walking
        // frame noisy -- so doing it always is what makes the two identical.
        if (opt_.constantGrain) tracer_.resetAccumulation();
        FALCOR_PROFILE(ctx, "trace");
        world_.flushFlyerInstancesNow();   // (anything published since the refit -- see World::flushFlyerInstances)
        for (int i = 0; i < spf; ++i) tracer_.renderSample(ctx, gcam, cfg);
    }
    {
        FALCOR_PROFILE(ctx, "tonemap");
        // -- the fog volume, under a scope of its OWN ---------------------
        //
        // It used to sit unlabelled inside "tonemap", which made its cost
        // read as tone mapping in every profile ever taken of this engine.
        // That was survivable when it was two dispatches over a 160x90x64
        // froxel grid; it is not now. The injection pass fires TWO RAYS PER
        // CELL over two 128x48x128 cascades -- about 3.1 million rays a
        // frame, in the same order as the camera paths themselves.
        //
        // NOTE WHAT THIS SCOPE STILL DOES NOT CATCH: the fog MARCH runs
        // inside the tracer's own shader, so it is counted under "trace".
        // The fog therefore costs time in two scopes and owns neither
        // outright, which is worth remembering before reading a number here
        // as the price of the fog.
        //
        // RUNS AFTER THE TRACE, DELIBERATELY. The trace above samples LAST
        // frame's volume -- a one-frame lag that a world-anchored volume can
        // afford, because a cell describes the same air whichever frame you
        // ask. (The froxel version could not: its cells were rebuilt from
        // the camera every frame, which is why the comment that used to sit
        // here claimed the fog was lit first. It was not, and with the grid
        // gone the claim is not even the right thing to want.)
        {
            FALCOR_PROFILE(ctx, "fog");
            tracer_.renderVolFog(ctx, gcam, opt_.r.fogDensity, opt_.r.fogHeight, moving_);
        }
        // dt, and it is the SHOT clock rather than the wall clock when one
        // is running -- the same dt the player and the day cycle step by.
        // An adaptation driven by wall time inside a --shot-walk sequence
        // would settle at a rate that depended on how fast the machine
        // happened to render, which is exactly what those flags exist to
        // take out of the picture.
#if V2_HAS_NRCSDK
        // -- ...and NVIDIA'S closes here ------------------------------------
        //
        // QueryAndTrain runs the network over the records the tracer wrote:
        // it predicts radiance at the query points, propagates it back along
        // the stored paths, and fits the network to the result. Resolve then
        // folds the predictions into the image, since none of that can happen
        // inline in the path loop.
        //
        // EndFrame goes LAST and takes the queue rather than the command list,
        // because it is the submission it waits on, not the recording.
        //
        // AND ALL OF IT RUNS BEFORE tracer_.resolve, which is v2's tone map.
        // That pass READS color_; a cache resolve that writes color_ after it
        // has run is writing into a texture nothing will read again before the
        // next trace overwrites it from the accumulator. It cost an afternoon:
        // every SDK debug view -- DirectCacheView, QueryIndex, the lot --
        // came out pixel-identical to the plain render, which reads exactly
        // like a cache that has learnt nothing.
        if (nrcSdk_.configured() && nrcSdk_.enabled) {
            nrcSdk_.queryAndTrain(ctx);
            // v2's OWN resolve, not the library's: the built-in one adds into
            // the output texture, and v2's output texture is a running mean.
            // See the note at the top of NrcSdkResolve.cs.slang.
            if ((opt_.nrcSdkDebug > 0 && opt_.nrcSdkDebug != 99) || opt_.nrcSdkBuiltin)
                nrcSdk_.resolve(ctx, tracer_.color().get());
            else
                tracer_.runNrcSdkResolve(ctx);
            // Printed occasionally: a loss that never moves off zero means the
            // library is receiving no training records at all, which looks
            // exactly like a cache that is working badly.
            if ((nrcSdkLogTick_++ % 120u) == 0u)
            {
                uint32_t nq = 0, nt = 0;
                nrcSdk_.readCounters(nq, nt);
                std::printf("  nrc recs query %-8u training %-8u loss %.6f\n",
                            nq, nt, nrcSdk_.trainingLoss());
            }

            // -- SUBMIT, AND ONLY THEN END THE FRAME ---------------------
            //
            // EndFrame takes the command QUEUE, not the command list, and the
            // guide is explicit that it goes after the list has been
            // submitted: it is what the library waits on to know its own work
            // has run. Falcor owns submission and does it when onFrameRender
            // returns, so left alone this called EndFrame on a queue that had
            // never been given the frame's work -- and the symptom was not an
            // error but a training loss of exactly zero, for ever.
            //
            // ddgi.h already flushes mid-frame for the same reason: an SDK
            // that reaches past the abstraction needs the abstraction to have
            // caught up first. false, not true -- the queue has to have the
            // work, but nothing here needs to block on it finishing.
            ctx->submit(false);
            nrcSdk_.endFrame();
        }
#endif

        {
            FALCOR_PROFILE(ctx, "resolve");
            tracer_.resolve(ctx, cfg, reconstructed, dt);
        }

        // -- teach the cache what this frame found -----------------------
        //
        // AFTER the trace, because the records it fits were written by it,
        // and before the next one, so nothing accumulates across frames.
        //
        // The count is CALCULATED, not read back. The tracer selects one
        // pixel in trainEvery, so the host already knows how many records
        // exist; asking the GPU would mean a stall to learn a number that
        // was never in doubt.
        if (nrc_.shouldTrain()) {
            FALCOR_PROFILE(ctx, "nrc");
            const uint32_t traced = uint32_t(tracer_.width()) * uint32_t(tracer_.height());
            const uint32_t n = traced / uint32_t(maxi(1, nrc_.trainEvery));
            const Vec3 sd = world_.sky.sunDir();
            nrc_.trainBatch(ctx, mini(n, kNrcMaxSamples),
                            Falcor::float3(sd.x, sd.y, sd.z));
        }
    }


    // Guarded because a background instance may have nothing on screen to
    // blit to: it goes on tracing at the size it was asked for, and simply
    // does not present.
    //
    // THE SOURCE RECTANGLE is the part of the display texture the tone map
    // actually filled, which is not always all of it: the texture is
    // allocated at the produced size, and a frame that asked for
    // reconstruction and did not get it tone maps the smaller TRACED image
    // into that same surface. Blitting the whole thing would stretch the
    // fallback frame with a band of stale pixels down two of its edges.
    // -- everything DLSS-G needs, in the order it needs it ---------------
    //
    // THIS IS THE HALF THAT WAS MISSING. v2 asked for frame generation and
    // set the Reflex markers, and stopped there -- so DLSS-G was switched on
    // with no depth, no motion vectors and no matrices, and had nothing to
    // interpolate between. It reported itself available the whole time.
    segEnd(kSegRecord);
    sl_.markRenderSubmitStart();
    // ...OR ASKED FOR: the settings dropdown can turn it on from Off, and
    // the block below is where that request is applied (see slFgAsked_).
    if (sl_.frameGeneration() != FrameGen::Off ||
        (opt_.frameGen != FrameGen::Off && sl_.hasFrameGeneration())) {
        const Falcor::uint2 renderDim{uint32_t(tracer_.width()), uint32_t(tracer_.height())};
        const Falcor::uint2 outDim{uint32_t(tracer_.displayWidth()),
                                   uint32_t(tracer_.displayHeight())};
        // (THE BENCH'S WORDS: their motion and depth set to the bench's, so the generated frames carry them -- 2026-12-07)
        benchLabelMotionPatch(ctx, tracer_.guideMotion().get(), tracer_.guideDepth().get(), gcam, uint32_t(tracer_.activeWidth()),
                              uint32_t(tracer_.activeHeight()), float(tracer_.displayWidth()), float(tracer_.displayHeight()), yFont_,
                              menuOpen_ || craftOpen_);
        // Tag first: it records the motion-vector extent the constants are
        // then scaled against.
        sl_.tagResources(ctx, tracer_.display().get(), tracer_.guideDepth().get(),
                         tracer_.guideMotion().get(), renderDim, outDim,
                         Falcor::uint2{uint32_t(tracer_.activeWidth()), uint32_t(tracer_.activeHeight())});
        // SAME SIGN FLIP AS RAY RECONSTRUCTION. DLSS defines jitter the way
        // a rasteriser applies it; this tracer builds the ray for
        // pixel + jitter, which moves the image the other way. Getting it
        // wrong does not look broken -- it just never quite resolves.
        const Vec2 j = tracer_.lastJitter();
        sl_.setFrameConstants(&gcam.pos.x, &gcam.u.x, &gcam.v.x, &gcam.w.x, gcam.halfW,
                              gcam.halfH, -j.x, -j.y, slReset_);

        // RE-DECLARED ONLY WHEN THE SIZE CHANGES. Streamline warns
        // "Repeated slDLSSGSetOptions() call for the frame N -- a redundant
        // call or a race condition with Present()", and it means it: this
        // call races the present thread, so issuing it every frame is not
        // merely wasteful.
        //
        // ...OR WHEN THE PLAYER PICKS ANOTHER MODE in the settings. Applied
        // here, on the frame, rather than from the dropdown: this is the
        // point in the frame the call was already known to be safe at.
        // slFgAsked_ records the REQUEST, not the result, so a mode the
        // driver refuses is asked for once and not every frame.
        // ...OR WHEN THE WINDOW COMES BACK TO THE FRONT (user 2026-10-06: "when I
        // exit the game with 1 esc, then come back, my frames drop"). In the
        // background DLSS-G presents only the rendered frames (game.log: "NOT in
        // front ... presenting 1 of a possible 2") and, left alone, took 10-25 s
        // to generate again after the window returned. Re-declared on the
        // return, with the history reset, it is asked to start again at once.
        bool refocused = false;
        {
            static bool slWasFront = true;
            HWND hwF = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
            const bool frontF = !hwF || ::GetForegroundWindow() == hwF;
            refocused = frontF && !slWasFront;
            slWasFront = frontF;
            if (refocused) {
                slReset_ = true;
                std::printf("fg: the window is back in front -- frame generation re-declared\n");
                std::fflush(stdout);
            }
        }
        // ...NEVER MORE THAN THE CARD CAN (user 2026-10-20: "dont let the player select 4x/6x frame generation if they
        // only have a 4000 series card"): a saved or --fg multiplier past DLSS-G's own maximum comes down to the most
        // the card does -- so the [Y] row, which offers only those, shows what is really running
        // ...BUT THE SETTING ITSELF IS NOT LOWERED (user 2026-11-07: "when I opened up the exe, it had me on 2x frame gen
        // when it should have been on 3x"): on an RTX 40 the MFG Unlock (ReShade) only lifts DLSS-G's maximum past 1
        // once it is resident -- "after first Present", ~1.5 min into that run (ReShade.log) -- and this clamp, run on
        // the first frames, wrote 2x over the 3x default for good. Now only what is ASKED of DLSS-G this frame is
        // clamped; when the maximum rises, the 3x goes through by itself (slFgAsked_ changes -> re-declared below).
        // (frame generation was switched off under the video editor and [M]'s map for an hour, 2026-10-25, for a blurry
        //  playback -- "the playback is still blurry so frame generation still isnt the problem. you can bring that back")
        // (...and OFF under the web panel, user 2026-10-31: "so much delay in input on the web" -- generation holds every
        //  frame back one to interpolate: lag a page cannot use)
        // (off under the editor too: with the world frozen its motion vectors are a stale frame's, and frame generation
        //  would smear the take being played by them -- and the editor alone runs far past the display's rate)
        // (...and OFF WHILE THE GAME DRAWS THE MENU POINTER, user 2026-11-19: "the game seems to lag harder when Im in the ui
        //  screen" -- the ring at the mouse is drawn into the frame since Falcor patch 18 (onAfterGuiRender), so generation
        //  held it back a frame and interpolated it: a pointer that trailed the hand. Off there, as under the web panel; back
        //  to the setting the moment the pointer goes)
        // (...and OFF WHILE THE /help LIST IS UP, user 2026-11-19: "when scrolling down the list of /help the text glitches
        //  out" -- generation guesses the frames between from the whole picture, the UI in it, and text scrolling by was
        //  guessed into smears; back on the moment the list shuts -- ui/app_hud.cpp)
        const bool menuPointer = (gMenuCross.load() && v2SoftPointerOn()) || (consoleOpen_ && v2HelpIsOpen());
        FrameGen fgWant = (webOpen_ || menuPointer || (videoEdit_.isOpen() && !std::getenv("V2_EDIT_LIVE"))) ? FrameGen::Off
                                                                                                             : opt_.frameGen;
        // ...AND AT MOST 2x IN A PLANE (user 2026-11-14: "theres still floating debree in the sky. it looks like foilage"):
        // the specks were smears of the trees below dragged into the sky -- at ~250 m/s the woods cross the screen in a
        // second, and 6x generation made five frames of guesses for each real one there (a headless frame, which has no
        // generated frames, showed a clean sky). Back to the setting as soon as you are out of it
        // ...TAKEN OFF (user 2026-11-15: "when flying in a jet the games fps gets dropped alot" -> asked which, with the
        // debris named as the price: "Full 6x always"): the cap took the shown rate from ~120 to ~50 in the jet, the real
        // one ~30 either way. The setting's own multiplier in a plane again. V2_PLANE_FG_CAP=<extra frames> brings a cap
        // back (1: the 2x it was)
        static const int kPlaneFgCap = std::getenv("V2_PLANE_FG_CAP") ? std::max(0, std::atoi(std::getenv("V2_PLANE_FG_CAP"))) : 0;
        if (kPlaneFgCap > 0 && car_.on && car_.shown && carSpec_.plane() && frameGenExtraFrames(fgWant) > kPlaneFgCap)
            fgWant = frameGenForExtraFrames(kPlaneFgCap);
        {
            const int mx = sl_.maxGeneratedFrames();
            if (mx >= 1 && frameGenExtraFrames(fgWant) > mx) fgWant = frameGenForExtraFrames(mx);
        }
        if (refocused || slFgDim_.x != renderDim.x || slFgDim_.y != renderDim.y ||
            slFgOut_.x != outDim.x || slFgOut_.y != outDim.y ||
            slFgAsked_ != fgWant) {
            slFgDim_ = renderDim;
            slFgOut_ = outDim;
            slFgAsked_ = fgWant;
            // (Reflex is NOT switched on with it: the user asked for 2x with
            // Reflex off, 2026-10-04 -- the two are independent settings.)
            sl_.setFrameGeneration(fgWant, renderDim, outDim);
        }
        // THE FRAME CAP -- see Options::fpsCap: frames SHOWN a second. Reflex's
        // limiter already counts SHOWN frames while DLSS-G runs -- the first cut
        // multiplied by the generation factor and a 90 cap showed 45 (the user's
        // game.log: "rendered 23/s, shown 45/s", 2026-10-06) -- so the period
        // is simply 1/cap. Set here, where the generation mode is settled.
        {
            const uint32_t us = opt_.fpsCap > 0 ? uint32_t(1.0e6 / double(opt_.fpsCap)) : 0u;
            sl_.setFrameLimitUs(us);
        }
        slReset_ = false;
    } else if (fsrfg::ready()) {
        // -- AMD FRAME GENERATION instead (render/fsr.h, fsrfg): the same depth, motion, jitter sign and camera ----
        // DLSS-G is given above; AMD's swap chain generates the in-between frame when this frame is presented.
        // AMD's generation makes ONE frame between two -- a saved 3x/4x shows (and runs) as 2x, as DLSS-G clamps above
        if (opt_.frameGen != FrameGen::Off && opt_.frameGen != FrameGen::On2x) opt_.frameGen = FrameGen::On2x;
        fsrfg::Frame ff;
        ff.depth = tracer_.guideDepth().get();
        ff.motion = tracer_.guideMotion().get();
        ff.renderSize = Falcor::uint2{uint32_t(tracer_.activeWidth()), uint32_t(tracer_.activeHeight())};
        const Vec2 j = tracer_.lastJitter();
        ff.jitterX = -j.x;
        ff.jitterY = -j.y;
        ff.frameMs = wallDt * 1000.0f;
        ff.fovY = 2.0f * std::atan(gcam.halfH);
        ff.reset = slReset_;
        // (off under the web panel for the same reason DLSS-G is: a held-back frame is lag a page cannot use)
        ff.enabled = opt_.frameGen != FrameGen::Off && !webOpen_;
        const float *vecs[4] = {&gcam.pos.x, &gcam.v.x, &gcam.u.x, &gcam.w.x};
        float *dst[4] = {ff.camPos, ff.camUp, ff.camRight, ff.camFwd};
        for (int k = 0; k < 4; ++k)
            for (int a = 0; a < 3; ++a) dst[k][a] = vecs[k][a];
        fsrfg::frame(ctx, ff);
        slReset_ = false;
    }

    // REFLEX 2 FRAME WARP, DEV TEST ONLY (2026-12-16, user: "update streamline and check frame warp" -> "Build the
    // test"): the HUD-less frame re-projected by NVIDIA's warp before it is shown and the HUD goes on top. Never in
    // the players' build -- its DLL and app id are not ours to ship (render/framewarp.h).
    // THE TARGET IS THE LATEST MOUSE (user 2026-12-16: "Use latest mouse input"): the cursor's movement since this
    // frame's look was taken (peekMouseLook -- not consumed; the next frame takes it as usual), read here, as late as
    // the CPU side of the frame gets. V2_FRAMEWARP_YAW adds a fixed turn on top, for a checkable headless shot.
    Falcor::Texture *shown = tracer_.display().get();
    if (framewarpWanted() && framewarpOn() && !opt_.playerBuild && target->getWidth() > 0 && target->getHeight() > 0) {
        FALCOR_PROFILE(ctx, "framewarp");
        FwCam rc{};
        const float *src[4] = {&gcam.pos.x, &gcam.u.x, &gcam.v.x, &gcam.w.x};
        float *dst[4] = {rc.pos, rc.right, rc.up, rc.fwd};
        for (int k = 0; k < 4; ++k)
            for (int a = 0; a < 3; ++a) dst[k][a] = src[k][a];
        rc.halfW = gcam.halfW, rc.halfH = gcam.halfH;
        static const float kFwYaw = [] { const char *e = std::getenv("V2_FRAMEWARP_YAW"); return e ? float(std::atof(e)) : 0.0f; }();
        float lateYaw = 0.0f, latePitch = 0.0f;
        peekMouseLook(&lateYaw, &latePitch);
        if (Falcor::Texture *w = framewarpApply(ctx, getDevice(), tracer_.display().get(), uint32_t(tracer_.displayWidth()),
                                                uint32_t(tracer_.displayHeight()), tracer_.guideDepth().get(),
                                                uint32_t(tracer_.activeWidth()), uint32_t(tracer_.activeHeight()), rc,
                                                framewarpLooked(rc, kFwYaw + lateYaw, latePitch))) {
            shown = w;
            framewarpNoteLook(lateYaw, latePitch);
        }
    }

    if (target->getWidth() > 0 && target->getHeight() > 0) {
        FALCOR_PROFILE(ctx, "blit+hud");
        ctx->blit(shown->getSRV(), target->getRenderTargetView(0),
                  Falcor::uint4(0, 0, uint32_t(tracer_.displayWidth()),
                                uint32_t(tracer_.displayHeight())));
        // [6]: the frame exactly as it is being shown, before the crosshair
        // and the interface go on top -- see Tracer::captureDisplay.
        if (screenshotAsk_) {
            tracer_.captureDisplay(ctx);
            screenshotAsk_ = false;
            screenshotWait_ = 2;   // read it back two frames on, once the copy has run
        }
        // NOT IN CINEMA -- "all ui dissapears". The game-over curtain stays:
        // it is not interface, it is the game saying you died.
        // THE WEB WINDOW IN THE FRAME, behind what stands nearer (drawWebRec onScreen -- the hand, a tree): ImGui drew it
        // over everything before (user 2026-11-19: "the internet window covers the hand even when far away")
        if (webOpen_ && webTex_ && webCamOk_) drawWebRec(ctx, target, true);
        if (!cinema_) {
            drawCrosshair(ctx, target);
            // THE COMPASS ABOVE THE COORDS, its ticks and letters INVERTING what is under them as the ring does (user
            // 2026-11-22: "can you make the font match the circle color? dynamic") -- the N stays red, ImGui's (app_gui)
            drawCompassPass(getDevice().get(), ctx, target.get(), yaw_, noticeUi_, yBigFont_ ? yBigFont_ : yFont_,
                            showCoords_ && !quitting_ && !recorder_.recording());
            // AFTER the crosshair, because a dying player should not be
            // squinting past a mark, and the curtain is meant to cover it.
            drawVitals(ctx, target);
        }
        drawGameOver(ctx, target);
    }
    segEnd(kSegPresent);

    // -- the recorder ----------------------------------------------------
    //
    // FROM THE DISPLAY TEXTURE, NOT FROM THE WINDOW, and that is what keeps
    // the interface out of the recording. Everything drawn after this point
    // -- the crosshair, the fps readout, the settings panel, the REC badge
    // itself -- goes into `target`, which the recorder never reads. The
    // WebGPU game solved the same problem by making its banner a DOM
    // element; here the clean feed already exists and is simply the one
    // that gets recorded.
    //
    // It is also the tone-mapped frame at the PRODUCED resolution, so a
    // take is unaffected by the window being resized or by the blit.
    {
        const double nowSec = std::chrono::duration<double>(now.time_since_epoch()).count();
        // ...EXCEPT THE VITALS (user 2026-10-20: "display the yellow and red pixel ui on the screen when recording. it
        // currently is not"): the hurt/hunger rims are the game, not interface, so a take carries them -- the clean
        // frame copied into recFeed_ and the rims drawn on that copy (display_ itself stays clean: DLSS-G reads it)
        Falcor::ref<Texture> recSrc = tracer_.display();
        const int recW = tracer_.displayWidth(), recH = tracer_.displayHeight();
        // ...AND THE WEB WINDOW (user 2026-10-31: "when in recording make sure you also record youtube and the web"):
        // drawn with ImGui after this frame, so onto the same copy here (drawWebRec)
        const bool recVitals = !cinema_ && !menuOpen_ && (vitals_.redLevel() > 0 || vitals_.goldLevel() > 0);
        const bool recWeb = webOpen_ && webTex_ && webCamOk_;
        if ((recorder_.recording() || streamer_.wanted()) && recW > 0 && recH > 0 && (recVitals || recWeb)) {
            if (!recFeed_ || int(recFeed_->getWidth()) != recW || int(recFeed_->getHeight()) != recH) {
                recFeed_ = getDevice()->createTexture2D(uint32_t(recW), uint32_t(recH), Falcor::ResourceFormat::RGBA16Float,
                                                        1, 1, nullptr,
                                                        Falcor::ResourceBindFlags::ShaderResource |
                                                            Falcor::ResourceBindFlags::RenderTarget);
                recFeed_->setName("v2::recFeed");
                recFeedFbo_ = Fbo::create(getDevice(), {recFeed_});
            }
            ctx->blit(tracer_.display()->getSRV(), recFeedFbo_->getRenderTargetView(0),
                      Falcor::uint4(0, 0, uint32_t(recW), uint32_t(recH)));
            if (recVitals) drawVitals(ctx, recFeedFbo_);
            if (recWeb) drawWebRec(ctx, recFeedFbo_);
            recSrc = recFeed_;
        }
        // (vr.bat's loop take -- vrLoopSec: every rendered frame its own slot, on the loop's fixed step, whatever the GPU's pace)
        // ...AND A CINEMATIC TAKE (V2_REC_LOCKSTEP=1, 2026-11-15 -- the website footage): the same lock-step for a
        // --cam-path take, so a 4K frame that takes 80 ms is still exactly one 1/60 s slot -- pair it with --shot-dt
        // 1/recFps (and a --shot path) so the sim steps the same 1/60 s and nothing in the take judders or is held.
        static const bool recLock = std::getenv("V2_REC_LOCKSTEP") != nullptr;
        const bool lockstep = vrLoopSec() > 0.0 || recLock;
        // THE LOADING BAR'S TAKE, LOGGED (V2_APPLE_BAR_LOG=path -- ui/applebar.h): one line a recorded frame of a lock-step take,
        // its index in the take, the take's clock, the camera (pos, right u, up v, forward w, half width, half height of the
        // traced picture at 1 m) and the ten voxels (model, 3x3, origin), for tools/loadbar_composite.py
        if (lockstep && recorder_.recording()) {
            static FILE *barLog = [] {
                const char *p = std::getenv("V2_APPLE_BAR_LOG");
                FILE *f = nullptr;
                if (p && *p) fopen_s(&f, p, "w");
                return f;
            }();
            if (barLog) {
                if (gAppleBarRecT0 < 0.0f && gAppleBarT >= 0.0f) gAppleBarRecT0 = gAppleBarT;
                std::fprintf(barLog, "%lld %.5f  %.6f %.6f %.6f  %.6f %.6f %.6f  %.6f %.6f %.6f  %.6f %.6f %.6f  %.7f %.7f",
                             (long long)vrLoopRecN_, double(gAppleBarT), double(gcam.pos.x), double(gcam.pos.y), double(gcam.pos.z),
                             double(gcam.u.x), double(gcam.u.y), double(gcam.u.z), double(gcam.v.x), double(gcam.v.y), double(gcam.v.z),
                             double(gcam.w.x), double(gcam.w.y), double(gcam.w.z), double(gcam.halfW), double(gcam.halfH));
                for (int i = 0; i < kAppleBarN; ++i) {
                    const AppleBarPose &p = gAppleBarPose[i];
                    std::fprintf(barLog, "  %d", p.model);
                    for (int k = 0; k < 9; ++k) std::fprintf(barLog, " %.6f", double(p.m[k]));
                    std::fprintf(barLog, " %.6f %.6f %.6f", double(p.t[0]), double(p.t[1]), double(p.t[2]));
                }
                std::fprintf(barLog, "\n");
                std::fflush(barLog);
            }
        }
        const double recNow = lockstep && recorder_.recording()
                                  ? vrLoopRecT0_ + (double(vrLoopRecN_++) + 0.5) / double(std::max(1, opt_.recFps))
                                  : nowSec;
        recorder_.neverDrop = lockstep;
        recorder_.tick(ctx, recSrc, recW, recH, recNow);
        // THE LIVE STREAM (platform/streamer.h): the same clean frame, live on voxelbit.net -- started here, on the first
        // frame with a picture, every launch that has a key (user 2026-11-02: "the game should go live everytime I open it")
        if (!streamTried_ && !streamOff_ && recW > 0 && recH > 0 && streamAllowed()) {
            streamTried_ = true;
            vb::Streamer::Config sc;
            // the window itself, frame generation's frames and all (user 2026-11-02: "yes do ffmpeg on your PC")
            sc.hwnd = getWindow() ? uint64_t(reinterpret_cast<uintptr_t>(getWindow()->getApiHandle())) : 0;
            sc.capture = streamCapture_;
            if (vb::Streamer::loadConfig(sc, streamWhy_)) {
                streamWhy_.clear();
                streamer_.start(sc, recW, recH, nowSec);
            } else {
                std::printf("v2: not streaming -- %s\n", streamWhy_.c_str());
            }
        }
        streamer_.tick(ctx, recSrc, recW, recH, nowSec);
        vb::Take take;
        if (recorder_.poll(take)) onTakeSaved(take, nowSec);
        // The editor decodes, plays and exports here, on the render
        // thread, where the context is -- and releases the textures a
        // closed panel left behind (see VideoEditor::close).
        videoEdit_.tick(ctx, nowSec);
        tickEditArgs();
    }

    // -- the scripted take ------------------------------------------------
    //
    // STOPPED ON THE RECORDER'S OWN CLOCK, not on a frame count and not on
    // the wall clock. elapsed() is the slot clock, so "--rec 5" is five
    // seconds of VIDEO however many frames the engine managed to render
    // underneath it -- which is the only definition that makes two runs on
    // two machines comparable.
    if (opt_.recSeconds > 0.0f) {
        static const double recT0 = nowSeconds();
        if (!recStarted_ && tracer_.displayWidth() > 0 && nowSeconds() - recT0 >= double(opt_.recAfter)) {
            recStarted_ = true;
            toggleRecording();
        } else if (recorder_.recording() &&
                   recorder_.elapsed() >= double(opt_.recSeconds)) {
            recorder_.stop();
        } else if (recStarted_ && !recorder_.busy() && !recorder_.recording()) {
            askShutdown(0);
            return;
        }
    }

    moving_ = false;  // cleared only once the frame it applied to is drawn
    drainInfoQueue();
    segEnd(kSegTail);
    if (rebaseSaid_) {   // (a re-base's frame, by its segments -- see tickClip)
        rebaseSaid_ = false;
        std::printf("clip: the re-base's frame --");
        for (int k = 0; k < int(kSegCount); ++k)
            if (segFrame_[k] >= 1.0) std::printf("  %s %.1f", kSegName[k], segFrame_[k]);
        std::printf(" ms%c", 10);
        std::fflush(stdout);
    }
    ++segFrames_;
#if V2_LIVE
    // -- THE SLOW-FRAME LOG -- see platform/livereload.h ------------------
    {
        // The GPU's passes, for the line below, come from Falcor's profiler --
        // and only when it is ON, which is [P] (OFF by default: Falcor draws
        // its window whenever it is enabled -- user 2026-10-04: "take the
        // profiler off my screen"). NEVER switch it on from here: turning it
        // on mid-frame crashed the live build on its first slow frame
        // (2026-10-04) -- SampleApp's frame event had begun with it off, so
        // its endEvent found no "/" in the current event name and
        // std::string::erase threw out_of_range -> abort (0xC0000409 in
        // ucrtbase, no crash report).
        const World::Profile wp = world_.profile();
        double cpu = 0.0;
        for (int s = 0; s < int(kSegCount); ++s) cpu += segFrame_[s];
        const double wallMs = double(wallDt) * 1000.0;
        if ((wallMs > 25.0 || cpu - segFrame_[kSegPre] > 20.0) && v2::gSlowPrinted < 400) {
            ++v2::gSlowPrinted;
            std::printf("slow  t %.1f s  period %.1f ms  cpu %.1f |", simMs_ * 0.001, wallMs, cpu);
            for (int s = 0; s < int(kSegCount); ++s)
                if (segFrame_[s] >= 1.5) std::printf("  %s %.1f", kSegName[s], segFrame_[s]);
            std::printf(" | life %.1f phys %.1f debris %.1f | blas %.1f tlas %.1f drain %.1f | particles %d lights %zu",
                        hLife_, hPhys_, hDebris_, wp.blasMs - v2::gSlowBlas, wp.tlasMs - v2::gSlowTlas,
                        wp.drainMs - v2::gSlowDrain, particles_.live(), tracer_.bulbs.size());
            if (Falcor::Profiler *pr = getDevice()->getProfiler(); pr && pr->isEnabled()) {
                std::printf(" | gpu");
                for (const auto &ev : pr->getEvents())
                    if (ev && ev->getGpuTime() >= 2.0f) {
                        const std::string &nm = ev->getName();
                        const size_t sl = nm.find_last_of('/');
                        std::printf(" %s %.1f", sl == std::string::npos ? nm.c_str() : nm.c_str() + sl + 1,
                                    double(ev->getGpuTime()));
                    }
            }
            std::printf("%c", 10);
            std::fflush(stdout);
        }
        v2::gSlowBlas = wp.blasMs, v2::gSlowTlas = wp.tlasMs, v2::gSlowDrain = wp.drainMs;
    }
#endif

    // -- the scripted capture, if one was asked for -----------------------
    // --profile shares the frame counter, so a run can be measured with or
    // without a png falling out of it.
    // -- ...AND THE FRAME IS BOOKED (see HitchFrame) -------------------
    // -- A LONG FRAME WHILE SOMETHING IS COMING APART, NAMED ----------
    //
    // (user 2026-09-22: "its still freezing as well before it turns into
    //  chunks", after three rounds of headless measurement found nothing
    //  freeze-sized.)
    //
    // NOTHING HEADLESS CAN SEE THIS. --fell-test measures the drain at
    // 0.84 ms a frame over 55 frames and the solver at one step, and both
    // of those are already too thin to feel -- so whatever is being
    // reported happens on the render path, which that test does not run.
    // The frame loop is the only place standing on it.
    //
    // ALWAYS ON, not behind --hitch. A player who fells a tree and feels a
    // freeze is not going to be running with a diagnostic flag, and this is
    // the one event where a frame over 30 ms has a single obvious suspect
    // list. Rate limited to six so a bad session prints six lines, not six
    // hundred, and gated on shatterBusy so an ordinary streaming hitch --
    // which is a different problem with its own instrument -- says nothing.
    const double frameMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hitchT0)
            .count();
    if (frameMs > kShatterLoudMs && world_.shatterBusy() && shatterLoudLeft_ > 0) {
        --shatterLoudLeft_;
        const World::Profile lp = world_.profile();
        std::printf("v2: FRAME %.1f ms while a body was coming apart  "
                    "(stream %.1f  drain %.1f  blas %.1f  tlas %.1f  phys %.1f  life %.1f  "
                    "publish %.1f)\n",
                    frameMs, streamMs, lp.drainMs - shatterLoudWas_.drainMs,
                    lp.blasMs - shatterLoudWas_.blasMs, lp.tlasMs - shatterLoudWas_.tlasMs,
                    hPhys_, hLife_, hPub_);
        std::fflush(stdout);
    }
    shatterLoudWas_ = world_.profile();

    if (opt_.hitch) {
        const World::Profile wp = world_.profile();
        HitchFrame h;
        h.total = float(frameMs);
        h.stream = float(streamMs);
        h.blas = float(wp.blasMs - hitchWas_.blasMs);
        h.tlas = float(wp.tlasMs - hitchWas_.tlasMs);
        h.pool = float(wp.poolMs - hitchWas_.poolMs);
        h.rering = float(wp.reringMs - hitchWas_.reringMs);
        h.drain = float(wp.drainMs - hitchWas_.drainMs);
        h.take = float(wp.takeMs - hitchWas_.takeMs);
        h.cread = float(wp.compactReadMs - hitchWas_.compactReadMs);
        // Clamped: the shatter report zeroes these clocks when it prints.
        h.bAcq = float(maxf(0.0f, float(wp.bAcq - hitchWas_.bAcq)));
        h.bUpd = float(maxf(0.0f, float(wp.bUpd - hitchWas_.bUpd)));
        h.bPre = float(maxf(0.0f, float(wp.bPre - hitchWas_.bPre)));
        h.bRes = float(maxf(0.0f, float(wp.bRes - hitchWas_.bRes)));
        h.bCre = float(maxf(0.0f, float(wp.bCre - hitchWas_.bCre)));
        h.adopted = int(wp.adopted - hitchWas_.adopted);
        h.phys = float(hPhys_);
        h.life = float(hLife_);
        h.pub = float(hPub_);
        for (int s = 0; s < int(kSegCount); ++s) h.seg[s] = float(segFrame_[s]);
        for (int j = 0; j < int(kJobCount); ++j) h.job[j] = float(gFrameBudget.jobMs[size_t(j)]);   // (framebudget.h)
        if (opt_.profile)
            if (Falcor::Profiler *pr = getDevice()->getProfiler()) {
                const auto &evs = pr->getEvents();
                for (size_t i = 0; i < evs.size(); ++i) {
                    if (!evs[i]) continue;
                    const float g = evs[i]->getGpuTime();
                    if (g <= 0.5f) continue;
                    // BY NAME, NOT BY INDEX (2026-10-04 pass): the profiler's event
                    // list is not append-only, so a name cached by index went stale
                    // when the streamer's scopes appeared -- every pass after them
                    // was reported under its neighbour's name ("restir" was DLSS-RR).
                    const std::string &nm = evs[i]->getName();
                    auto it = hitchNameId_.find(nm);
                    if (it == hitchNameId_.end()) {
                        it = hitchNameId_.emplace(nm, int(hitchEvName_.size())).first;
                        hitchEvName_.push_back(nm);
                    }
                    h.gpu.push_back({it->second, g});
                }
            }
        vramNow(&h.vramUse, &h.vramBudget);
        h.bigTris = int(wp.bigTris), h.bigCx = wp.bigCx, h.bigCz = wp.bigCz, h.bigFar = wp.bigFar ? 1 : 0;
        world_.takeBiggestBuild();
        hitchWas_ = wp;
        hitch_.push_back(h);
    }
    tickFellLive(ctx, frameMs, streamMs);   // --fell-live only; see app_tests_interaction.inl
    tickEditLive(ctx);                      // V2_EDIT_LIVE only; same file
    tickCinemaTest(ctx);                    // V2_CINEMA_TEST only; ui/app_cinema.inl
    tickWheelTest();                        // V2_WHEEL_TEST only; ui/app_cinema.inl
    tickSpikeScan();                        // V2_SPIKE_SCAN only; ui/app_cinema.inl
    tickShoreProbe();                       // V2_SHORE_PROBE only; same file
    tickHuntTest();                         // V2_HUNT_TEST only; ui/app_cinema.inl
    tickCubCryTest();                       // V2_CUB_CRY_TEST only; ui/app_cinema.inl
    tickHitboxAudit();                      // V2_HITBOX_AUDIT only; ui/app_cinema.inl
    tickScreenshot(ctx);                    // the 6 key; world/app_sun.inl
    // THE SELF-TEST'S RUN (V2_DIAG_SECONDS, set by voxelbit.exe --diagnose -- platform/main.cpp): once the world is up,
    // "diag: playing"; after that many seconds of it, "diag: survived" and a clean exit. The self-test reads both from
    // game.log -- a run that never says them died first.
    if (static const double kDiag = std::getenv("V2_DIAG_SECONDS") ? std::atof(std::getenv("V2_DIAG_SECONDS")) : 0.0;
        kDiag > 0.0 && !bootLoading_ && clip_.ok) {
        static auto t0 = std::chrono::steady_clock::now();
        static int stage = 0;
        // ("playing" only after 2 s of frames -- the first round, 11-26: printed on frame 1, a run that hung on that same
        //  first frame read "died while playing")
        const double inPlay = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (stage == 0) {
            stage = 1;
            t0 = std::chrono::steady_clock::now();
        } else if (stage == 1 && inPlay >= 2.0) {
            stage = 2;
            std::printf("diag: playing (frame %llu, 2 s in)\n", (unsigned long long)frameTick_);
            std::fflush(stdout);
        } else if (stage == 2 && inPlay >= kDiag) {
            stage = 3;
            std::printf("diag: survived %.0f s of play\n", kDiag);
            std::fflush(stdout);
            askShutdown(0);
        }
    }
    // V2_CAM_BENCH=<frame> (with --profile): THE CAMERA PASS'S GPU TIME, EVERY FRAME, from that frame for V2_CAM_BENCH_N
    // (600) frames, then its median, mean, p10 and p90 printed once -- the trace-shader slimming's A/B (2026-11-23: the
    // profiler's average read at exit swung 16.4-19.3 ms for one shader, as wide as the change being measured)
    {
        static const int kBench = std::getenv("V2_CAM_BENCH") ? std::atoi(std::getenv("V2_CAM_BENCH")) : 0;
        static const int kBenchN = std::getenv("V2_CAM_BENCH_N") ? std::max(10, std::atoi(std::getenv("V2_CAM_BENCH_N"))) : 600;
        static std::vector<float> camMs, frameGpuMs;
        static Falcor::Profiler::Event *camEv = nullptr, *rootEv = nullptr;
        if (kBench > 0 && opt_.profile && shotFrames_ >= kBench && int(camMs.size()) < kBenchN)
            if (Falcor::Profiler *pr = getDevice()->getProfiler()) {
                if (!camEv)
                    for (Falcor::Profiler::Event *e : pr->getEvents()) {
                        if (!e) continue;
                        const std::string &nm = e->getName();
                        auto ends = [&nm](const char *t) {
                            const size_t n = std::strlen(t);
                            return nm.size() >= n && nm.compare(nm.size() - n, n, t) == 0;
                        };
                        if (ends("/camera")) camEv = e;
                        else if (ends("/onFrameRender")) rootEv = e;
                    }
                if (camEv) {
                    camMs.push_back(camEv->getGpuTime());
                    frameGpuMs.push_back(rootEv ? rootEv->getGpuTime() : 0.0f);
                    if (int(camMs.size()) == kBenchN) {
                        auto stats = [](std::vector<float> v, const char *what) {
                            std::sort(v.begin(), v.end());
                            double sum = 0.0;
                            for (float x : v) sum += x;
                            std::printf("cam bench: %-10s median %.3f ms  mean %.3f  p10 %.3f  p90 %.3f  (%zu frames)\n", what,
                                        double(v[v.size() / 2]), sum / double(v.size()), double(v[v.size() / 10]),
                                        double(v[v.size() * 9 / 10]), v.size());
                        };
                        stats(camMs, "camera");
                        stats(frameGpuMs, "frame gpu");
                        std::fflush(stdout);
                    }
                }
            }
    }
    if (!opt_.shotPath.empty() || opt_.profile || !opt_.shotUi.empty()) {
        ++shotFrames_;
        // V2_SHOT_SEQ=N: a TEST knob -- the N frames before the shot too, as <shot>_seqNN.png (the water's
        // frame-to-frame glitches, 2026-10-11: "do a deep debugging of the water. it is very glitchy")
        static const int kSeq = std::getenv("V2_SHOT_SEQ") ? std::atoi(std::getenv("V2_SHOT_SEQ")) : 0;
        if (kSeq > 0 && !opt_.shotPath.empty() && shotFrames_ >= opt_.shotFrame - kSeq && shotFrames_ < opt_.shotFrame) {
            std::string p = opt_.shotPath;
            const size_t dot = p.rfind('.');
            char suf[24];
            std::snprintf(suf, sizeof(suf), "_seq%02d", shotFrames_ - (opt_.shotFrame - kSeq));
            p.insert(dot == std::string::npos ? p.size() : dot, suf);
            tracer_.writePng(ctx, p);
        }
        // V2_DECK_SEQ="n,n,...": a TEST knob -- the asset deck's trees by their V2_DECK_TREE numbers, ONE LAUNCH FOR A
        // LINE-UP (user 2026-10-25: "take pngs of the new trees and shrubs ... while they are on the asset editor"): the
        // first at --shot-frame, each next one kDeckGap frames after it is put up, into V2_DECK_OUT (a printf pattern of
        // the picture's number, from V2_DECK_NUM, and the tree's name); the run ends after the last
        static const char *deckSeq = std::getenv("V2_DECK_SEQ");
        if (deckSeq && !opt_.shotPath.empty() && world_.staged()) {
            constexpr int kDeckGap = 150;
            static std::vector<int> seq;
            static size_t at = 0;
            static int due = -1;
            if (seq.empty())
                for (const char *p = deckSeq; *p;) {
                    seq.push_back(std::atoi(p));
                    while (*p && *p != ',') ++p;
                    if (*p == ',') ++p;
                }
            if (due < 0) due = opt_.shotFrame;
            if (shotFrames_ >= due && at < seq.size() && !deckTrees_.empty()) {
                const char *out = std::getenv("V2_DECK_OUT");
                std::string name = deckTrees_[size_t(deckTree_)].name;
                for (char &ch : name) if (!std::isalnum(static_cast<unsigned char>(ch))) ch = '_';
                char path[700];
                std::snprintf(path, sizeof(path), out ? out : "deck_%02d_%s.png",
                              (std::getenv("V2_DECK_NUM") ? std::atoi(std::getenv("V2_DECK_NUM")) : 1) + int(at), name.c_str());
                if (tracer_.writePng(ctx, path))
                    std::printf("v2: deck %d (%s, %.1f m) -> %s\n", deckTree_ + 1, deckTrees_[size_t(deckTree_)].name,
                                double(deckTrees_[size_t(deckTree_)].hM), path);
                std::fflush(stdout);
                if (++at < seq.size()) {
                    _putenv_s("V2_DECK_TREE", std::to_string(seq[at]).c_str());   // (stageSubject reads it)
                    stageSubject();
                    due = shotFrames_ + kDeckGap;
                } else {
                    askShutdown(0);
                }
            }
        }
        // --shot-ui does its own capture at the TOP of a frame, so it must
        // not be shut down from here before it gets there.
        else if (shotFrames_ >= opt_.shotFrame && opt_.shotUi.empty()) {
            // -- WHAT WAS STANDING THERE WHEN THE SHUTTER WENT ---------
            //
            // (user 2026-09-20, the fifth "skunks everywhere": the census
            //  says the populations are even and the player says they are
            //  not, so the untested link is the one between the two --
            //  whether what the SIM holds is what the SCREEN shows.)
            //
            // A capture is the player's own instrument and until now it
            // was the one thing with no numbers attached. This prints the
            // live roster the frame the shot is taken, with the yaw that
            // would centre each animal -- so a follow-up run at the same
            // seed and the same position, changing only --yaw, is aimed
            // at a named individual rather than swept blind. The position
            // is what makes that work: the fill is a function of where
            // the PLAYER is, so turning the camera does not move anybody.
            if (std::getenv("V2_SHOT_LIFE") != nullptr) {
                std::vector<LifeAt> who;
                critters_.livePoints(&who);
                bees_.livePoints(&who);
                flock_.livePoints(&who);
                bunnies_.livePoints(&who);
                flock2_.livePoints(&who);
                birds_.livePoints(&who);
                lake_.livePoints(&who);
                const Vec3 eye = player_.pos;
                std::printf("\n  -- live at the shutter, from (%.1f, %.1f) --\n", eye.x,
                            eye.z);
                std::printf("  %-11s %8s %6s   %s\n", "species", "away", "yaw", "at");
                for (const LifeAt &a : who) {
                    const float dx = a.p.x - eye.x, dz = a.p.z - eye.z;
                    const float d = std::sqrt(dx * dx + dz * dz);
                    if (d > 120.0f) continue;
                    // THE ENGINE'S OWN CONVENTION, COPIED FROM THE ONE
                    // PLACE THAT ALREADY COMPUTES IT -- the spawn's "facing
                    // it" line in app_spawn.inl, which is `atan2(wx, -wz)`.
                    // THE MINUS ON z IS THE WHOLE THING: yaw 0 looks down
                    // -z, not +z. Written as atan2(dx, dz) the bearing
                    // comes out reflected, which aims the camera at the
                    // mirror image of the animal -- 70 degrees off for the
                    // first one tried here -- and an empty frame reads
                    // exactly like a model that is never drawn. A bearing
                    // is only ever as good as the convention it is printed
                    // in; take it from the code that already turns.
                    const float yaw = std::atan2(dx, -dz) * 57.2957795f;
                    std::printf("  %-11s %7.1fm %6.0f   (%.0f, %.0f)\n", a.what, d, yaw,
                                a.p.x, a.p.z);
                }
                std::printf("\n");
            }
            if (!opt_.shotPath.empty() && tracer_.writePng(ctx, opt_.shotPath))
                // The SIZE is printed because a capture comes out at the
                // size the game was set to produce, not at the window's --
                // --scale is a resolution, and the resolution of a
                // reference shot is the one thing that must never have to
                // be guessed at from the file.
                std::printf("v2: wrote %s at %dx%d after %d frames (%s)\n",
                            opt_.shotPath.c_str(), tracer_.displayWidth(),
                            tracer_.displayHeight(), shotFrames_,
                            tracer_.denoising() ? "reconstructed" : "accumulated");
            else if (!opt_.shotPath.empty())
                std::fprintf(stderr, "v2: could not write %s\n", opt_.shotPath.c_str());
            if (opt_.profile) printProfile();
            if (opt_.hitch) printHitch();
            // The march writes its own picture, so it saves its own file
            // beside the traced one -- the two are the same camera and the
            // same frame, which is what makes them comparable.
            // A SCRIPTED DROP SAYS WHERE IT ENDED UP, not just where it was
            // thrown from. The toss print above is half a measurement: what
            // the floor under a dropped item is worth cannot be read off a
            // screenshot, because the grass stands taller than the gap.
            if (birds_.ready()) {
                std::printf("v2: flyer band %d slots, %d models\n",
                            world_.flyerBandSlots(), world_.flyerModelCount());
                std::printf("v2: %d songbirds perched\n", birds_.count());
                Vec3 bp;
                for (int k = 0; k < 12 && birds_.nth(k, &bp); ++k) {
                    const Vec3 to = bp - pos_;
                    const float len = maxf(0.001f, length(to));
                    // NO LINE-OF-SIGHT TEST HERE, and the one that was is
                    // worth recording as a warning. swingRay looked like
                    // the right instrument -- it marches the terrain and
                    // the solids and knows nothing about flyers -- but it
                    // is the TOOL swing, and it stops at the tool.s reach.
                    // Every bird beyond a few metres therefore came back
                    // "nothing in the way", which is not a measurement of
                    // anything. It read as twelve clear sight lines and was
                    // twelve rays that never got there.
                    std::printf("v2:   bird %d at (%.2f, %.2f, %.2f)  %.1f m  "
                                "yaw %+.1f pitch %+.1f\n",
                                k, double(bp.x), double(bp.y), double(bp.z), double(len),
                                double(atan2f(to.x, -to.z) * 180.0f / PI),
                                double(asinf(to.y / len) * 180.0f / PI));
                }
            }
            if (opt_.dropFrame >= 0) {
                float clear = 0.0f;
                Vec3 at{0, 0, 0};
                for (int i = 0; i < kDropSlots; ++i)
                    if (!drops_.clearance(i, &clear) && drops_.position(i, &at))
                        std::printf("v2: drop %d not resting -- at (%.2f, %.2f, %.2f), your feet %.2f\n", i, double(at.x),
                                    double(at.y), double(at.z), double(player_.pos.y));
                    else if (drops_.clearance(i, &clear) && drops_.position(i, &at))
                        std::printf("v2: drop %d clears %.3f m (%.1f voxels), %.2f m from you "
                                    "(reach %.1f) -- at y %.2f, your feet %.2f\n",
                                    i, double(clear), double(clear / VOXEL_M),
                                    double(sqrtf((at.x - player_.pos.x) * (at.x - player_.pos.x) +
                                                 (at.z - player_.pos.z) * (at.z - player_.pos.z))),
                                    double(kPickupM), double(at.y), double(player_.pos.y));
            }
            std::fflush(stdout);
            askShutdown(0);
        }
    }

    // WHETHER FRAME GENERATION IS ACTUALLY GENERATING, which is not the
    // same question as whether it was switched on. DLSS-G declines quietly
    // -- a resolution it dislikes, a missing tag, Reflex not running -- and
    // reports itself available throughout. framesPresented() is its own
    // count, and the only honest way to tell "on" from "on and working".
    //
    // Printed on the --stats cadence rather than per frame, because it is a
    // number to watch rather than to read.
    if (opt_.stats && opt_.frameGen != FrameGen::Off && fpsAccum_ == 0.0) {
        std::printf("  fg       %s -- %.0f rendered/s -> %.0f shown/s; %llu generated total; %s\n",
                    frameGenName(opt_.frameGen), fps_, fps_ + genFps_,
                    (unsigned long long)generatedTotal_,
                    fsrfg::ready() ? fsrfg::statusShort().c_str() : sl_.frameGenStatus().c_str());
        std::fflush(stdout);
    }

    // The frame rate the menu reports. Falcor tracks one of its own, but it
    // is smoothed over a different window and the number beside a setting
    // has to be the number that setting moved.
    // PRESENT IS NOT IN THIS FUNCTION, which is why these two are not
    // adjacent. SampleApp presents AFTER onFrameRender returns, so a
    // start/end pair written here in sequence would bracket nothing at all
    // and hand Reflex a present that took zero time -- which is worse than
    // no marker, because it is a confident wrong answer.
    //
    // So the pair straddles the boundary: end the PREVIOUS frame's present
    // at the top of this one (see newFrame above), and open this frame's
    // present here, as the last thing before returning into Falcor.
    // The present window Reflex paces against. DLSS-G inserts its generated
    // frame inside it, on the proxy swapchain.
    sl_.markRenderSubmitEnd();
    sl_.markPresentStart();

    fpsAccum_ += wallDt;
    ++fpsFrames_;
    pacePush(float(wallDt) * 1000.0f);   // the pacing, for the perf line -- see paceLine
    lows_.push(float(wallDt) * 1000.0f);  // ...and the lows under the frame rate -- see FrameLows
    if (fpsAccum_ >= 0.5) {
        fps_ = float(fpsFrames_ / maxf(1e-4f, float(fpsAccum_)));
        genFps_ = float(generatedThisSecond_ / maxf(1e-4f, float(fpsAccum_)));
        generatedThisSecond_ = 0;
        if (opt_.showFps) latencyMs_ = sl_.latencyMs();   // (the line under the frame rate -- app_gui)
        // THE EXTRA INFO (user 2026-10-07): the lows of the REAL frames, scaled by
        // what frame generation multiplies them into, so they read against the
        // shown frame rate above them; and the memory the game holds of its budget
        if (opt_.extraInfo) {
            float l1 = 0.0f, l01 = 0.0f;
            lows_.lows(&l1, &l01);
            const float shownPer = fps_ > 0.0f ? (fps_ + genFps_) / fps_ : 1.0f;
            low1_ = l1 * shownPer;
            low01_ = l01 * shownPer;
            vramUse_ = float(vramUsedGB());
            vramBudget_ = float(vramBudgetGB());
        }
        // MEMORY PRESSURE -- see World::shedVram. When the budget Windows gives
        // the game comes within 0.5 GB of what it holds, or the moment the
        // window loses the foreground (the app it went to is the one about to
        // take memory), the idle buffers go, at most every 5 s.
        // V2_VRAM_BUDGET_GB=<gb> pretends the budget is that, for a test.
        {
            static double shedAt = -1e9;
            static bool wasFront = true;
            const char *fakeE = std::getenv("V2_VRAM_BUDGET_GB");   // no guarded static: blink reloads this function
            const float fakeBudget = fakeE ? float(std::atof(fakeE)) : 0.0f;
            float use = 0.0f, budget = 0.0f;
            if (vramNow(&use, &budget)) {
                if (fakeBudget > 0.0f) budget = fakeBudget;
                // V2_MEM_LOG=1: where the memory is, once a second (2026-10-08, "why do
                // the frames drop so suddenly" -- the user's log went OVER BUDGET while
                // moving and handed back 1.7 GB of build buffers)
                if (std::getenv("V2_MEM_LOG"))
                    std::printf("mem at (%.0f %.0f) vram %.2f of %.2f GB | %s\n", pos_.x, pos_.z, use, budget,
                                world_.memReport().c_str());
                HWND hw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
                const bool front = opt_.background || (hw && ::GetForegroundWindow() == hw);
                // 0.5 GB, not 0.3 (2026-10-06 lows pass, item 1): the shed no longer waits
                // on the GPU, and the 20 ms stalls on a random pass came with 0.4-0.6 GB left
                const float margin = std::getenv("V2_LOWS_OLD") ? 0.3f : 0.5f;   // (A/B: the old margin)
                const bool tight = use > budget - margin, leaving = wasFront && !front;
                wasFront = front;
                const double tNow = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
                // ...BACKING OFF when there was nothing left to give: a shed that
                // freed under 32 MB waits 30 s, not 5 (its forced drain is a stall)
                static double shedGap = 5.0;
                if ((tight || leaving) && tNow - shedAt > shedGap) {
                    shedAt = tNow;
                    const size_t b = world_.shedVram(/*hard=*/use > budget - 0.3f);
                    shedGap = b < (size_t(32) << 20) ? 30.0 : 5.0;
                    std::printf("vram: %s (%.2f of %.2f GB) -- %.0f MB of idle build buffers handed back, idle sway kits freed\n",
                                tight ? (use > budget ? "OVER BUDGET" : "near budget") : "window left the foreground", use,
                                budget, double(b) / (1024.0 * 1024.0));
                    std::fflush(stdout);
                }
                // -- THE HEADROOM GUARD (user 2026-10-07: "build the headroom guard") ------
                // The worst frames track VRAM headroom (0.36 GB left -> 107 ms, 0.46 -> 50,
                // >= 0.7 -> ~35 -- the 10-06 census), and the user's 70-79 fps dips came
                // with 0.4 GB left in the pines. The shed above gives back 0-320 MB; when
                // headroom is still under kGuardLowGB, the FULL-DETAIL disc is pulled in a
                // chunk (World::setNearRadius -- as a hop does; past it the far ring's 0.4 m
                // form takes over behind the haze, and a near chunk lingers until its far
                // form is in), ~0.45 GB a step, at most every kGuardStepS, down to
                // kGuardMinR. kGuardHighGB free for kGuardBackS steps it back out. Never
                // during a hop, which drives the disc itself. V2_VRAM_GUARD=0 turns it off.
                {
                    const bool kGuardOff = std::getenv("V2_VRAM_GUARD") && std::atoi(std::getenv("V2_VRAM_GUARD")) == 0;
                    // 0.7 / 1.2, NOT the first 1.0 / 2.0 (user 2026-10-08: "the grass isnt
                    // loading in right anymore"). RR preset F costs ~160 MB, which sat the
                    // pines at 0.92-0.99 GB free -- under 1.0, so the disc (the only place
                    // grass blades exist) went 15 -> 12 chunks and stayed: 2.0 GB free never
                    // happens on this card. The census curve is flat from 0.7 GB up (~35 ms
                    // worst, as with no pressure); the stalls are at 0.36-0.46. A step frees
                    // ~0.45 GB, so a pull at 0.7 lands ~1.15 -- under 1.2, no ping-pong.
                    constexpr float kGuardLowGB = 0.7f, kGuardHighGB = 1.2f;
                    constexpr double kGuardStepS = 4.0, kGuardBackS = 20.0;
                    constexpr int kGuardMinR = 11;
                    // (its state is at file scope, gGuard*: blink will not add a static here)
                    int &guardR = gGuardR;
                    double &guardAt = gGuardAt, &roomSince = gGuardRoomSince;
                    // (A hop does NOT put the disc back -- it prefetches, it never calls
                    // setNearRadius -- so this only fires if something else restores it.)
                    if (guardR > 0 && world_.nearRadius() >= world_.viewChunks) guardR = 0;
                    const float room = budget - use;
                    // -- AHEAD OF THE DROP, NOT AFTER IT (2026-10-08, user: "go ahead and do all
                    //    4" -- item 3) ------------------------------------------------------------
                    // The user's slide went 8.8 -> 10.85 GB in seconds once moving, and a step
                    // every 4 s from 0.7 GB free was behind it the whole way: the frames had
                    // fallen 75 -> 21 before the second step. So the room's FALL is watched too
                    // (smoothed over the last readings): where it will be kGuardLookS from now
                    // counts as where it is, once it is under kGuardEarlyGB anyway -- and under
                    // kGuardUrgentGB a step is taken every kGuardUrgentS, not kGuardStepS.
                    // TUNED ON THE FIRST RUN: at 0.4 of each reading and a 4 s look from 1.5 GB,
                    // the slabs' own churn (-0.33 GB/s for a second) pulled the disc in at 1.35
                    // GB free. Now a slower average, a 3 s look from 1.2 GB, and a fall under
                    // kGuardFallGBs is no fall at all.
                    constexpr double kGuardLookS = 3.0, kGuardUrgentS = 2.0, kGuardFallGBs = -0.08;
                    constexpr float kGuardEarlyGB = 1.2f, kGuardUrgentGB = 0.4f;
                    if (gGuardPrevT > -1e8 && tNow - gGuardPrevT > 0.2) {
                        const double s = double(room - gGuardPrevRoom) / (tNow - gGuardPrevT);
                        gGuardSlope = 0.8 * gGuardSlope + 0.2 * s;
                    }
                    if (gGuardPrevT < -1e8 || tNow - gGuardPrevT > 0.2) gGuardPrevT = tNow, gGuardPrevRoom = room;
                    const double fall = gGuardSlope < kGuardFallGBs ? gGuardSlope : 0.0;
                    const float ahead = room + float(fall * kGuardLookS);
                    const bool guardTight = room < kGuardLowGB || (room < kGuardEarlyGB && ahead < kGuardLowGB);
                    const double stepS = room < kGuardUrgentGB ? kGuardUrgentS : kGuardStepS;
                    if (!kGuardOff && !hopPending()) {
                        if (guardTight) {
                            roomSince = -1e9;
                            const int cur = guardR > 0 ? guardR : world_.viewChunks;
                            if (cur > kGuardMinR && tNow - guardAt > stepS) {
                                guardR = cur - 1;
                                guardAt = tNow;
                                world_.setNearRadius(guardR);
                                std::printf("vram guard: %.2f GB free of %.2f (%.2f in %.0f s at %+.2f GB/s) -- full detail "
                                            "pulled in to %d chunks\n",
                                            room, budget, ahead, kGuardLookS, gGuardSlope, guardR);
                                std::fflush(stdout);
                            }
                        } else if (guardR > 0 && room > kGuardHighGB) {
                            if (roomSince < 0.0) roomSince = tNow;
                            if (tNow - roomSince > kGuardBackS && tNow - guardAt > kGuardStepS) {
                                guardR = guardR + 1 >= world_.viewChunks ? 0 : guardR + 1;
                                guardAt = roomSince = tNow;
                                world_.setNearRadius(guardR);
                                std::printf("vram guard: %.2f GB free of %.2f -- full detail back out to %d chunks\n", room,
                                            budget, guardR ? guardR : world_.viewChunks);
                                std::fflush(stdout);
                            }
                        } else {
                            roomSince = -1e9;
                        }
                    }
                }
            }
        }
        // THE FRAME-RATE WATCH -- see perfWatch. Not in a scripted run: it has
        // no window on screen and no frame generation to lose.
        if (!opt_.background || std::getenv("V2_PERF_WATCH")) {
            perfWatch(fps_ + genFps_, fps_, float(segFrame_[kSegPre]), [&]() {
                float use = 0.0f, budget = 0.0f;
                const bool vr = vramNow(&use, &budget);
                HWND hw = getWindow() ? (HWND)getWindow()->getApiHandle() : nullptr;
                const bool fg = hw && ::GetForegroundWindow() == hw, iconic = hw && ::IsIconic(hw);
                char b[192];
                std::snprintf(b, sizeof b, "vram %.2f of %.2f GB%s | window %s%s | fg ", vr ? use : -1.0f,
                              vr ? budget : -1.0f, (vr && use > budget) ? " OVER BUDGET" : "",
                              fg ? "in front" : "NOT in front", iconic ? ", minimised" : "");
                // (...and whether the ESC menu / settings were up -- user 2026-11-07: "when I hit esc ... it lags hard")
                return std::string(b) + (opt_.frameGen == FrameGen::Off ? std::string("off")
                                         : fsrfg::ready() ? fsrfg::statusShort() : sl_.frameGenStatus()) +
                       (pauseOpen_ ? " | ESC MENU OPEN" : "") + (volShown_ ? " (settings up)" : "") +
                       (craftOpen_ ? " | E MENU OPEN" : "");
            });
        }
        fpsAccum_ = 0.0;
        fpsFrames_ = 0;
        clock_.clock(clockText_, sizeof(clockText_));
        if (opt_.stats) {
            // ...and what the screen SHOWED (2026-10-17): with frame generation each traced frame is
            // presented framesPresented() times, the number DLSS-G reports, not the one asked for
            std::printf("  %.1f fps (shown %.0f, fg %s)  %dx%d -> %dx%d  %s  %d bounces  %s %.1f m/s"
                        "  cam (%.1f %.1f %.1f)  dynres %dx%d\n",
                        fps_, fsrfg::ready() ? fps_ + genFps_ : fps_ * float(sl_.framesPresented()),
                        fsrfg::ready() ? fsrfg::statusShort().c_str() : sl_.frameGenStatus().c_str(),
                        tracer_.width(), tracer_.height(),
                        tracer_.outWidth(), tracer_.outHeight(),
                        tracer_.denoising() ? dlssQualityName(opt_.dlssQuality) : "accumulate", liveDepth_,
                        player_.fly ? "fly" : (player_.onGround ? "ground" : "air"),
                        player_.speed(), pos_.x, pos_.y, pos_.z, tracer_.activeWidth(),
                        tracer_.activeHeight());
            // Redirected to a file, stdout is fully buffered -- so without
            // this a run that is killed rather than quit loses every line
            // it ever printed, which is precisely the automated case
            // --stats exists for.
            std::fflush(stdout);
        }
    }
}

// THE STREAMED GROUND, ONCE A FRAME (the streaming test, 2026-10-09). First the
// RE-BASE: more than kRebaseM from the local origin, the world point under the
// eye becomes the origin (to the nearest kRebaseM) and everything local moves
// back by it -- the player, the eye, the tracer's last camera. Then the
// clipmap's own frame: a finished slice uploaded, a stale one asked for.
void ForestApp::tickClip(Falcor::RenderContext *ctx) {
    if (!clip_.ok) return;
    // THE DECK AND THE LEVEL ARE PLACES OF THEIR OWN (user 2026-10-23: "pressing i to open the asset editor completely
    // crashes the game. theres no ui, and theres no platform. ALSO its very laggy"). They stand at fixed LOCAL metres
    // (World::kStageAtX 4096, kLevelAtX -4096), past kRebaseM -- so the re-base below fired, moved the player back
    // 4096 m, the deck's fence (clampToStage) put them on it again, and it fired again: EVERY frame (300 re-bases in
    // 300 frames, the origin run off to 1,114 km, the clipmap rebuilt each time). Away from the wood the ground is not
    // re-based, streamed or traced; the local frame stays as the wood left it, so woodPos_ is still where you were.
    if (world_.staged() || world_.levelOn()) {
        tracer_.ground = nullptr;
        tracer_.dome = Falcor::float4(0.0f);
        return;
    }
    tracer_.ground = &clip_;
    const double R = ClipGround::kRebaseM;
    if (std::abs(player_.pos.x) > R || std::abs(player_.pos.z) > R) {
        const double dx = std::round(double(player_.pos.x) / R) * R, dz = std::round(double(player_.pos.z) / R) * R;
        clip_.rebase(dx, dz);
        player_.pos.x -= float(dx);
        player_.pos.z -= float(dz);
        pos_.x -= float(dx);
        pos_.z -= float(dz);
        tracer_.shiftOrigin(float(dx), float(dz));
        arrows_.shiftOrigin(float(dx), float(dz));   // (the shafts too: they stood 4 km off after one)
        if (car_.world) car_.pos.x -= float(dx), car_.pos.z -= float(dz);   // (/car's and /plane's: a plane covers km)
        // ...ITS RIGID BODY WITH IT, HERE (2026-11-19, the sky teleport): moved by the same metres now, not left to
        // carRbSync's "moved from outside" -- and its window (the trunks and barriers it meets) rebuilt where it now is
        if (carRb_ >= 0) {
            Vec3 bp;
            float bq[4];
            if (physics_.poseOf(carRb_, &bp, bq)) physics_.placeAt(carRb_, Vec3(bp.x - float(dx), bp.y, bp.z - float(dz)), bq);
            carRbPos_ = car_.pos;
            carRbWinMs_ = -1.0e9;
            carRbWinLo_ = carRbWinHi_ = Vec3(0.0f, 0.0f, 0.0f);
        }
        for (auto &av : aiVeh_)   // (the AI's vehicles -- tickAiVehicles)
            if (av.on) av.car.pos.x -= float(dx), av.car.pos.z -= float(dz);
        ++clipRebases_;
        rebaseSaid_ = true;   // (this frame's segments are printed at its end -- what a re-base costs, by its parts)
        std::printf("clip: re-based by (%.0f, %.0f) m -- the local origin is now world (%.0f, %.0f)\n", dx, dz,
                    clip_.originX, clip_.originZ);
        std::fflush(stdout);
    }
    // V2_CLIP_PROF=1: each part of this, on a frame it costs over 5 ms (user 2026-10-13: "there is a really bad hitch
    // right at the moment the tree starts falling" -- /chopgo found 23-25 ms in "pre" on the frames after the tilt)
    static const bool kClipProf = std::getenv("V2_CLIP_PROF") != nullptr;
    const auto cp0 = std::chrono::steady_clock::now();
    {
        FrameBudget::Scope job(gFrameBudget, kJobClip, /*counts=*/false);   // (booked: the ground under you cannot wait)
        // THE NEW WATER'S BEDS, SAID AGAIN EVERY FRAME (user 2026-11-28, a shot of the pond in rectangles of dry stepped sand
    // after a blink reload: "the water glitches"): the switch lives in clipground.cpp's file statics, and a reload brings
    // fresh ones -- off -- so the strips rebuilt after it lost the layers beside strips that had them. opt_.newWater
    // survives a reload; a change repaints once (setPondTerraces), the same answer costs one atomic store
    ClipGround::setPondTerraces(opt_.newWater, true);
    clip_.update(ctx, pos_);
    }
    // (THE WATER RULES CHANGED IN THE RUNNING GAME -- ClipGround::waterRulesStamp, the live watcher: the trees, shrubs and
    //  boulders placed again on the ground as it is now, and the ground mesh gathered again -- "theres floating items")
    static long long waterSeen = 0;   // (0: the first window with the bank curve on places them again too -- see installNear)
    if (const long long ws = ClipGround::waterRulesStamp(); ws != waterSeen) waterSeen = ws, trees_.restreamAll(), gmesh_.regatherAll();
    const auto cp1 = std::chrono::steady_clock::now();
    {
        FrameBudget::Scope job(gFrameBudget, kJobGroundMesh, /*counts=*/false);
        gmesh_.update(ctx, pos_, clip_.originX, clip_.originZ, world_);   // the ground mesh: tiles in and out, built
    }
    const auto cp2 = std::chrono::steady_clock::now();
    lap(kLapPreGround);
    // THE DOME, in this frame's local metres (it moves with every re-base)
    if (domeOn() && opt_.domeVisible) {   // (drawn only when asked: the hold works either way)
        const Vec3 c = domeLocal();
        tracer_.dome = Falcor::float4(c.x, c.y, c.z, opt_.domeRadius);
    } else {
        tracer_.dome = Falcor::float4(0.0f);
    }
    // (the loading screen still up: fill faster -- see TreeStream::bootRush)
    // ...AND UNDER THE DEATH CURTAIN (user 2026-11-23: "on death they arnt loading in at all" -- the log: "respawn -- the
    // world loaded 19.0 s after the death (gave up waiting)" with 51,411 tree regions still bare: under the curtain the
    // fills kept the playing frame's 4 ms slice, though nobody sees those frames either)
    trees_.bootRush = !bootShown_ || (respawnMoved_ && deathAtMs_ >= 0.0);
    if (!trees_.modelsLoading()) trees_.update(clip_, pos_, world_);   // regions in and out: a top-level rebuild when the band changed
    lap(kLapPreTrees);
    tickWebs();                           // ...and the spider webs on them you walk through
    if (kClipProf) {
        const auto cp3 = std::chrono::steady_clock::now();
        auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        if (ms(cp0, cp3) > 5.0)
            std::printf("  clipprof clip %.1f  gmesh %.1f  trees %.1f ms%c", ms(cp0, cp1), ms(cp1, cp2), ms(cp2, cp3), 10);
    }
    // the far forest's start: where the drawn trees end (none drawn: the floor is the canopy everywhere)
    // (...or, the far trees thinned -- TreeStream::thinR_ -- from a little past where the thinning starts, under them)
    // (...THE THINNED TREES ARE AS WIDE AS THE ONES THEY STAND FOR NOW -- World::TreeSlot::wide -- so the canopy is THEM out to
    //  where a tree is one in 64, 8 thinR_: the painted floor began at 1.3 thinR_, ~4 km, raised to the crowns' height, and
    //  every far tree stood buried in it -- user 2026-11-13: "your still painting the distance moutains green instead of
    //  filling it with trees")
    tracer_.groundFar = trees_.ok && trees_.thinRadius() > 0.0f ? Falcor::float4(trees_.thinRadius() * 8.0f, pos_.x, pos_.z, 3000.0f)
                      : trees_.ok ? Falcor::float4(trees_.radius() - 150.0f, pos_.x, pos_.z, 150.0f)
                                  : Falcor::float4(1.0f, pos_.x, pos_.z, 1.0f);
    // ...AND THE FOREST'S COVER FOR THE GROUND PAST THEM (TreeStream::coverMap_ -- TraceGround's gTreeCover, 2026-11-12)
    {
        static const bool kNoCover = std::getenv("V2_NO_TREE_COVER") != nullptr;
        if (trees_.ok && !kNoCover && trees_.coverW_ > 0 && tracer_.treeCover != &trees_.coverMap_) {
            tracer_.treeCover = &trees_.coverMap_;
            tracer_.treeCoverW = trees_.coverW_, tracer_.treeCoverH = trees_.coverH_;
            tracer_.treeCoverC = Falcor::float4(float(trees_.coverX0_), float(trees_.coverZ0_), float(TreeStream::kCoverCellM), 1.0f);
            ++tracer_.treeCoverVer;
        }
    }
    // ...HANDED OFF TO THE MODELS REGION BY REGION, AND GROWN OUT, NOT POPPED IN (user 2026-10-30: "the further out tree
    // band just instantly appears. it needs to load in smoothly like the inner rings. also sometimes it loads and then
    // unloads itself and then loads again"): the regions whose models are in go up as a map (TreeStream::filledMap ->
    // gTreeFilled) -- the canopy stands on a region until its trees do; and how far it stands (canopyFar, in the models'
    // radii) runs out from the models' edge to V2_CANOPY_FAR at kCanopyGrowMps once the near regions are in, and back
    // to the edge after a jump, so the band comes in from the near side outward the way the trees do
    if (trees_.ok && clip_.ok) {
        static std::vector<uint32_t> was;
        static int wasX = -2147483647, wasZ = -2147483647;
        int rx0 = 0, rz0 = 0;
        float filledR = 0.0f;
        const double ewx = clip_.originX + double(pos_.x), ewz = clip_.originZ + double(pos_.z);
        trees_.filledMap(ewx, ewz, &tracer_.treeFilled, &rx0, &rz0, &filledR);
        if (tracer_.treeFilled != was || rx0 != wasX || rz0 != wasZ) {
            was = tracer_.treeFilled, wasX = rx0, wasZ = rz0;
            ++tracer_.treeFilledVer;
        }
        tracer_.treeFilledC = Falcor::float4(float(rx0), float(rz0), float(TreeStream::kFilledN), filledR);
        static const float kFar = std::getenv("V2_CANOPY_FAR") ? float(std::atof(std::getenv("V2_CANOPY_FAR"))) : 2.0f;
        constexpr float kCanopyGrowMps = 250.0f;   // (700 read as a pop -- user 2026-10-30)
        static double lastX = 1e300, lastZ = 1e300;
        static float reveal = 1.0f;
        static auto lastT = std::chrono::steady_clock::now();   // (tickClip has no frame time of its own)
        const auto nowT = std::chrono::steady_clock::now();
        const float gdt = std::min(0.1f, std::chrono::duration<float>(nowT - lastT).count());
        lastT = nowT;
        if (std::hypot(ewx - lastX, ewz - lastZ) > 600.0) reveal = 1.0f;   // a jump (or the first frame): from the edge again
        lastX = ewx, lastZ = ewz;
        const float treeR = std::max(1.0f, trees_.radius());
        if (filledR >= treeR - 1.0f) reveal = std::min(kFar, reveal + gdt * kCanopyGrowMps / treeR);   // the near ones in: grow
        tracer_.canopyFar = kFar > 0.0f ? reveal : 0.0f;
        static const bool kLog = std::getenv("V2_CANOPY_LOG") != nullptr;   // (a TEST: the hand-off, twice a second)
        static auto logT = nowT;
        if (kLog && std::chrono::duration<float>(nowT - logT).count() > 0.5f) {
            logT = nowT;
            std::printf("canopy: models in to %.0f of %.0f m, %d regions waiting, the band out to %.0f m (x%.2f)\n", double(filledR),
                        double(treeR), trees_.pendingRegions, double(reveal * treeR), double(reveal));
            std::fflush(stdout);
        }
    }
    // THE OLD 40 km EDGE ON THE GROUND (user 2026-10-24: the minimap's blue square, "just do the glowing ground line"):
    // on a Tahoe block bigger than the old map, the minimap's own square (kMap40HalfM), a 1.2 m half width, 6 nits.
    // OFF SINCE 2026-10-30 (user: "remove the blue led square off the map"); V2_OLD_EDGE=1 brings it back.
    {
        static const bool kOff = !(std::getenv("V2_OLD_EDGE") && std::atoi(std::getenv("V2_OLD_EDGE")) == 1);
        const DemTiles *dt = clip_.ok ? &clip_.demTiles() : nullptr;
        const bool bigger = dt && std::max(dt->w0, dt->h0) > int(2.0 * kMap40HalfM) + 1000;
        // (the old 60 km map's edge, gClip11.w, is OFF since 2026-10-28: "remove the 60 km line from the minimap but also
        //  from the terrain map as well keep the 40km" -- 0 is none to the shader)
        tracer_.oldEdge = (!kOff && bigger && place().name == "tahoe") ? Falcor::float4(float(kMap40HalfM), 1.2f, 6.0f, 0.0f)
                                                                       : Falcor::float4(0.0f);
    }
    {   // V2_DIG_AT=<frame>: a MEASURING switch -- five bites dug 3 m ahead at that frame,
        // through World::dig as a tool would, and the column before and after (step 6)
        static const int kDigAt = std::getenv("V2_DIG_AT") ? std::atoi(std::getenv("V2_DIG_AT")) : -1;
        static int digFrame = 0;
        if (kDigAt >= 0 && ++digFrame == kDigAt) {
            const Vec3 f = forward();
            Vec3 flat(f.x, 0.0f, f.z);
            flat = lengthSq(flat) > 1e-6f ? normalize(flat) : Vec3(0.0f, 0.0f, -1.0f);
            const Vec3 at0 = player_.pos + flat * 3.0f;
            const int ci = int(std::floor(at0.x / VOXEL_M)), cj = int(std::floor(at0.z / VOXEL_M));
            const int before = clip_.topVox(ci, cj);
            size_t total = 0;
            for (int b = 0; b < 5; ++b) {
                const Vec3 at = at0 + flat * (0.3f * float(b));
                const float y = clip_.topAt(at.x, at.z);
                total += world_.dig(Vec3(at.x, y, at.z), 6, nullptr, nullptr, nullptr);
                trees_.grassDug(world_, clip_, clip_.originX + double(at.x), clip_.originZ + double(at.z), 0.7f);   // as a swing's
            }
            std::printf("dig test: 5 bites at (%.1f, %.1f): %zu voxels taken; the column's top %d -> %d; %zu columns edited\n",
                        double(at0.x), double(at0.z), total, before, clip_.topVox(ci, cj), clip_.editColumns());
            std::fflush(stdout);
        }
    }
    static const bool kLog = std::getenv("V2_CLIP_LOG") != nullptr;
    if ((kLog || opt_.stats) && nowSeconds() - clipLogT_ >= 1.0) {
        clipLogT_ = nowSeconds();
        const int n = clip_.uploads;
        std::printf("clip: world (%.0f, %.0f) %.0f m up | slices %d this second (build avg %.0f / worst %.0f ms, "
                    "upload avg %.2f / worst %.2f ms) | ground missing on %d level(s) | re-bases %d | tiles %zu MB cached, %zu read | trees %d in %d regions (%d slots, %d changes, worst %.1f ms), shrubs %d\n",
                    clip_.originX + pos_.x, clip_.originZ + pos_.z, double(pos_.y), clip_.regens,
                    n ? clip_.genMs / n : 0.0, clip_.genWorstMs, n ? clip_.uploadMs / n : 0.0, clip_.uploadWorstMs,
                    clip_.lagLevels, clipRebases_, clip_.demTiles().cachedBytes >> 20, clip_.demTiles().loads,
                    trees_.activeTrees, trees_.activeRegions, trees_.slotsUsed, trees_.changes, trees_.updateWorstMs,
                    trees_.activeShrubs);
        if (gmesh_.ok) {
            double holeM = 0.0;
            const int holes = gmesh_.holesAround(clip_.originX + pos_.x, clip_.originZ + pos_.z, 3000.0, 32.0, &holeM);
            std::printf("gmesh: %d tiles live, %d built this second (worst %.2f ms to record), %d queued | holes %d "
                        "(nearest %.0f m)\n",
                        gmesh_.tilesLive, gmesh_.builds, gmesh_.buildWorstMs, gmesh_.queued, holes,
                        holes ? holeM : 0.0);
            gmesh_.builds = 0;
            gmesh_.buildWorstMs = 0.0;
        }
        trees_.changes = 0;
        trees_.updateWorstMs = 0.0;
        static const bool kGroundStats = std::getenv("V2_GROUND_STATS") != nullptr;
        uint32_t gs[9] = {};
        if (kGroundStats && tracer_.groundStats(ctx, gs)) {
            const char *kind[3] = {"camera", "bounce", "sun"};
            std::printf("ground walk:");
            for (int q = 0; q < 3; ++q)
                std::printf("  %s %.2f M rays, %.1f steps, %.2f levels a ray", kind[q], gs[q * 3] / 1e6,
                            gs[q * 3] ? double(gs[q * 3 + 1]) / gs[q * 3] : 0.0, gs[q * 3] ? double(gs[q * 3 + 2]) / gs[q * 3] : 0.0);
            std::printf("\n");
        }
        std::fflush(stdout);
        clip_.regens = clip_.uploads = 0;
        clip_.genMs = clip_.genWorstMs = clip_.uploadMs = clip_.uploadWorstMs = 0.0;
    }
}


// THE WATERS (user 2026-11-14: "implement nvidia wave works 2 and replace our current water. let me toggle the waters"):
// 2 NVIDIA WaveWorks 2, 1 our FFT lake, 0 the v1.6 sheet. WaveWorks starts the first time it is asked for; if it cannot,
// the water stays as it was and says why.
bool ForestApp::setWaterMode(int mode) {
    mode = std::clamp(mode, 0, 2);
    if (mode == 2 && !ww_.available()) {
        if (!wwTried_) {
            wwTried_ = true;
            const bool ok = ww_.init(getDevice(), getRenderContext());
            std::printf("  waveworks %s%s\n", ok ? "" : "unavailable: ", ww_.status().c_str());
            std::fflush(stdout);
        }
        if (!ww_.available()) {
            if (waterMode_ == 2) waterMode_ = 1, smoothWater_ = true;
            return false;
        }
    }
    waterMode_ = mode;
    smoothWater_ = mode != 0;
    return true;
}

// A CHUNK INTO THE WATER SPLASHES (user 2026-11-18: "when chunks fell into the water.. have them create a splash effect"):
// every live piece within 80 m that came down through a lake's or a river's surface since the last frame -- its last height
// over the water, its height now at it or under -- throws the fish's ring of spray (Particles::splash) where it went in,
// once a piece, six a frame at most
void ForestApp::tickChunkSplashes() {
    if (!clip_.ok || world_.levelOn()) return;
    if (splashPrevY_.size() != size_t(kDebrisInstances)) {
        splashPrevY_.assign(size_t(kDebrisInstances), 0.0f);
        splashBorn_.assign(size_t(kDebrisInstances), -1.0);
        splashDone_.assign(size_t(kDebrisInstances), 0);
    }
    const auto surf = [&](float x, float z) {
        const int64_t ix = int64_t(std::floor(double(x) + clip_.originX)), iz = int64_t(std::floor(double(z) + clip_.originZ));
        const int64_t key = (ix << 32) ^ (iz & 0xFFFFFFFFll);
        if (auto it = splashSurfMemo_.find(key); it != splashSurfMemo_.end()) return it->second;
        if (splashSurfMemo_.size() > 200000) splashSurfMemo_.clear();
        bool wet = false;
        const float sy = surfaceAt(x, z, &wet);
        const float v = wet && sy - clip_.topAt(x, z) > 0.15f ? sy : std::numeric_limits<float>::quiet_NaN();
        splashSurfMemo_.emplace(key, v);
        return v;
    };
    int made = 0;
    world_.forEachLiveDebris([&](int i, const Vec3 &p, double born) {
        const size_t k = size_t(i);
        if (splashBorn_[k] != born) {   // (a new piece in this slot)
            splashBorn_[k] = born, splashPrevY_[k] = p.y, splashDone_[k] = 0;
            return;
        }
        const float prev = splashPrevY_[k];
        splashPrevY_[k] = p.y;
        if (splashDone_[k] || p.y >= prev - 0.02f || made >= 6) return;   // (only coming down)
        if (lengthSq(p - player_.pos) > 80.0f * 80.0f) return;
        const float s = surf(p.x, p.z);
        if (!std::isfinite(s) || !(prev > s && p.y <= s + 0.1f)) return;
        particles_.splash(Vec3(p.x, s, p.z), simMs_);
        splashDone_[k] = 1;
        ++made;
    });
}


// THE OAR TAKEN UP IN THE CANOE, BY ITSELF (user 2026-12-01: "when the player is in the canoe, have the oar play
// automatically" -- "the player doesnt need to craft [the oar]"): getting in puts the oar in the hand -- lent for the trip
// when it is not carried -- so W and S stroke it (the paddle's clock, frameBody); getting out gives the hand back what it
// held, and a lent oar goes back too. Here at the file's end, called from one existing line: a line added above frameBody's
// local struct renames it, and blink refuses the reload ("frameBody::cracking changed type")
int gCanoeOarWas = -2;          // (the slot drawn before getting in; -2 not in a canoe -- external: a reload keeps the game's own)
bool gCanoeOarLent = false;     // (the oar only lent for the trip)
void canoeOarAuto(HeldItem &held, bool inCanoe) {
    if (!held.ready()) return;
    int oarIx = -1;
    for (int t = 0; t < held.count(); ++t)
        if (held.tool(t).name && std::string(held.tool(t).name) == "oar") { oarIx = t; break; }
    if (inCanoe && oarIx >= 0 && gCanoeOarWas == -2) {
        gCanoeOarWas = held.drawnTool();
        gCanoeOarLent = !held.tool(oarIx).carried;
        if (gCanoeOarLent) held.give(oarIx);
        held.select(oarIx);
    } else if (!inCanoe && gCanoeOarWas != -2) {
        if (gCanoeOarLent && oarIx >= 0) held.consume(oarIx);
        if (gCanoeOarWas >= 0 && gCanoeOarWas != oarIx) held.select(gCanoeOarWas);
        gCanoeOarWas = -2, gCanoeOarLent = false;
    }
}


// THE OAR TURNED BLADE DOWN (user 2026-12-01, a shot of him paddling: "the ore is still facing upwards"): the pitch the
// stroke added turned it about the fist's x -- which, with its 1.58 roll, is the oar's own length (a held .vox stands its
// height along the pose's y): it spun on itself and stayed up. In the canoe it is held blade down all the time, through
// the stroke too. gOarFlipMode (the live watcher's `oarflip N`): 0 the old pitch, 1 a half turn of yaw, 2 of roll
}  // namespace v2 (the mode is global -- the watcher, app_sun.cpp, names it from outside v2)
int gOarFlipMode = 1;
// THE OAR IN THE WATER (user 2026-12-01: "push the ore outwards to the right, instead of left" / "the ore should be in the
// water"): in the canoe the oar is laid along a line from the fist to a point kOarOutM to his right and kOarDeepM under the
// water -- the blade out past the gunwale and in it, following the fist fore and aft through the stroke. The canoe's right
// (x, z) and its waterline (y), [3] 1 while in one: set each frame by the watcher's tick (app_sun.cpp, a member that sees
// the canoe and reloads live). gOarBladeLow 1: the blade is the model's low end along its length
float gOarAim[4] = {0.0f, 0.0f, 0.0f, 0.0f};
// (...AND IN FIRST PERSON THE SAME OAR -- user 2026-12-01: "have the ore in first person also reflect the ore in third
//  person": oarAimed leaves its world pose here, a new gOarWorldSeq each time; World::setHeldInstance draws the first
//  person's oar with it, in the world, instead of the camera's pose)
float gOarWorldM[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
float gOarWorldT[3] = {0, 0, 0};
unsigned gOarWorldSeq = 0;
// (THE BODY IN FIRST PERSON -- user 2026-12-01: "also let me see my body in first person": its slots drawn, but for the
//  parts marked here -- the head the camera is inside, and the arms the first person's own hand stands for -- which stay a
//  shadow (World::setFlyerInstance). Marked each frame by the watcher's tick (app_sun.cpp); gBodyFPShow 0: all a shadow)
unsigned char gBodyFPHide[16] = {};
int gBodyFPShow = 1;
float gOarOutM = 0.55f, gOarDeepM = 0.3f, gOarGripAt = 0.25f;
int gOarBladeLow = 0;
float gOarOut = 0.0f;   // (radians the oar is leaned out of the fist after its turn -- user 2026-12-01: "push the ore outwards to the right"; the watcher's `oarout R`)
namespace v2 {
bool oarAimed(const Tool &t, const float F[3], HeldXform *out) {
    if (::gOarAim[3] < 0.5f) return false;
    const int dims[3] = {t.sx, t.sy, t.sz};
    int a = 0;
    for (int k = 1; k < 3; ++k) if (dims[k] > dims[a]) a = k;
    const int b = (a + 1) % 3, c = (a + 2) % 3;
    const float len = float(dims[a]);
    if (len < 2.0f) return false;
    const Vec3 fist(F[0], F[1], F[2]);
    const Vec3 blade(F[0] + ::gOarAim[0] * ::gOarOutM, ::gOarAim[2] - ::gOarDeepM, F[2] + ::gOarAim[1] * ::gOarOutM);
    Vec3 D = blade - fist;
    if (lengthSq(D) < 1e-6f) return false;
    D = normalize(D);   // (from the fist toward the blade)
    if (::gOarBladeLow) D = D * -1.0f;   // (the model's +length is then away from the blade)
    Vec3 e1 = cross(D, Vec3(::gOarAim[0], 0.0f, ::gOarAim[1]));   // (the blade's flat across the canoe's length)
    e1 = lengthSq(e1) > 1e-6f ? normalize(e1) : Vec3(0.0f, 1.0f, 0.0f);
    const Vec3 e2 = cross(D, e1);
    Vec3 col[3];
    col[a] = D * VOXEL_M, col[b] = e1 * VOXEL_M, col[c] = e2 * VOXEL_M;
    for (int r = 0; r < 3; ++r) out->m[r * 3 + 0] = (&col[0].x)[r], out->m[r * 3 + 1] = (&col[1].x)[r], out->m[r * 3 + 2] = (&col[2].x)[r];
    // (the fist a quarter of the way along from the grip end -- the end away from the blade)
    const float along = ::gOarBladeLow ? (1.0f - ::gOarGripAt) * len : ::gOarGripAt * len;
    const Vec3 grip = col[a] * along + col[b] * (0.5f * float(dims[b])) + col[c] * (0.5f * float(dims[c]));
    out->tx = F[0] - grip.x, out->ty = F[1] - grip.y, out->tz = F[2] - grip.z;
    out->show = true;
    for (int k = 0; k < 9; ++k) ::gOarWorldM[k] = out->m[k];
    ::gOarWorldT[0] = out->tx, ::gOarWorldT[1] = out->ty, ::gOarWorldT[2] = out->tz;
    ++::gOarWorldSeq;
    return true;
}
void oarFlip(HeldPose &pose, float f) {
    constexpr float kPi = 3.14159265f;
    if (::gOarFlipMode == 0) pose.pitch += f * (kPi - 2.0f * kFistTilt);
    else if (::gOarFlipMode == 1) pose.yaw += f * kPi;
    else pose.roll += f * kPi;
    pose.pitch += f * ::gOarOut;
}

}  // namespace v2
