// ---------------------------------------------------------------------------
// app_room.cpp -- the BODIES of the ForestApp methods declared in ui/app_room.inl.
//
// The class is still declared in platform/app.h with ui/app_room.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include <chrono>
#include <map>
#include "platform/app_unit.h"
#include "world/plantgen.h"   // the crops -- generateWheat
#include "core/physrules.h"   // kGravity -- a placed torch dug out from under falls (settlePlacedTorches)
#include "ui/vrheadset.h"     // vr.bat's headset -- buildDeckVr
#include "ai/songgen.h"       // vr.bat's songbirds: the game's own, grown as Birds grows them
#include "world/uservox.h"    // apple.bat's apple: the game's own apple.vox (publishDeckApple)
#include "ui/applebar.h"       // the loading bar's ten voxels in the apple room (V2_APPLE_BAR)
#include "core/noise.h"
#include "world/pinegen.h"    // a felled deck tree's green weight (pgGreenDensity -- deckFell)
#include "world/world_campflame.h"   // the campfires' NVIDIA Flow flame (tickCampfires)
#include "world/world_wind.h"        // ...leaned by the wind
#include <filesystem>         // reloadStoneTools: the .vox files' times
#include <fstream>            // the 1 cm trees' tree.txt (loadDeck1cmList)
#include <sstream>
#include <random>
#include <unordered_map>
#include <thread>          // (the editor's read-ahead of the life folder)          // the asset editor's roaming (publishDeckCow)

namespace v2 {

// THE LOADING BAR'S TEN VOXELS, AS THIS FRAME PUBLISHED THEM (V2_APPLE_BAR -- publishDeckApple): for the take's log
// (V2_APPLE_BAR_LOG, written by app_frame.cpp at the recorder's tick), which the loading screen's compositor projects
// through the frame's camera. Per voxel: the model shown (-1 none, 0 grey, 1 lit), its 3x3 (scaled) and where its local
// origin went; local is [0, VOXEL_M]^3. gAppleBarT = the take's clock (tAll) that frame.
AppleBarPose gAppleBarPose[kAppleBarN] = {};
float gAppleBarT = -1.0f;
float gAppleBarRecT0 = -1.0f;

// THE STRIKE AT HALF SPEED (user 2026-12-03: "can you slow down the flint and steel animation in half"): 24 -> 12 fps --
// each frame held twice kFlintFrameMs, the sparks timed to the same clock (heldDrawModel, the ember step)
static constexpr double kFlintSlow = 2.0;
// THE WHITE PIECE, SLID -- NOT STEPPED (user 2026-12-03: "the animation of the flint steel seems to be on the grid ... make
// the white part operate smoothly when animating"): the file keys the white striker a whole voxel a frame, so it jumped.
// Now the hand draws frame 0 WITHOUT it (gFlintSmoothBase), and the white piece is a held model of its own
// (gFlintSmoothWhite, frame 0's place, the same box) drawn in the rod line's last slot, moved each frame by where its
// middle is BETWEEN the two keys either side of now (gFlintWhiteAt, x / height / depth in voxels). Both are two of the
// strike's own frame models, read again (replaceHeldVox -- recorded, not a blocking build, as the stone tools' live
// reload). Made once, at reloadStoneTools (before the hand is drawn); plain values, so a blink reload only makes them again
static int gFlintSmoothBase = -1, gFlintSmoothWhite = -1, gFlintWhiteN = 0;   // (made again after a reload: the hand mask reads them -- world_held gHeldVolReg)
static float gFlintWhiteAt[16][3] = {};
static bool gFlintSmoothTried = false, gFlintWhiteShown = false;
static constexpr int kFlintWhiteSlot = kLinePieceInstances - 1;   // (the rod's line never reaches it while the flint is out)
// THE STRIKE'S SOUND (user 2026-12-03: "find a high quality sound when striking the flint and steel"): a real flint wheel
// on steel -- George Karagioules' "Lighter.wav" (The Source Collection, Sonniss GDC 2016; royalty free, so it lives in the
// gitignored sound/nature), three of its strikes cut to 0.2 s at -3 dBFS peak -- one a strike, never the same twice
// running, as the white piece reaches the end of its stroke (where the embers leave). Loaded on the first strike
static int gFlintCue[3] = {-2, -2, -2};
static int gFlintCueLast = -1;
static constexpr float kFlintCueBase = 0.10f;   // (the pick-up's 0.063 at -10 LUFS; a 0.2 s transient reads quieter)
bool flintSteelFrames(std::vector<VoxModel> *out, bool turned, std::vector<std::array<float, 14>> *parts);   // (below)
// ...THE USER'S OWN STRIKE NOW (user 2026-12-03: "take the sound from this clip: 2026-12-03 09-34-24 then make this sound the
// flint and steel striking sound"): recordings/2026-12-03 09-34-24.mp4, 0.86-1.16 s, mono 48 kHz at -3 dBFS peak --
// sound/flint_strike.wav, one take every strike (gFlintCue[0]; the three Sonniss takes in sound/nature are not played)
// THE SPARK CATCHES A STICK, ONE IN TEN (the same message: "make this the sound when the spark catches the thing on fire..
// theres a 10% chance the spark catches the thing on fire. have it only work on sticks for now"): every ember a strike
// throws is noted with where and when it comes down (Particles::fallingEmber's own sum, gEmberLand); one that comes down
// on a forest-floor stick (TreeStream::stickNear) catches it one time in ten -- the user's 2026-12-03 09-35-55.mp4
// (1.58-3.98 s, sound/stick_catch.wav) -- and the stick burns kStickBurnMs: a flickering light at it, embers jumping off
// it and a thread of smoke, then it is burned away (TreeStream::burnStick). Plain arrays: a blink reload keeps them
struct EmberLand { bool live; double atMs; float p[3]; };
static EmberLand gEmberLand[24] = {};
struct StickFire { bool live; double startMs, nextEmberMs, nextSmokeMs; float p[3]; float wx, wz; };
static StickFire gStickFire[4] = {};
static int gCatchCue = -2;
static constexpr float kCatchCueBase = 0.70f;   // (the clip is quiet: -32 LUFS at full -- ~-35 heard, the strike's level)
static constexpr double kStickBurnMs = 14000.0;
static constexpr int kStickCatchOneIn = 10;
// THE LOG LIT BY THE FLINT (user 2026-12-07: "I place the log down on the ground with right click. then from there I can use
// the flint and steel tool on top of the log and eventually should catch fire on a percent chance. say 1 out of 5? also when
// I place the log down, the fire is already there. prevent that ... when I use the flint and steel to create sparks, have
// that fire appear then" -- "create a discovery called fire"): a placed campfire is set down UNLIT -- its logs alone, no Flow
// flame, no light, no embers, no burn, no cooking -- until a strike's spark comes down on it (gEmberLand) and catches, one
// strike in kLogCatchOneIn. Which are lit: their places in gCampLitAt (not a Campfire field -- a blink reload keeps this)
static constexpr int kLogCatchOneIn = 10;   // (10% -- user 2026-12-07: "have there be a 10% chance it starts the fire"; was 1 in 5)
std::vector<std::array<double, 2>> gCampLitAt;
double gCampRollMs = -1e9;   // (one roll a strike: its two to four sparks come down together)
std::vector<std::array<double, 3>> gCampCatchAt;
extern float gCampFlameGain[8];   // (world/world_campflame.cpp -- each Flow fire's strength: its pile's logs)
// THE PILE SINKS A VOXEL AFTER A MINUTE (user 2026-12-07: "after a minute, have the pile of logs/fire sink into the ground by
// 1 voxel"): when each log was lit and whether it has sunk -- {wx, wz, litAtMs, sunk} (tickCampfires)
std::vector<std::array<double, 4>> gCampLitSince;   // (a log catching from the one beside it: its place, and when -- tickCampfires)
bool campfireLit(double wx, double wz) {
    for (const auto &a : gCampLitAt)
        if (std::fabs(a[0] - wx) < 0.01 && std::fabs(a[1] - wz) < 0.01) return true;
    return false;
}
void campfireSetLit(double wx, double wz, bool on) {
    for (size_t i = 0; i < gCampLitAt.size();)
        if (std::fabs(gCampLitAt[i][0] - wx) < 0.01 && std::fabs(gCampLitAt[i][1] - wz) < 0.01) gCampLitAt.erase(gCampLitAt.begin() + std::ptrdiff_t(i));
        else ++i;
    if (on) gCampLitAt.push_back({wx, wz});
}
// THE RAW STEAK SIZZLES ON THE FIRE (user 2026-12-03: "add a high quality sizzling sound when the raw steak cooks"): a frying
// pan's sizzle -- Soundopolis "Foley Plus", Sizzle_Frying Pan_Fienup_001 (Sonniss GDC; royalty free, so the gitignored
// sound/nature; source in source/audio/sonniss/sizzle) -- its first 10.5 s, the cook's kSteakCookMs: the burst as it
// lands, the steady sizzle, a fade as it is done. 120 Hz high-pass, -3 dBFS peak, -18.8 LUFS -> base 0.14 (~-36 heard)
static int gSizzleCue = -2;
static constexpr float kSizzleCueBase = 0.14f;

auto ForestApp::stackBakes() -> const std::vector<StackBake> & {
    static const std::vector<StackBake> t = {
        //          cell     across      up      tilt
        {"seeds", {0.0110f, 0.100f, 0.205f, 0.000f}},
        {"wheat", {0.0110f, -0.145f, 0.313f, 0.000f}},
        {"steak", {0.0110f, 0.072f, 0.349f, -0.053f}},   // re-baked 2026-09-19
        {"cooked steak", {0.0110f, 0.072f, 0.349f, -0.053f}},   // the raw steak's (same model box, same pose -- 2026-10-15)
        // THE BREAD'S (user 2026-10-17: "I dont see the breads stack number at all" -- it had no row, and the default
        // put the number inside the loaf): the user's bake off the [K] card
        {"bread", {0.0110f, -0.340f, 0.400f, -0.053f, 0.000f}},
        // THE ARROW CARRIES A COUNT TOO -- baked 2026-09-20 off the [K]
        // card, the same way every other row here was.
        {"arrow", {0.0110f, 0.211f, 0.400f, 0.000f}},
        {"feather", {0.0110f, 0.100f, 0.385f, 0.000f, 0.000f}},   // the user's bake off the [K] card (2026-10-26)
        // THE TWO FRUIT, OFF THE [K] CARD, and one line serves both for the
        // same reason one HeldPose does: they are the same shape at the
        // same scale, so a badge placed against one is placed against the
        // other. See the apple/orange registration in app_load.inl.
        {"apple", {0.0110f, 0.111f, 0.258f, 0.000f}},
        {"orange", {0.0110f, 0.111f, 0.258f, 0.000f}},
        // -- THE AMMO COUNT, WHICH IS THIS TABLE'S FIRST NON-STACK ------
        //
        // (user 2026-09-18: "make sure to let me adjust the position of the
        // ammo text.")
        //
        // AND THE ANSWER TO THAT ASK IS THIS ROW PLUS THE [K] CARD that was
        // already there: the gun's badge is drawn by setStackBadge like
        // every other, so the four sliders on that card are its four
        // numbers, and "bake" copies the line to paste back in here. There
        // was nothing to build.
        //
        // IT CANNOT TAKE THE DEFAULTS. Everything else in this table is
        // held near the middle of the view; the rifle's anchor is 72 cm to
        // the RIGHT of the eye and 91 cm in front of it, which at this
        // engine's field of view is most of the way to the edge of the
        // frame already. StackCfg's own `across` of +0.100 puts the number
        // past it -- a badge nobody can see, which reads as a badge that is
        // not being drawn.
        //
        // So it goes back the other way -- LEFT, along the view, and only
        // a little up. Bigger than a stack count too: this one is read
        // while something is shooting back.
        //
        // THE TWO WRONG ANSWERS, BOTH RENDERED, because the trade here is
        // not obvious and the second one looks like the fix for the first:
        //
        //   across -0.450, up 0.250 -- reads perfectly at rest and the
        //     RECEIVER EATS IT under automatic fire. The gun is thrown 9 cm
        //     up and 22 cm back a round (kRecoilUpVox, kRecoilBackVox), and
        //     coming 22 cm nearer the eye is what does it: the badge is at
        //     the gun MID-DEPTH, so the model swells around it.
        //   across -0.500, up 0.400 -- clears the gun in every pose, by
        //     lifting the number off the grass and ONTO THE SKY, where
        //     white ink at kStackNits is a ghost. The room labels already
        //     carry this measurement: "the same ink that beat a wall lost
        //     to a cloud". A badge you cannot read is not a badge.
        //
        // LEFT rather than UP is what satisfies both. At -0.650 the number
        // is left of the gun s far end -- which is its leftmost edge on
        // screen, and the only part of it that reaches this far in -- and
        // stays over the grass, where the ink wins.
        // THE USER'S BAKE (2026-09-18), off the [K] card. It is back on the
        // RIGHT of the hand -- across is positive again -- and higher than
        // either of the two cuts above; the sky note still applies to
        // anything much taller than this.
        // ...AND MOVED IN AGAIN (the user's bake off the [K] card, 2026-11-09): across 0.145 -> 0.027, nearer the gun
        // ...AND EVERY GUN'S NUMBER 25% SMALLER (user 2026-11-09: "make the ammo number next to gun 25% smaller"): the cell x0.75
        {"assault rifle", {0.01125f, 0.027f, 0.338f, 0.000f, 0.000f}},
        // THE HUNTING RIFLE'S, the user's bake off the [K] card (2026-09-29),
        // with the fifth number -- `along` -- they asked for to slide it down
        // the gun's length.
        {"hunting rifle", {0.00825f, -0.185f, -0.102f, 0.000f, -0.624f}},
        // THE PISTOL'S IS THE USER'S BAKE (2026-09-18), off the [K] card,
        // and it sits closer in and lower than anything derived would have
        // put it. What was derived first, and why it is worth keeping the
        // reasoning even though the numbers moved:
        //
        //   across  is an offset from the model's OWN half width (0.5 * sx *
        //           VOXEL_M), and the pistol's shared box is 5 voxels wide
        //           against the rifle's 3, so equal numbers are not equal
        //           places. 0.045 was tried and left the badge 4.5 cm off
        //           the slide -- at 0.9 m the model ate the left half of the
        //           glyph and it rendered as three white bars.
        //   up      has to clear the gun's own BOX, not match the rifle's
        //           height: 0.238 put it a centimetre UNDER the top of the
        //           pistol's box and the near block cut the corner off it.
        //
        // If a number here ever renders as part of a glyph, it is one of
        // those two collisions and not a font bug.
        {"pistol", {0.01125f, 0.028f, 0.272f, 0.000f}},
        // THE PENCIL'S, the user's bake off the [K] card (2026-10-12)
        {"pencil", {0.0110f, 0.187f, 0.329f, 0.000f, 0.000f}},
        // THE LOG'S (the "campfire" tool), the user's bake off the [K] card (2026-12-07)
        {"campfire", {0.0110f, 0.124f, 0.210f, 0.000f, 0.000f}},
    };
    return t;
}

// THE AMMO COUNT IN THE MODERN TEXT (user 2026-11-20: "the ammo counter for example is still using the old pixel text... use
// the new modern text"): setStackBadge works out where the gun's number stands -- the [K] card's place beside the hand, its
// pop -- and, instead of the pixel hologram, leaves it here, projected to the screen; drawConsoleBox (app_hud.cpp) draws it
// in the panel's face (Jost), the same size on screen the hologram number was
char gAmmoText[16] = {};
bool gAmmoLeft = false;   // (its left end at the point -- the mph; else centred -- the gun's count)
float gAmmoX = 0.0f, gAmmoY = 0.0f, gAmmoPx = 0.0f;   // (the screen point, its height in pixels -- of the frame's display)
double gAmmoAtMs = -1.0;                             // (the sim time it was last set: drawn while fresh)

void ForestApp::setStackBadge() {
    V2Holo &h = tracer_.holo[kHoloHand];
    h = V2Holo{};
    // NOTHING IN THE ROOM. The panel owns the screen there and a number
    // hanging in front of it is the hand intruding on a menu.
    // ...AT THE WHEEL, THE SPEED INSTEAD (user 2026-11-12: "create a mph next to the car. render it like you render the gun
    // ammo count" + "put it to the right of the car" + "same size"): the same badge -- holoSetWord, the label's ink at the
    // gun's brightness -- reading "<n> mph", hanging just right of the car's body at its roof, facing you; its cell scaled
    // by how far it is against how far the hand's number is, so it is the ammo count's size on the screen
    if (car_.on && car_.shown && !pauseOpen_ && !menuOpen_ && !cinema_) {
        int gunTool = -1;
        for (int i = 0; i < held_.count() && gunTool < 0; ++i)
            if (isGun(i)) gunTool = i;
        const StackCfg &gc = stackOf(gunTool);
        const float ya = car_.yaw;
        const Vec3 carRight(-std::cos(ya), 0.0f, std::sin(ya));   // (player/app_car.cpp's vehicleBasis, level)
        // (a plane's beside its body, not past its wing tip -- user 2026-11-14: "bring the mph closer to the jet")
        // (a SMALL boat's -- the canoe's, under 1.5 m tall -- close by its gunwale: 0.25 m off its side, ~0.35 m over its rim;
        //  user 2026-11-28: "put the mph closer to the canoe" -- the sailboat's 0.6 m out and 1.8 m up hung far off it)
        const bool smallBoat = carSpec_.boat() && carSpec_.halfTall < 1.5f;
        const float side = carSpec_.plane() ? carSpec_.halfWide * 0.45f + 0.3f : carSpec_.halfWide + (smallBoat ? 0.25f : 0.6f);
        // (a boat's by its deck, not up its mast -- the sailboat's box stands 17 m tall)
        const Vec3 at = car_.pos + carRight * side +
                        Vec3(0.0f, smallBoat ? carSpec_.bodyUpVox * VOXEL_M + carSpec_.halfTall + 0.35f
                                   : carSpec_.boat() ? 1.8f : carSpec_.bodyUpVox * VOXEL_M + carSpec_.halfTall * 1.1f, 0.0f);
        constexpr float kHandM = 1.8f;   // (the hand's number's size on screen: 0.45 came out ~4x the ammo count)
        const float distM = std::max(0.5f, length(at - pos_));
        // (the plane's a quarter smaller -- user 2026-11-12: "make the number on the plane 25% smaller")
        // (...and both a quarter smaller again -- user 2026-11-14: "make the mph 25% smaller next to the plane and car")
        const float cellM = gc.cell * distM / kHandM * (carSpec_.plane() ? 0.75f : 1.0f) * 0.75f;
        char word[16];
        const int mph = int(std::lround(std::fabs(car_.speed) * 2.23694f));
        std::snprintf(word, sizeof(word), "%d mph", mph);
        // (THE MPH IN THE MODERN TEXT TOO -- user 2026-11-20, after the ammo count: "same goes for the mph next to a
        //  vehcicle": `at` projected to the screen as the gun's number is, its left end there (it starts beside the car),
        //  drawn in Jost by drawConsoleBox; the pixel hologram and its rolling digits are gone -- in git before 11-20)
        {
            const Vec3 fw = forward(), rt = camRight(), up = camUp();
            const Vec3 v = at - pos_;
            const float z = dot(v, fw);
            const ImVec2 ds = ImGui::GetIO().DisplaySize;
            if (z > 0.05f && ds.y > 0.0f) {
                const float halfH = tanf(viewFov() * PI / 360.0f), halfWs = halfH * ds.x / ds.y;
                gAmmoX = 0.5f * ds.x * (1.0f + dot(v, rt) / (z * halfWs));
                gAmmoY = 0.5f * ds.y * (1.0f - dot(v, up) / (z * halfH));
                // (25% larger -- user 2026-11-20: "make the text next to the vehcles 25% larger")
                gAmmoPx = std::clamp(1.25f * 7.0f * cellM / (z * halfH) * 0.5f * ds.y, 14.0f, 150.0f);
                std::snprintf(gAmmoText, sizeof gAmmoText, "%s", word);
                gAmmoLeft = true;
                gAmmoAtMs = simMs_;
            }
        }
        (void)mphRollMs_, (void)mphRollLast_, (void)mphRoll_;
        return;
    }
    if (pauseOpen_ || menuOpen_ || cinema_ || !held_.ready() || !held_.shown) return;
    // ...NOR IN THE OUTSIDE VIEWS (user 2026-10-14: "remove the stack count from the hand held items in 3rd person"):
    // F5's behind and front views show the body holding the item -- the count is first person's only
    if (view_ != 0) return;
    if (car_.on) return;   // (...nor at the car's wheel: nothing in the hand -- player/app_car.cpp)
    if (editOn_) return;   // (...nor in the map editor: no gun -- player/app_mapedit.cpp)
    // -- THE GUN ON SCREEN, NOT THE ONE ON ORDER --------------------
    //
    // (user 2026-09-19: "when switching weapons in the fps mode, the ammo
    //  count number doesnt transition correctly over to the next gun".)
    //
    // A SWAP IS TWO PHASES and `selected()` is already the SECOND gun for
    // the whole of the first -- see HeldItem::drawnTool, which is what the
    // model and the transform have used since the swap animation landed.
    // This line did not move with them, so for the 130 ms the rifle spends
    // being lowered the number beside it was the PISTOL's six, hanging off
    // the rifle at the pistol's badge offset (stackOf(sel) below is keyed
    // on the same index).
    //
    // Reading the drawn tool makes the count a property of the thing you
    // can see: twenty rides the rifle down, six comes up with the pistol.
    const int sel = held_.drawnTool();
    if (sel < 0) return;
    const Tool &t = held_.tool(sel);
    // -- THE GUN COUNTS ROUNDS, NOT COPIES OF ITSELF --------------------
    //
    // (user 2026-09-18: "put a number next to the assault rifle just like
    // the stacked number on hand held items. this is to count the guns
    // ammo.")
    //
    // THE SAME BADGE, A DIFFERENT NUMBER -- and "the same badge" is the
    // whole of the ask. It is drawn by the same call, in the same glyphs,
    // out of the same per-tool row of four numbers, so the [K] card that
    // places a stack count places this too and there is nothing new to
    // tune, bake or keep in step. What differs is three lines: where the
    // number comes from, that it has no "x" in front of it, and that it is
    // shown at one and at zero.
    //
    // AN AMMO COUNT IS NOT A STACK COUNT and the two rules it does not
    // share say why. A stack hides below two, because "x1" beside an axe is
    // noise -- but a gun with ONE round left is the most worth saying. And
    // a stack turns gold at its cap; a full magazine is the ordinary state
    // of a gun and colouring it would make twenty the thing that catches
    // the eye rather than two.
    // EITHER GUN (user 2026-09-18, the pistol). isGun and gunAmmoOf are the
    // same two lookups the trigger uses, so the number beside the hand and
    // the number the trigger spends can never be different numbers.
    const bool gun = isGun(sel);
    // FORCED WHILE THE PANEL IS OPEN, so there is something to aim the
    // sliders at -- almost everything in the kit sits at one. A gun needs
    // no such help: its number is always up.
    const int n = gun ? gunAmmoOf(sel)
                      : ((stackPanelOpen_ && stackPanelForce_) ? maxi(2, t.stack) : t.stack);
    // -- THE POP IS ARMED ABOVE THE BADGE'S OWN CUT-OFF -----------------
    //
    // (user 2026-09-15: "have the stack 'pop up' as well. a smooth pop up
    // animation".)
    //
    // A BADGE ONLY EXISTS FROM TWO UP, and that is exactly why this cannot
    // live below the return. Tracked there, the count 1 is never seen --
    // so picking up the SECOND of something, which is the moment the number
    // first appears and the most worth announcing, would arrive as "a tool
    // I have no previous count for" and pass in silence.
    //
    // NOT ON THE FIRST SIGHT OF A TOOL, though: selecting a stack you were
    // already carrying is not a change to it, and popping there made every
    // scroll of the kit twitch. So the tool has to match as well as the
    // count having moved.
    // -- ...AND THE GUN ONLY POPS ON THE WAY UP -------------------------
    //
    // A stack pops on any change, because every change to one is an event:
    // you picked something up, or ate it. A magazine changes five times a
    // second while the trigger is down, and a badge that swells on every
    // round is a badge that is never still -- the flourish stops reading as
    // "look at this" and starts reading as a rendering fault.
    //
    // SO IT POPS WHEN THE ROUNDS COME BACK, which is the one moment worth
    // announcing and the moment the player is waiting on: 0 -> 20 at the
    // end of the reload, and nothing on the way down.
    if (n != stackPopN_ || sel != stackPopTool_) {
        if (n != stackPopN_ && sel == stackPopTool_ && (!gun || n > stackPopN_))
            stackPopT0_ = simMs_;
        stackPopN_ = n;
        stackPopTool_ = sel;
    }
    if (!t.carried) return;
    // SHOWN AT ONE AND AT ZERO FOR A GUN -- see the block above. An empty
    // magazine reading "0" for the length of the reload is the animation's
    // own caption, and it is how a player knows the gun is busy rather than
    // broken.
    if (!gun && n < 2) return;

    char word[8];
    // TWO CALLS RATHER THAN ONE WITH A CHOSEN FORMAT: a format string that
    // is not a literal is a /W4 warning in this build, and this tree
    // compiles warnings as errors.
    if (gun)
        std::snprintf(word, sizeof(word), "%d", n);
    else
        std::snprintf(word, sizeof(word), "x%d", n);
    // THE HAND'S OWN WORLD POINT -- the same three terms the Q drop uses.
    const Vec3 rt = camRight(), up = camUp(), fw = forward();
    const Vec3 hand =
        pos_ + rt * lastHeld_.cam.x + up * lastHeld_.cam.y + fw * lastHeld_.cam.z;
    // Half the model's own width, so a long item does not wear its number
    // over itself. The box is in the tool's voxels; VOXEL_M turns it into
    // metres, and the pose scale is already in lastHeld_.
    const StackCfg &cfg = stackOf(sel);
    // -- ...AND IT POPS WHEN IT CHANGES ---------------------------------
    //
    // (user 2026-09-15: "have the stack 'pop up' as well. a smooth pop up
    // animation".)
    //
    // A NUMBER THAT CHANGES SILENTLY IS A NUMBER YOU MISS. Picking up the
    // sixth of something rewrites one glyph in the corner of the hand and
    // nothing about the frame says it happened -- the same complaint the
    // gold at ten answered, one step earlier.
    //
    // ARMED ON THE CHANGE, NOT ON THE PICKUP, so every route to the count
    // is covered by construction: a walk-over absorb, a break that pays
    // out, a craft, a bite taken out of a stack of meat. There is no list
    // of ways to gain an item to keep in step with, because this watches
    // the number itself.
    //
    // sin(pi*u) IS THE CURVE: it leaves 1.0, reaches the full swell at the
    // halfway point and comes back to 1.0, so the badge never steps -- and
    // its slope at u=0 is steep, which is what separates a POP from a
    // throb. Scaling the CELL is the whole of it: holoSetWord derives the
    // word's origin from the cell, so the number grows about its own middle
    // rather than sliding off the hand.
    float cellM = cfg.cell;
    {
        const float u = float((simMs_ - stackPopT0_) * 0.001) / kStackPopSec;
        if (u >= 0.0f && u < 1.0f) cellM *= 1.0f + kStackPopSwell * sinf(PI * u);
    }
    const float halfW = 0.5f * float(t.sx) * VOXEL_M + cfg.across;
    const Vec3 at = hand + rt * halfW + up * cfg.up + fw * cfg.along;
    // (A GUN'S NUMBER IN THE MODERN TEXT, not the hologram -- see gAmmoText: the point projected as the tracer's camera
    //  does (render/camera.h: halfH = tan(fov/2)), its size the hologram's 7-cell glyph height at that distance)
    if (gun) {
        const Vec3 v = at - pos_;
        const float z = dot(v, fw);
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        if (z > 0.05f && ds.y > 0.0f) {
            const float halfH = tanf(viewFov() * PI / 360.0f), halfWs = halfH * ds.x / ds.y;
            gAmmoX = 0.5f * ds.x * (1.0f + dot(v, rt) / (z * halfWs));
            gAmmoY = 0.5f * ds.y * (1.0f - dot(v, up) / (z * halfH));
            // (25% larger -- user 2026-11-20: "make the ammo number size 25% larger")
            gAmmoPx = std::clamp(1.25f * 7.0f * cellM / (z * halfH) * 0.5f * ds.y, 14.0f, 150.0f);
            std::snprintf(gAmmoText, sizeof gAmmoText, "%s", word);
            gAmmoLeft = false;
            gAmmoAtMs = simMs_;
        }
        return;
    }
    // THE TILT IS A ROLL OF THE PAGE, not of the glyphs: holoSetWord takes
    // the two axes the word is laid out on, so turning both of them in
    // their own plane turns the whole number. v1's `tilt` is the same
    // quantity -- its default is -0.26, a slight lean, and this starts at
    // zero because a world-space label has the model's own perspective on
    // it already.
    const float c = cosf(cfg.tilt), sn = sinf(cfg.tilt);
    const Vec3 rt2 = rt * c + up * sn;
    const Vec3 up2 = up * c - rt * sn;
    // -- GOLD AT THE CAP (user 2026-09-15: "have 10x be the max stacked
    //    item number just like in v1. make the text turn gold when its
    //    maxed at 10") ------------------------------------------------
    //
    // The cap was already v1's ten -- HeldItem::kStackMax, and HeldItem::take
    // clamps to it -- so the only thing missing was being TOLD. A number
    // that stops climbing and says nothing reads as a bug in the counter.
    //
    // The same warm gold the sparks settled on, at the label's own
    // brightness: this is a colour, not a second light.
    // A FULL MAGAZINE IS NOT A CAPPED STACK. The gold says "this will not
    // go any higher", which is news about a stack and is the normal state
    // of a gun -- see the block above.
    const bool full = !gun && n >= HeldItem::kStackMax;
    // -- AND THE GUN S NUMBER IS BRIGHTER --------------------------------
    //
    // kStackNits is 3.0, which was settled for a number that hangs beside
    // the hand over the ground. An ammo count follows the gun wherever it
    // is pointed -- up a wall, into a doorway, at the SKY -- and the room
    // labels have already measured what happens to white ink up there:
    // "the same ink that beat a wall lost to a cloud". kLabelNits is 4.0
    // for exactly that reason and is the right lamp for this one too.
    const float nits = gun ? kLabelNits : kStackNits;
    const float3 tint = full ? float3(nits * 1.00f, nits * 0.78f, nits * 0.22f)
                             : float3(nits, nits, nits);
    holoSetWord(h, word, float3(at.x, at.y, at.z), float3(rt2.x, rt2.y, rt2.z),
                float3(up2.x, up2.y, up2.z), cellM, tint);
}

// -- THE SETTINGS IN THE WORLD (user 2026-10-07: "experiment with turning the
//    sound slider from the 2D UI into the 3D UI ... give me a white voxel to slider
//    up and down. make the bar also out of voxels and make it gold. display the
//    sound number above the white voxel slider knob. when in the y settings menu,
//    when pressing \ toggles"; then "add the master, ambient, sfx, and footsteps to
//    the new ui menu. stack the sliders on top of eachother", "give the sliders
//    some motion sway. some smoooth motion sway"; then "give me sliders for the
//    controls put them to the left of the sound sliders. then align everything in
//    the middle. with controls put the time of day slider as well. label it as just
//    time", "let me using the in game cursor, not the html cursor" and "on the right
//    side of the slider ... make the voxels 50% transparent and dark grey. it needs
//    to read like glass. while the left side is still gold") ----------------------
//
// SEVEN ROWS IN TWO COLUMNS: controls (sensitivity, fov, time) on the left, sound
// (master, ambient, sfx, footsteps) on the right, the block centred across the view
// and both columns centred on the eye's level. Each row is a metre of voxels lying
// across the view -- low left, high right -- with its white voxel knob a voxel
// nearer you. Left of the knob the voxels are the gold gradient (whole voxels: the
// gold model is built at every length); right of it they are dark GLASS, which the
// trace cannot draw, so the tone map does (tracer_.glass, see V2Glass). Over each
// knob its value -- 0..100 for the sound rows, the 2D rows' own numbers for the
// rest -- and the row's name to its right.
//
// IT STANDS LIKE THE PAUSE PANEL: its heading is taken flat as it appears and kept
// (setFlat_), and it walks with you 2.4 m out at eye level. So the view moves over
// it, and the CROSSHAIR is the pointer: the row under it lights gold, a left press
// grabs it, and while the button is held the crosshair's place along the row IS the
// value. Hit-testing reads the rows' REST positions, so a drag never chases the sway
// (each row floats a centimetre or so and rolls a fraction of a degree, each on its
// own slow phase). The knob stops over one of the bar's ten voxels, and the value
// and its number are that stop's.
//
// THE NUMBER AND THE NAME ARE RIGHT OF THE BAR, in that order.
// THE HOVER, a row at a time (user 2026-10-07: "when the cursor hovers over the
// slider, make the slider hover smoothly"): 0 at rest, 1 lifted, eased. File scope
// so the live reload could add it (blink refuses a new static inside a function).
// THE MENUS' GOLD INK, (1, .72, .25) at the labels' level -- and 20% darker than that
// (user 2026-10-07: "make the gold text 20% darker"). Every gold word reads it; the
// tone map's own gold (a hovered line, a switch's word) is taken off the tint's
// brightness, so it follows.
static float3 goldInk() {
    constexpr float k = 0.8f * 4.0f;   // ForestApp::kLabelNits (private) is 4
    return float3(k, k * 0.72f, k * 0.25f);
}

static float gSliderLift[kSliderRows] = {};

// THE SWITCHES (user 2026-10-07: "put this icon underneath the sliders on the left.
// show a red voxel when off and a green voxel when on. display the icon above the
// voxel", then "add a fps, fullscreen, crosshair, extra info, voxels aligned next to
// the compass one ... put the icon above the corresponding word" and "also add a
// coords button") -- since moved into the left column's empty bottom cell, the words
// taken away and the icons halved: compass, fps, fullscreen, crosshair, extra info,
// coords. Each is an icon over a voxel, red off and green on; a left click on either
// flips it. The icons are a table in Tonemap.cs.slang (kToggleIcon) drawn from one
// slot -- a dropped-stack badge's, which setDropBadges clears every frame the menu
// is open. The voxels are REAL, lit like the gold (World::publishSwitches).
static constexpr int kToggles = kSwitchSlots;
// ...OF WHICH FIVE SHOW (user 2026-10-07: "combine the compass and the coords into one
// button ... then remove the earth voxel from the menu"): the compass switch is gone and
// the coords one (map pin) turns BOTH on and off. kShownId is each one's icon and action.
// ...AND FOUR since the extra info one went too (user 2026-10-07: "remove the info from
// the ui" -- opt_.extraInfo keeps its saved value, off by default)
// ...AND THREE since the coords + compass one went (user 2026-11-17: "remove the coords from my screen along with the
// compass at the top" -- neither is drawn now; F3 still shows the coordinates)
static constexpr int kShown = 3;
static const int kShownId[kShown] = {1, 2, 3};   // fps, fullscreen, crosshair
// each switch voxel's hover, 0 at rest and 1 lifted, eased like gSliderLift
static float gToggleLift[kToggles] = {};
// the keybind list's lifted line and how far up it is, 0..1 -- see the list below
static float gKeyLift = 0.0f;
static int gKeyLiftLine = -1;
// THE ESC MENU, CARRIED (user 2026-10-19: "have it where on the esc menu, the player can left click and drag on empty
// space to drag the ui around"): a left press on nothing -- no ball, slider, switch or keybind line under the crosshair
// -- takes hold of the whole menu, and while it is held the menu turns with the view and rises and falls with it, so it
// stays where you grabbed it on the screen; letting go leaves it there. Every part is laid off the two flat headings
// (setFlat_, panelFlat_) and gMenuLift, so turning those IS the drag. A fresh ESC opens it in front of you again.
static bool gMenuDrag = false;
static bool gMenuHover = false;   // last frame: something of the menu under the crosshair
static Vec3 gDragLook0, gDragSet0, gDragPanel0;
static float gDragPitch0 = 0.0f, gDragLift0 = 0.0f;
static float gMenuLift = 0.0f;   // metres, the whole menu up (+) or down
extern int gButtonOnly;   // (world_arcade.cpp: >= 0, only that button -- the Esc compass alone)
extern bool gBarrelColsOff;   // (player/app_mapedit.cpp: the barrels' hitboxes left out of walkWorld while true)
static Vec3 turnY(const Vec3 &v, float c, float sn) { return Vec3(v.x * c + v.z * sn, v.y, v.z * c - v.x * sn); }

void ForestApp::tickVolume3d() {
    // V2_SETTINGS3D=1: a TEST knob -- open in the 3D layout, so a headless
    // --menu --shot-ui can photograph it without a keypress
    static const bool kForce3d = std::getenv("V2_SETTINGS3D") != nullptr;
    if (kForce3d && !volShown_ && menuOpen_) settings3d_ = true;
    // (WITH THE PAUSE PANEL TOO since 2026-10-07 -- its settings tool opens this
    // layout, and the panel steps aside for it)
    const bool show = menuOpen_ && settings3d_ && !cinema_;
    if (!show) {
        volDragRow_ = -1;
        volAimRow_ = -1;
        if (volShown_) {
            world_.publishVolumeSliders(false, nullptr, 0);
            world_.publishSwitches(false, nullptr, nullptr, 0, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1));
            for (int i = 0; i < kHoloMenus; ++i) tracer_.holo[kHoloMenu0 + i] = V2Holo{};
            for (int i = 0; i < kGlassCraft0; ++i) tracer_.glass[i] = V2Glass{};   // (its rows' only: the crafting grid keeps its own)
        }
        volShown_ = false;
        return;
    }
    // THE HEADING, taken flat the frame the panel appears -- pitch dropped, as the
    // pause panel drops it -- and kept
    // (2026-10-12 it went with the camera, SHIFT pinning it -- then the user 2026-10-13: "when pressing esc for the
    //  menu, remove the shift mechanic. like it was before": the flat heading of the open, kept)
    if (!volShown_) {
        const Vec3 f = forward();
        const float fl = sqrtf(f.x * f.x + f.z * f.z);
        setFlat_ = (fl > 1e-3f) ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, -1.0f);
    }
    // THE DRAG (see gMenuDrag): held from a press on nothing, the headings turned by the view's own turn since
    {
        const Falcor::InputState &dIn = getInputState();
        const bool held = looking_ && pauseOpen_ && dIn.isMouseButtonDown(Input::MouseButton::Left);
        const Vec3 f = forward();
        const float fl = sqrtf(f.x * f.x + f.z * f.z);
        const Vec3 look = fl > 1e-3f ? Vec3(f.x / fl, 0.0f, f.z / fl) : setFlat_;
        if (!held) gMenuDrag = false;
        else if (!gMenuDrag && dIn.isMouseButtonClicked(Input::MouseButton::Left) && volDragRow_ != -2 && !gMenuHover &&
                 btnPend_ < 0 && buttonUnderCrosshair() < 0) {
            gMenuDrag = true;
            gDragLook0 = look, gDragSet0 = setFlat_, gDragPanel0 = panelFlat_;
            gDragPitch0 = pitch_, gDragLift0 = gMenuLift;
        }
        if (gMenuDrag) {
            // the turn from the heading at the press to the heading now, about the vertical
            const float c = dot(gDragLook0, look), sn = gDragLook0.z * look.x - gDragLook0.x * look.z;
            setFlat_ = normalize(turnY(gDragSet0, c, sn));
            panelFlat_ = normalize(turnY(gDragPanel0, c, sn));
            panelInto_ = panelFlat_;
            panelRight_ = normalize(cross(panelFlat_, panelUp_));
            const float kDeg = 0.017453293f;
            gMenuLift = clampf(gDragLift0 + kPanelReachM * (tanf(clampf(pitch_, -60.0f, 60.0f) * kDeg) -
                                                             tanf(clampf(gDragPitch0, -60.0f, 60.0f) * kDeg)),
                               -2.0f, 2.0f);
        }
    }
    // (the camera's up for that forward: camRight's rule, then right x forward)
    const Vec3 F0 = setFlat_, U = cross(normalize(cross(F0, Vec3(0.0f, 1.0f, 0.0f))), F0);
    const Vec3 R0 = normalize(cross(F0, U));   // forward x up is the player's right -- see setRoomOpen
    const float dt = clampf(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    // -- THREE PARTS NOW (user 2026-10-07: "put the current esc menu in the middle, the
    //    sliders on the left side and the keybinds on the right side. make sure the
    //    sliders are tilted as well", then "make sure that the main menu is pushed back
    //    to match the distance of the slider menu"): the pause panel's balls stand in
    //    the middle, 3 m out (kPanelReachM), and the sliders and the keybind list are
    //    two WINGS either side of them -- each starting kWingX off centre at that same
    //    3 m and turned 45 degrees in about the vertical, so its outer end comes round
    //    toward you. Everything the sliders do below is written in THEIR wing's frame:
    //    R runs along the wing (right, and away), F is its forward (into the face),
    //    and `centre` is its inner edge. The keybind list builds its own (see there).
    constexpr float kWingX = 1.75f, kWingD = 3.0f, kWingC = 0.70710678f;
    const Vec3 R = R0 * kWingC + F0 * kWingC;
    const Vec3 F = F0 * kWingC - R0 * kWingC;
    const Vec3 centre = player_.eyePosition() + F0 * kWingD - R0 * kWingX + Vec3(0.0f, gMenuLift, 0.0f);
    const float barLen = float(kVolBarVox) * VOXEL_M;
    const float travel = barLen - VOXEL_M;   // the knob's centre, one end voxel to the other
    const float cell = 0.016f;
    const float glyph = float(kHoloAdvance) * cell;

    // THE ROWS, on the 2D rows' own ranges; col 0 is controls, 1 is sound
    float hours = clock_.tday * 24.0f;
    struct Row {
        const char *name;
        float *v;
        float lo, hi;
        int col;
        bool sound;
    };
    const Row rows[kSliderRows] = {
        {"sensitivity", &opt_.sensitivity, 0.02f, 0.154f, 0, false},
        {"fov", &fov_, 10.0f, 100.0f, 0, false},
        {"time", &hours, 0.0f, 24.0f, 0, false},
        // (ONE COLUMN since the wings, 2026-10-07: the sound rows sit under the
        // controls, so col is 0 for all seven)
        {"master", &opt_.volume, 0.0f, 1.0f, 0, true},
        {"ambient", &opt_.ambience, 0.0f, maxf(0.05f, defaults::kAmbience * 2.0f), 0, true},
        {"sfx", &opt_.sfx, 0.0f, 2.0f, 0, true},
        {"footsteps", &opt_.footsteps, 0.0f, maxf(0.05f, defaults::kFootsteps * 2.0f), 0, true},
    };

    // -- THE TWO COLUMNS, CENTRED AS ONE BLOCK: a column is its bar and, beside it,
    //    the number (user 2026-10-07: "put the text of the sliders on the right side,
    //    on the right side of the sliders"); the NAME is centred over the bar (user
    //    2026-10-07: "put the master, sfx, footsteps, etc, text in the middle top of
    //    the slider ... do that for all the names"). The number has room for the
    //    column's widest ("0.087" / "10:40" on the left, "100" on the right). Rows
    //    0.40 m apart so a name clears the bar above it.
    // (0.34 since the seven rows became one column -- a name still clears the bar
    // above it by ~4 cm)
    const float rowGap = 0.34f, colGap = 0.40f, nameGap = 0.10f;
    const int numGlyphs[2] = {5, 3};
    int nIn[2] = {0, 0};
    for (const Row &w : rows) ++nIn[w.col];
    const float colW0 = barLen + nameGap + glyph * float(numGlyphs[0]);
    const float colW1 = barLen + nameGap + glyph * float(numGlyphs[1]);
    const float left0 = -0.5f * (colW0 + colGap + colW1);
    // ...MIRRORED ON THE LEFT (user 2026-10-07: "on the left colum sliders, put the
    // text on the left side, not the right side"): controls is name, number, bar --
    // right-aligned against its bar -- so the two columns' bars meet in the middle
    // ...AND IN THE WING the one column's bars end 10 cm short of its inner edge
    // (x = 0, `centre`), the numbers and names out beyond them
    (void)left0;
    const float barMidX[2] = {-(0.10f + 0.5f * barLen), 0.0f};
    float restX[kSliderRows], restY[kSliderRows];
    {
        int k[2] = {0, 0};
        for (int r = 0; r < kSliderRows; ++r) {
            const int c = rows[r].col;
            restX[r] = barMidX[c];
            // ONE GRID OF ROWS FOR BOTH COLUMNS, filled from the top (user 2026-10-07:
            // "align the left and right columns. the sliders should be flush, meaning
            // that the lowest slider is going to be blank") -- the shorter column
            // leaves its bottom row empty; the grid is centred on the eye's level
            const int tallest = maxi(nIn[0], nIn[1]);
            restY[r] = rowGap * (0.5f * float(tallest - 1) - float(k[c]++));
        }
    }

    // -- THE AIM: the crosshair's ray against the panel's plane, the rows at rest
    volAimRow_ = -1;
    float aimX = 0.0f, aimY = 0.0f;
    bool aimed = false;
    {
        const Vec3 d = Camera::direction(yaw_, pitch_);
        const float dn = dot(d, F);
        if (looking_ && dn > 0.05f) {
            const float t = dot(centre - pos_, F) / dn;
            if (t > 0.0f) {
                const Vec3 h = pos_ + d * t - centre;
                aimY = dot(h, U);
                aimX = dot(h, R);
                aimed = true;
                for (int r = 0; r < kSliderRows; ++r)
                    if (fabsf(aimY - restY[r]) < 0.5f * rowGap && fabsf(aimX - restX[r]) < 0.5f * barLen + 0.10f)
                        volAimRow_ = r;
            }
        }
    }

    // -- THE SWITCHES' ROW: under the grid's bottom row, the icons, then the
    //    voxels; item i is the band [x0 + i * pitch, + pitch)
    // (user 2026-10-07: "remove the text on the single voxels. shrink the icon ... in
    // half") -- no words now, so the icons (5 mm cells, half the 10 they were) sit
    // straight over their voxels and the row closes up from 0.64 m -- to 0.40, then
    // half that ("decrease the space between them in half") -- and then INSIDE THE
    // BAR'S LENGTH ("keep the single voxels within the length of the sliders"): the
    // end voxels flush with the bar's ends, the rest evenly between (0.18 m)
    const float togPitch = (barLen - VOXEL_M) / float(kShown - 1), iconCell = 0.005f;
    // IN THE LEFT COLUMN'S EMPTY BOTTOM CELL (user 2026-10-07: "now put all of that
    // in the left colum on the bottom"): the voxels lie where that row's bar would,
    // the icons over them, the row centred under the left column's bars
    const int gridRows = maxi(nIn[0], nIn[1]);
    const float voxY = rowGap * (0.5f * float(gridRows - 1) - float(nIn[0]));
    const float iconTop = voxY + 0.5f * VOXEL_M + 0.04f + 24.0f * iconCell;
    const float togX0 = barMidX[0] - 0.5f * togPitch * float(kShown);
    int togAim = -1;
    if (volAimRow_ < 0 && volDragRow_ < 0 && aimed && aimY < iconTop + 0.03f && aimY > voxY - VOXEL_M) {
        const int i = int(floorf((aimX - togX0) / togPitch));
        if (i >= 0 && i < kShown) togAim = i;
    }
    gMenuHover = volAimRow_ >= 0 || togAim >= 0 || keyAimLine_ >= 0 || volDragRow_ >= 0;   // (the key line's is last frame's)

    // -- THE DRAG: a left press grabs the row under the crosshair (-2 is the press
    //    that only took the mouse back -- see onMouseEvent -- and grabs nothing)
    const Falcor::InputState &in = getInputState();
    // ...or flips the switch under it (saved with the rest when the menu closes)
    if (togAim >= 0 && looking_ && in.isMouseButtonClicked(Input::MouseButton::Left) && volDragRow_ != -2) {
        switch (kShownId[togAim]) {
        case 0: opt_.compass = !opt_.compass; break;
        case 1: opt_.showFps = !opt_.showFps; break;
        case 2:
            opt_.fullscreen = !opt_.fullscreen;
            applyFullscreen(opt_.fullscreen);
            break;
        case 3: opt_.crosshair = !opt_.crosshair; break;
        case 4: opt_.extraInfo = !opt_.extraInfo; break;
        default: {   // the compass and the coords, one switch
            const bool v = !(opt_.compass || showCoords_);
            opt_.compass = v;
            showCoords_ = v;
            break;
        }
        }
    }
    if (!(looking_ && in.isMouseButtonDown(Input::MouseButton::Left)))
        volDragRow_ = -1;
    else if (in.isMouseButtonClicked(Input::MouseButton::Left) && volDragRow_ != -2)
        volDragRow_ = volAimRow_;
    if (volDragRow_ >= 0 && aimed) {
        const Row &w = rows[volDragRow_];
        const float t = clampf((aimX - (restX[volDragRow_] - 0.5f * travel)) / travel, 0.0f, 1.0f);
        // THE KNOB STOPS OVER A VOXEL (user 2026-10-07: "have the slider knobs snap to
        // the 10cm grid" and "display the numbers accordingly") -- ten stops, and the
        // value IS the stop's. (This replaced the 0/25/50/100 snap points: of those,
        // only 0 and 100 are stops; the user chose ten voxels over a longer bar.)
        const int stop = mini(kVolBarVox - 1, maxi(0, int(t * float(kVolBarVox - 1) + 0.5f)));
        const float v = w.lo + (float(stop) / float(kVolBarVox - 1)) * (w.hi - w.lo);
        if (fabsf(v - *w.v) > 1e-5f) {
            *w.v = v;
            if (w.v == &hours) {
                clock_.tday = clampf(hours / 24.0f, 0.0f, 0.99999f);
                invalidate();
            } else if (w.v == &fov_) {
                invalidate();
            } else if (w.sound) {
                applyVolumes();
            }
        }
    }

    // -- THE ROWS, PLACED: gold to the knob, glass from it on, the knob, then right
    //    of the bar the number and the name
    swayClock3d_ += dt;
    const float tS = swayClock3d_;
    const float3 white(kLabelNits, kLabelNits, kLabelNits);
    const float3 gold = goldInk();
    (void)white;   // (no white text left in this menu -- 2026-10-07)
    World::SliderRow pose[kSliderRows];
    for (int r = 0; r < kSliderRows; ++r) {
        const Row &w = rows[r];
        const float ph = float(r);
        const float roll = 0.0105f * sinf(1.1f * tS + 1.3f * ph);   // ~0.6 degrees
        const Vec3 rr = R * cosf(roll) + U * sinf(roll), uu = U * cosf(roll) - R * sinf(roll);
        // THE ROW UNDER THE CROSSHAIR (or in the hand) LIFTS toward you and up a
        // little, easing in and out over ~0.12 s -- the bar, glass, knob and words all
        // hang off `mid`, so the whole row rises together. Hit tests stay on the rest
        // positions, so the lift never moves the target out from under the aim.
        const bool hover = r == volDragRow_ || (volDragRow_ < 0 && r == volAimRow_);
        gSliderLift[r] += ((hover ? 1.0f : 0.0f) - gSliderLift[r]) * (1.0f - expf(-dt / 0.12f));
        const float lift = gSliderLift[r] * gSliderLift[r] * (3.0f - 2.0f * gSliderLift[r]);
        const Vec3 mid = centre + R * (restX[r] + 0.008f * sinf(0.9f * tS + 1.7f * ph)) +
                         U * (restY[r] + 0.012f * sinf(1.3f * tS + 0.9f * ph) + 0.025f * lift) - F * (0.06f * lift);
        // THE STOP NEAREST THE VALUE (a value set elsewhere -- the 2D card, a flag,
        // the clock running -- shows at its nearest stop, and so does its number)
        const float t = clampf((*w.v - w.lo) / maxf(1e-6f, w.hi - w.lo), 0.0f, 1.0f);
        const int stop = mini(kVolBarVox - 1, maxi(0, int(t * float(kVolBarVox - 1) + 0.5f)));
        const float tq = float(stop) / float(kVolBarVox - 1);
        const float vq = w.lo + tq * (w.hi - w.lo);
        // ON THE GRID: over voxel `stop` of the bar, a voxel proud of it
        const Vec3 knob = mid + rr * (VOXEL_M * (float(stop) + 0.5f) - 0.5f * barLen) - F * VOXEL_M;
        // WHOLE VOXELS OF GOLD up to AND BEHIND the knob (user 2026-10-07: "make sure
        // to put gold behind the white knob"); right of it, glass
        const int g = stop + 1;
        const Vec3 left = mid - rr * (0.5f * barLen);
        // THE BAR ON ITS SIDE: its model stands up its own y, so y goes along the row
        // and x down it -- the same handedness as (rt, up, fw)
        pose[r] = {left + rr * (0.5f * VOXEL_M * float(g)), knob, uu * -1.0f, rr, F, g};
        const int n = kVolBarVox - g;
        const Vec3 gc = left + rr * (VOXEL_M * (float(g) + 0.5f * float(n)));
        // ...TRACED, BESIDE THE GOLD (user 2026-10-28: "the sliders transparent voxels do not look right sitting next to
        // solid voxels"): the glass run is voxels of the menus' dark glass in the camera's glass pass (World::
        // publishVolumeSliders, kMenuGlassFade), lit by the same sun -- the tone map's box over the picture is off
        pose[r].glass = gc, pose[r].glassN = n;
        tracer_.glass[r] = V2Glass{};

        char word[12];
        if (w.v == &hours) {
            const int mins = int(vq * 60.0f + 0.5f) % (24 * 60);
            std::snprintf(word, sizeof(word), "%d:%02d", mins / 60, mins % 60);
        } else if (w.v == &fov_) {
            std::snprintf(word, sizeof(word), "%d", int(vq + 0.5f));
        } else if (w.v == &opt_.sensitivity) {
            std::snprintf(word, sizeof(word), "%.3f", double(vq));
        } else {
            std::snprintf(word, sizeof(word), "%d", int(tq * 100.0f + 0.5f));
        }
        // ALL GOLD (user 2026-10-07: "can you make all the white text gold on the slider
        // settings") -- the aimed row shows by its lift, not its colour any more
        const float3 ink = gold;
        // holoSetWord takes the word's MIDDLE: half its glyphs out from the start
        const float numHalf = 0.5f * float(std::strlen(word)) * glyph;
        const float side = w.col == 0 ? -1.0f : 1.0f;   // controls' text is LEFT of its bar
        const Vec3 at = mid + rr * (side * (0.5f * barLen + nameGap + numHalf));
        holoSetWord(tracer_.holo[kHoloMenu0 + r], word, float3(at.x, at.y, at.z), float3(rr.x, rr.y, rr.z),
                    float3(uu.x, uu.y, uu.z), cell, ink);
        // THE NAME, CENTRED OVER THE BAR, its baseline nameGap above the bar's top --
        // the same 10 cm the number stands off the bar's end (user 2026-10-07: "give
        // more space between the slider and the name. same amount of space from the
        // slider and the number"). The word's box is centred, and its baseline is two
        // cells under the middle (the sixth row is the descender).
        const Vec3 lab = mid + uu * (VOXEL_M * 0.5f + nameGap + 2.0f * cell);
        holoSetWord(tracer_.holo[kHoloMenu0 + kSliderRows + r], w.name, float3(lab.x, lab.y, lab.z),
                    float3(rr.x, rr.y, rr.z), float3(uu.x, uu.y, uu.z), cell, ink);
    }
    // -- THE SWITCHES, DRAWN: the icon strip on the panel's plane and the voxels under
    //    it, bobbing together. The one under the crosshair has its icon in gold.
    {
        const bool byId[kToggles] = {opt_.compass,   opt_.showFps,   opt_.fullscreen,
                                     opt_.crosshair, opt_.extraInfo, opt_.compass || showCoords_};
        bool on[kShown];
        uint32_t ids = 0;
        for (int i = 0; i < kShown; ++i) {
            on[i] = byId[kShownId[i]];
            ids |= uint32_t(kShownId[i]) << (4 * i);
        }
        const uint32_t goldMask = togAim >= 0 ? 1u << togAim : 0u;
        const Vec3 base = centre + U * (0.012f * sinf(1.3f * tS + 0.9f * float(kSliderRows)));
        auto strip = [&](V2Holo &h, float mode, float top, float cellM) {
            h = V2Holo{};
            const Vec3 o = base + R * togX0 + U * top;
            h.org = float3(o.x, o.y, o.z);
            h.cell = cellM;
            h.right = float3(R.x, R.y, R.z);
            h.up = float3(U.x, U.y, U.z);
            h.count = uint32_t(kShown);
            h.pad0 = mode;
            h.pad1 = togPitch / cellM;
            h.tint = gold;   // (all the settings' text is gold -- see the rows)
            h.bits[0][0] = ids;
            h.bits[0][1] = goldMask;
        };
        strip(tracer_.holo[kHoloDrop0], 3.0f, iconTop, iconCell);
        // THE KEYBIND LIST, AT THE FAR RIGHT (user 2026-10-07: "on the furthest right
        // side I want you to create a keybind list out of text. this is all taking
        // place in the 3d menu") -- a column gap past the sound column's numbers,
        // its top level with the top row's names; keyBriefAll as a table in the tone
        // map (pad0 = 5, see keyCell), one line every nine 8 mm cells
        {
            V2Holo &k = tracer_.holo[kHoloDrop0 + 1];
            k = V2Holo{};
            // THE SLIDERS' OWN 16 mm CELL (user 2026-10-07: "make the keybind the same
            // text size as the other text"; 8 mm, then 10 mm for "25% larger", before it)
            const float keyCellM = 0.016f;
            // THE RIGHT WING (user 2026-10-07: the keybinds on the right of the pause
            // panel; "bring it in closer to the player and tilt it at a 45 degree angle"
            // before that): its inner edge kWingX right of centre at kWingD -- the
            // sliders' mirror -- the lines running right and toward you, its top a
            // little above eye level, bobbing with the sliders
            const float bob = 0.012f * sinf(1.3f * tS + 0.9f * float(kSliderRows));
            const Vec3 rk = R0 * kWingC - F0 * kWingC;
            // ...ITS MIDDLE AT EYE LEVEL (user 2026-10-07: "bring the keybind list to the
            // middle on the right side. it needs to come down a bit to be center") -- it
            // was hung from 0.70 m and, trimmed to eight lines, sat high
            int shownLines = 0;
            for (const KeyLine &l : kKeyList) shownLines += l.dev || (l.devBuild && opt_.playerBuild) ? 0 : 1;
            const float listTop = 0.5f * float(shownLines) * 9.0f * keyCellM;
            // THE LONGEST KEY SHOWN, one space off the '=' (keybinds.h keyLead) -- a line waiting for its key
            // ("press a key") does not move the list
            int longest = 0;
            for (const KeyLine &l : kKeyList)
                if (!l.dev && !(l.devBuild && opt_.playerBuild))
                    longest = std::max(longest, int((l.fixedKey ? std::string(l.fixedKey) : keyName(bindKey(l.act))).size()));
            const int lead = keyLead(longest);
            // (started earlier along its own line by the two characters the grey "=" added to the key column -- keybinds.h
            //  kKeyColChars 13 -> 15, 2026-10-18 -- so the actions stand where they always did, not off the screen's edge)
            const Vec3 o = player_.eyePosition() + F0 * kWingD + R0 * kWingX + U * (listTop + bob) + Vec3(0.0f, gMenuLift, 0.0f) -
                           rk * (float((kKeyColChars - 13 + lead) * kHoloAdvance) * keyCellM);
            k.org = float3(o.x, o.y, o.z);
            k.cell = keyCellM;
            k.right = float3(rk.x, rk.y, rk.z);
            k.up = float3(U.x, U.y, U.z);
            // THE LINES (user 2026-10-07: "seperate the dev keybinds from the player
            // keybinds"): the player's keys, then -- not in a player build -- a blank
            // line, "dev keys" and the developer's. A rebindable line shows the key it
            // is bound to, or "press a key" while it waits for one. lineAct is each
            // line's action, -1 where it is not rebindable.
            int lineAct[kKeyRowsMax];
            int nLines = 0;
            std::memset(tracer_.keyText, 0, sizeof(tracer_.keyText));
            auto putLine = [&](const std::string &key, const char *action, int act) {
                if (nLines >= kKeyRowsMax) return;
                char row[kKeyRowChars];
                keyLineRow(row, key.c_str(), action, lead);   // (key, the grey '=', action -- keybinds.h)
                for (int c = 0; c < kKeyRowChars; ++c) {
                    const uint32_t i = uint32_t(nLines * kKeyRowChars + c);
                    tracer_.keyText[i >> 2] |= uint32_t(keyCharCode(row[c])) << (8 * (i & 3));
                }
                lineAct[nLines++] = act;
            };
            // THE DEV KEYS ARE NOT LISTED (user 2026-10-07: "remove the dev keys from the
            // keybinds" / "keep them in memory") -- they stay in kKeyList, bound and
            // working; raise kDevShown to 2 to list them again under "dev keys"
            constexpr int kDevShown = 1;
            for (int dev = 0; dev < kDevShown; ++dev) {
                if (dev) {
                    if (opt_.playerBuild) break;
                    putLine("", "", -2);   // -2: not a key at all (no hover)
                    putLine("dev keys", "", -2);
                }
                for (const KeyLine &l : kKeyList) {
                    if (l.dev != (dev != 0)) continue;
                    if (l.devBuild && opt_.playerBuild) continue;   // (a developer's build's key: not in player.bat's list)
                    const std::string key = l.fixedKey ? std::string(l.fixedKey)
                                            : rebindAct_ == l.act ? std::string("press a key")
                                                                  : keyName(bindKey(l.act));
                    putLine(key, l.action, l.act);
                }
            }
            // HOVER, AND A CLICK TO REBIND (user 2026-10-07: "let the player hover over
            // the action text on the keybind menu. then when they are hovering, make
            // sure the text is hovering as well. then the player can select the text,
            // and type a new button to reset the keybind"): the crosshair's ray
            // against the list's own (turned) plane, a rebindable line's action text
            // under it. A click picks the line -- onKeyEvent takes the next key, Esc
            // gives up -- and a click anywhere else lets a waiting line go.
            keyAimLine_ = -1;
            if (looking_ && volAimRow_ < 0 && togAim < 0) {
                const Vec3 d = Camera::direction(yaw_, pitch_);
                const Vec3 n = cross(rk, U);
                const float dn = dot(d, n);
                if (fabsf(dn) > 1e-4f) {
                    const float t = dot(o - pos_, n) / dn;
                    if (t > 0.0f) {
                        const Vec3 h = pos_ + d * t - o;
                        const float ku = dot(h, rk) / keyCellM, kv = -dot(h, U) / keyCellM;
                        const int line = int(floorf(kv / 9.0f)), col = int(floorf(ku / float(kHoloAdvance)));
                        // THE WHOLE LINE, key and action (user 2026-10-07: "only the
                        // right side of the keybinds hovers. make the left side hover too")
                        // ...AND EVERY KEY LINE, fixed ones too (user 2026-10-07: "not all of
                        // them hover") -- only the gap and the "dev keys" heading do not
                        if (line >= 0 && line < nLines && lineAct[line] != -2 && col >= 0 && col < kKeyRowChars)
                            keyAimLine_ = line;
                    }
                }
            }
            if (looking_ && in.isMouseButtonClicked(Input::MouseButton::Left) && volDragRow_ != -2) {
                if (keyAimLine_ >= 0 && lineAct[keyAimLine_] >= 0) {
                    rebindAct_ = lineAct[keyAimLine_];
                } else if (keyAimLine_ >= 0) {   // a fixed line: it hovers, but its key stays
                    rebindAct_ = -1;
                    parrotNote_ = "that key can't be changed";
                    parrotNoteAtMs_ = simMs_;
                }
                else rebindAct_ = -1;
            }
            // THE LIFT: the line under the crosshair, or the one waiting for its key,
            // eases up and toward you like a slider row (the shader stands it off the
            // plane -- see keyText); it is drawn gold
            int want = keyAimLine_;
            for (int i = 0; i < nLines && rebindAct_ >= 0; ++i)
                if (lineAct[i] == rebindAct_) want = i;
            if (want >= 0 && want != gKeyLiftLine) {
                gKeyLiftLine = want;
                gKeyLift = 0.0f;
            }
            gKeyLift += ((want >= 0 ? 1.0f : 0.0f) - gKeyLift) * (1.0f - expf(-dt / 0.12f));
            if (want < 0 && gKeyLift < 0.01f) gKeyLiftLine = -1;
            const float e = gKeyLift * gKeyLift * (3.0f - 2.0f * gKeyLift);
            uint32_t eBits = 0;
            std::memcpy(&eBits, &e, sizeof(eBits));
            k.count = uint32_t(nLines);
            k.pad0 = 5.0f;
            k.pad1 = 9.0f;
            k.tint = gold;   // (all the settings' text is gold -- see the rows)
            k.bits[0][2] = gKeyLiftLine >= 0 ? uint32_t(gKeyLiftLine + 1) : 0u;
            k.bits[0][3] = eBits;
            k.bits[1][0] = want >= 0 ? uint32_t(want + 1) : 0u;
            k.bits[1][1] = 1u;   // keys in quit's red, actions in back's green -- see Tonemap's keyText tint
        }
        // THE VOXELS ARE REAL (user 2026-10-07: "make those voxels the same material as
        // the gold"): one-voxel bodies in the trace, lit and shadowed like the bars --
        // see World::publishSwitches. A voxel proud of the panel, as the knobs are;
        // the one under the crosshair lifts as a slider row does ("make the single
        // voxels hover as well when the cursor is hovering"), eased in gToggleLift.
        Vec3 at[kShown];
        for (int i = 0; i < kShown; ++i) {
            gToggleLift[i] += ((i == togAim ? 1.0f : 0.0f) - gToggleLift[i]) * (1.0f - expf(-dt / 0.12f));
            const float l = clampf(gToggleLift[i], 0.0f, 1.0f), e = l * l * (3.0f - 2.0f * l);
            at[i] = base + R * (togX0 + (float(i) + 0.5f) * togPitch) + U * (voxY + 0.025f * e) -
                    F * (VOXEL_M + 0.06f * e);
        }
        world_.publishSwitches(true, at, on, kShown, R, U, F);
    }
    world_.publishVolumeSliders(true, pose, kSliderRows);
    volShown_ = true;
}

// -- THE TELEPORT MENU AS 3D TEXT (user 2026-10-07: "replace the current teleport ui
//    with 3d text ui. just replace the current text with the new 3d text ui. make the
//    letters gold") ------------------------------------------------------------------
// The biomes' names, in gold, standing 3 m out in the world -- the keybind list's
// renderer (Tonemap.cs.slang pad0 = 5, gKeyText), so it is one slot and one text
// block. The crosshair is the pointer, the name under it lifts toward you, a click
// goes there. The settings' first slot carries it -- it only opens with the
// settings closed, and their slots are idle then.
// -- OPENED BY THE COMPASS, NOT [TAB] (user 2026-10-07: "when left clicking on the
//    compass show the teleport locations" / "remove the tab keybind") -- the pause
//    menu's compass (button 3, see pressButton) closes the menu and opens this; a
//    pick goes there, ESC goes back to the menu (see the ESC ladder in app_input.cpp).
static bool gTpShown = false;
static Vec3 gTpFlat{0.0f, 0.0f, -1.0f};
static float gTpLift = 0.0f;
static int gTpLiftLine = -1;

void ForestApp::tickTeleport3d() {
    static const bool kMenuTest = std::getenv("V2_BIOME_MENU_TEST") != nullptr;   // holds it open for a --shot-ui
    if (kMenuTest && !hopPending()) biomeMenu_ = true;
    // V2_PLACE_TEST=<i>: a TEST knob -- 20 s in, pick place i of --places, as a click on it would (switchPlace)
    if (static const char *placeTest = std::getenv("V2_PLACE_TEST"); placeTest && relaunchDem_.empty() && simMs_ > 20000.0 && !quitting_) {
        static bool once = false;
        if (!once) once = true, respawnToBiome(kPlaceKey0 + std::atoi(placeTest));
    }
    V2Holo &k = tracer_.holo[kHoloMenu0];
    auto hide = [&] {
        if (gTpShown) k = V2Holo{};
        gTpShown = false;
    };
    if (!biomeMenu_ || menuOpen_) {
        hide();
        return;
    }
    // THE HEADING, taken flat as it appears and kept (the settings panel's way)
    if (!gTpShown) {
        const Vec3 f = forward();
        const float fl = sqrtf(f.x * f.x + f.z * f.z);
        gTpFlat = fl > 1e-3f ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, -1.0f);
        gTpLift = 0.0f;
        gTpLiftLine = -1;
    }
    gTpShown = true;

    // THE LINES: the heading, a gap, a name a line -- each centred in the block's
    // right-hand part (the keybind list's "action" column, drawn in the tint)
    const std::vector<BiomeItem> items = biomeMenuItems();
    constexpr int kW = kKeyRowChars - kKeyColChars;   // the columns the names centre in
    int lineItem[kKeyRowsMax];
    int nLines = 0;
    std::memset(tracer_.keyText, 0, sizeof(tracer_.keyText));
    auto putLine = [&](const std::string &text, int item) {
        if (nLines >= kKeyRowsMax) return;
        const int len = mini(int(text.size()), kW);
        const int at = kKeyColChars + (kW - len) / 2;
        for (int c = 0; c < len; ++c) {
            const uint32_t i = uint32_t(nLines * kKeyRowChars + at + c);
            tracer_.keyText[i >> 2] |= uint32_t(keyCharCode(text[size_t(c)])) << (8 * (i & 3));
        }
        lineItem[nLines++] = item;
    };
    // (no "teleport" heading -- user 2026-10-07: "remove the teleport text")
    for (size_t i = 0; i < items.size(); ++i) putLine(items[i].name, int(i));

    // THE BLOCK: 3 m out, its name column centred on the view, the lines' middle at
    // eye level
    const Vec3 F = gTpFlat, U(0.0f, 1.0f, 0.0f);
    const Vec3 R = normalize(cross(F, U));
    constexpr float kCellM = 0.014f, kPitch = 9.0f;
    const float colMid = (float(kKeyColChars) + 0.5f * float(kW)) * float(kHoloAdvance) * kCellM;
    const float tall = float(nLines) * kPitch * kCellM;
    const Vec3 o = player_.eyePosition() + F * 3.0f - R * colMid + U * (0.5f * tall);

    // THE NAME UNDER THE CROSSHAIR (user 2026-10-07: "make the cursor the in game
    // cursor, just like the other 3d menu") -- the view's own ray against the block's
    // plane; the mouse stays the look while it is up
    int hover = -1;
    if (looking_) {
        {
            const Vec3 d = Camera::direction(yaw_, pitch_);
            const Vec3 n = cross(R, U);
            const float dn = dot(d, n);
            if (fabsf(dn) > 1e-4f) {
                const float t = dot(o - pos_, n) / dn;
                if (t > 0.0f) {
                    const Vec3 h = pos_ + d * t - o;
                    const float ku = dot(h, R) / kCellM, kv = -dot(h, U) / kCellM;
                    const int line = int(floorf(kv / kPitch));
                    if (line >= 0 && line < nLines && lineItem[line] >= 0 && ku >= float(kKeyColChars - 1) * float(kHoloAdvance) &&
                        ku < float(kKeyRowChars * kHoloAdvance))
                        hover = line;
                }
            }
        }
    }
    // ...A CLICK ON IT GOES THERE
    if (hover >= 0 && getInputState().isMouseButtonClicked(Input::MouseButton::Left)) {
        const BiomeItem pick = items[size_t(lineItem[hover])];
        biomeMenu_ = false;
        setCapture(true);
        hide();
        respawnToBiome(pick.key);
        return;
    }

    // THE LIFT, eased like the settings' rows (the shader stands the line off -- keyText)
    const float dt = clampf(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    if (hover >= 0 && hover != gTpLiftLine) {
        gTpLiftLine = hover;
        gTpLift = 0.0f;
    }
    gTpLift += ((hover >= 0 ? 1.0f : 0.0f) - gTpLift) * (1.0f - expf(-dt / 0.12f));
    if (hover < 0 && gTpLift < 0.01f) gTpLiftLine = -1;
    const float e = gTpLift * gTpLift * (3.0f - 2.0f * gTpLift);
    uint32_t eBits = 0;
    std::memcpy(&eBits, &e, sizeof(eBits));
    k = V2Holo{};
    k.org = float3(o.x, o.y, o.z);
    k.cell = kCellM;
    k.right = float3(R.x, R.y, R.z);
    k.up = float3(U.x, U.y, U.z);
    k.count = uint32_t(nLines);
    k.pad0 = 5.0f;
    k.pad1 = kPitch;
    k.tint = goldInk();   // the menu's gold
    k.bits[0][2] = gTpLiftLine >= 0 ? uint32_t(gTpLiftLine + 1) : 0u;
    k.bits[0][3] = eBits;
}

// -- THE LOADING BAR, OUT OF VOXELS (user 2026-10-07: "make the loading bar out of
//    voxels just like the slider. then make the gold voxels start at nothing then fill
//    up the slider bar as the loading progresses. this is when we click on a
//    landscape", then "make the loading text also 3d ... you can borrow the text from
//    the sliders" and "copy the gold slider on the esc settings") -------------------------
// While a hop's destination loads, a COPY OF A SETTINGS SLIDER ROW, drawn the same
// way (World::publishVolumeSliders, row 0): the gold run up to the white knob, the
// dark glass past it (V2Glass), the name "loading..." centred over the bar and the
// percentage right of it, in the same gold face and size, with the rows' idle float.
// The knob stands at the load's share; the gold is what is behind it, so it starts
// at nothing. 3 m out, just under the crosshair, turning with the view. Row 0's
// slots carry it -- idle with the settings closed (and the teleport list is closed by now).
static bool gLoadBarShown = false;

void ForestApp::tickLoadBar3d() {
    const bool show = (hopPending() || bootLoading_) && !menuOpen_;   // (the boot's 3D finish too -- see tickBootLoad)
    if (!show) {
        if (gLoadBarShown) {
            world_.publishVolumeSliders(false, nullptr, 0);
            if (!menuOpen_) {
                tracer_.glass[0] = V2Glass{};
                tracer_.holo[kHoloMenu0] = V2Holo{};
                tracer_.holo[kHoloMenu0 + kSliderRows] = V2Holo{};
            }
        }
        gLoadBarShown = false;
        return;
    }
    gLoadBarShown = true;
    const Vec3 F = forward(), R = camRight(), U = camUp();
    const float barLen = float(kVolBarVox) * VOXEL_M;
    const float cell = 0.016f, glyph = float(kHoloAdvance) * cell, nameGap = 0.10f;   // the rows' own
    const float pr = clampf(bootLoading_ ? trees_.modelsProgress() : hopProgress(), 0.0f, 1.0f);
    const int stop = mini(kVolBarVox - 1, maxi(0, int(pr * float(kVolBarVox - 1) + 0.5f)));
    // THE ROWS' IDLE FLOAT, on a clock of its own
    const float t = float(simMs_) * 0.001f;
    const Vec3 mid = player_.eyePosition() + F * 3.0f - U * 0.30f + R * (0.008f * sinf(0.9f * t)) +
                     U * (0.012f * sinf(1.3f * t));
    const Vec3 left = mid - R * (0.5f * barLen);
    const Vec3 knob = mid + R * (VOXEL_M * (float(stop) + 0.5f) - 0.5f * barLen) - F * VOXEL_M;
    const int gold = stop;   // behind the knob: none at the start, nine at the end
    World::SliderRow row{left + R * (0.5f * VOXEL_M * float(gold)), knob, U * -1.0f, R, F, gold};
    world_.publishVolumeSliders(true, &row, 1);
    // THE GLASS, from the knob on
    const int n = kVolBarVox - gold;
    const Vec3 gc = left + R * (VOXEL_M * (float(gold) + 0.5f * float(n)));
    V2Glass &glass = tracer_.glass[0];
    glass.c = float3(gc.x, gc.y, gc.z);
    glass.n = float(n);
    glass.right = float3(R.x, R.y, R.z);
    glass.up = float3(U.x, U.y, U.z);
    // THE WORDS, the rows' face and gold: the name centred over the bar, the number
    // right of it
    const float3 ink = goldInk();
    const Vec3 lab = mid + U * (VOXEL_M * 0.5f + nameGap + 2.0f * cell);
    holoSetWord(tracer_.holo[kHoloMenu0 + kSliderRows], "loading...", float3(lab.x, lab.y, lab.z),
                float3(R.x, R.y, R.z), float3(U.x, U.y, U.z), cell, ink);
    char pct[8];
    std::snprintf(pct, sizeof(pct), "%d", int(pr * 100.0f + 0.5f));
    const Vec3 at = mid + R * (0.5f * barLen + nameGap + 0.5f * float(std::strlen(pct)) * glyph);
    holoSetWord(tracer_.holo[kHoloMenu0], pct, float3(at.x, at.y, at.z), float3(R.x, R.y, R.z),
                float3(U.x, U.y, U.z), cell, ink);
}

void ForestApp::setDropBadges() {
    for (int i = 0; i < kHoloDrops; ++i) tracer_.holo[kHoloDrop0 + i] = V2Holo{};
    if (pauseOpen_ || menuOpen_) return;
    struct S { Vec3 at; int n; float d; };
    // (NOT `near`: windows.h defines it empty, as it does `far`)
    std::vector<S> stacks;
    drops_.forEachStack([&](const Vec3 &p, float halfH, int n) {
        const Vec3 at = p + Vec3(0.0f, halfH + 0.16f, 0.0f);
        const float d = length(at - pos_);
        if (d < 30.0f) stacks.push_back({at, n, d});
    });
    std::sort(stacks.begin(), stacks.end(), [](const S &a, const S &b) { return a.d < b.d; });
    const Vec3 rt = camRight(), up = camUp();
    for (int i = 0; i < kHoloDrops && i < int(stacks.size()); ++i) {
        char word[8];
        std::snprintf(word, sizeof(word), "x%d", stacks[size_t(i)].n);
        const Vec3 &a = stacks[size_t(i)].at;
        holoSetWord(tracer_.holo[kHoloDrop0 + i], word, float3(a.x, a.y, a.z), float3(rt.x, rt.y, rt.z),
                    float3(up.x, up.y, up.z), 0.028f, float3(kStackNits, kStackNits, kStackNits));
    }
}

void ForestApp::setRoomLabel(int b, const char *word) {
    if (b < 0 || b >= kButtonSlots) return;
    // Normalised on its brightest channel and then scaled: the three
    // colours were chosen as surfaces and have quite different lumas, so
    // scaling them as they stand would make "back" half the brightness of
    // "quit" for no reason anybody could see.
    float lin[3], m = 0.0f;
    for (int k = 0; k < 3; ++k) {
        lin[k] = srgbToLinearF(float(World::kBtnRgb[b][k]) / 255.0f);
        m = maxf(m, lin[k]);
    }
    const float s = (m > 0.0f) ? (kLabelNits / m) : 0.0f;
    float3 tint(lin[0] * s, lin[1] * s, lin[2] * s);
    // THE COMPASS'S WORD IS GOLD (user 2026-10-07: "display teleport text in gold above
    // the compass") -- the menus' gold, (1, .72, .25) at the labels' level
    if (b == 3) tint = goldInk();
    // ALL THREE OFF THE PANEL, so a word cannot end up facing a way its
    // button is not. The page is read along the panel and stands up it.
    const Vec3 mid = panelLabelMid(b);
    const Vec3 rt = panelRight_;
    const Vec3 up = panelUp_;
    holoSetWord(tracer_.holo[buttonHolo(b)], word, float3(mid.x, mid.y, mid.z),
                float3(rt.x, rt.y, rt.z), float3(up.x, up.y, up.z),
                World::kBtnLabelCellM, tint);
}

void ForestApp::standOnDeck() {
    const Vec3 c = World::stageCentre();
    // A COUPLE OF METRES OFF EACH OF THE TWO NEAR CORNERS, which is what
    // gives the three-quarter view a gizmo needs: at yaw 0 the Z arrow
    // points straight at the eye and cannot be dragged at all.
    // 4.5 since 2026-10-23 (was 2.35): the deck is 11.3 m now and a tree stands on it, whose crown reaches metres out
    // (V2_DECK_BACK=m: nearer or further, for a headless look at a shrub)
    const float back = std::getenv("V2_DECK_BACK") ? float(std::atof(std::getenv("V2_DECK_BACK"))) : 4.5f;
    // -- ON ITS FEET, NOT HOVERING --------------------------------------
    //
    // "let the player stand on the asset editor platform." It used to
    // arrive FLYING, and not as a choice: the walk collider reads the
    // terrain, the terrain under the deck is 640 m down, and a walking
    // body would simply have fallen off the world. Flight was the only
    // thing holding anybody up. See clampToStage, which is the floor --
    // and the fence -- that makes standing possible.
    //
    // THE EYE HEIGHT IS NO LONGER A COMPOSITION. It was 1.30 m, measured
    // off a render because the deck's own horizon ran through the rabbit at
    // 0.95; it is now the player's own 2.00 m, because a person standing on
    // a platform is exactly what was asked for. The subject sits lower in
    // the frame than it did, which is what looking down at something on the
    // floor looks like -- and the aim below still points at the middle of
    // it rather than at the deck.
    player_.pos = Vec3(c.x - back, c.y, c.z + back);
    player_.fly = false;
    player_.onGround = true;
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    // The middle of the rabbit rather than its feet, so it sits on the
    // crosshair instead of under it.
    lookAt(Vec3(c.x, c.y + 0.25f, c.z));
}

// ASSET.BAT'S TWO SHELVES (user 2026-11-28: "put the trees on asset.bat. one tree at a time. under the l settings menu, I want
// you to have 2 buttons. one button for the life assets and one button for the tree assets"): the room's subject swapped live --
// the animals (publishDeckCow, , and . step them) or the world's trees one at a time (deckTrees, , and . step them). The room
// is staged again for the new shelf (stageSubject: the list made, the slots cleared and filled) and its camera placed again
// (vrCineDone_: the animals are walked round, the trees are filmed -- publishDeckVr). Only in the asset room (--deck-vr-trees).
void ForestApp::setDeckLife(bool life) { setDeckShelf(life ? 1 : 0); }

// ...AND A THIRD, THE DECOR (user 2026-12-02: "do life assets, tree assets, and decor assets. but remove assets from the title.
// so just, life, tree, decor. put the ferns in the decor"): 0 the trees, 1 the life, 2 the decor -- the scanned ferns
void ForestApp::setDeckShelf(int shelf) {
    const int now = deckCow() ? 1 : deckDecor() ? 2 : 0;
    if (!deckVr() || !vrTrees() || deckApple() || deck1cm() || shelf == now || shelf < 0 || shelf > 2) return;
    deckLifeNow_ = shelf;
    deckAnimalShown_ = -1;
    if (shelf != 1 && now != 1) deckTree_ = 0;   // (trees <-> decor: another list, from its first)
    vrCineDone_ = false, vrFrames_ = 0;
    stageSubject();
    std::printf("v2: asset room -- the %s (, and . to step)\n", shelf == 1 ? "life" : shelf == 2 ? "decor" : "trees");
}

// THE NAME AS SHOWN (user 2026-12-02: "remove the _HQ at the end of names"): a life folder's "bass_hq" is "bass" on the shelf --
// the folder's own name still loads it
static std::string deckShownName(const std::string &n) {
    std::string s = n;
    // (...and no "reef/" -- user 2026-12-08: "remove the reef text": the reef's fish sort under their own names, as shown)
    if (s.rfind("reef/", 0) == 0) s.erase(0, 5);
    // (...nor "tropical_life/" -- user 2026-12-08: "remove tropical life from the star fish text")
    if (s.rfind("tropical_life/", 0) == 0) s.erase(0, 14);
    // (...AND THREE SLOTS SAID SHORTER -- user 2026-12-08: "on buck and doe, say deer. for 11, just say whitetail buck" /
    //  "8 just say black panther" -- the slots' own names still find them) (asset.bat's life list -- app_gui.cpp shownName says the same)
    const char *const kSaid[][2] = {{"buck and doe", "deer"}, {"buck (whitetail_buck)", "whitetail buck"}, {"black panther and cubs", "black panther"},
                                    {"gorilla family", "gorilla"}, {"camel and calf", "camel"}, {"chicken family", "chicken"},
                                    {"cow and calf", "cow"}};   // (+ "remove family text from 32"; "15, just say camel, 18 just say chicken. 22 say cow", 2026-12-08)
    for (const auto &r : kSaid)
        if (s == r[0]) s = r[1];
    if (s.size() > 3) {
        const std::string t = s.substr(s.size() - 3);
        if ((t[0] == '_' || t[0] == ' ') && (t[1] == 'h' || t[1] == 'H') && (t[2] == 'q' || t[2] == 'Q')) s.resize(s.size() - 3);
    }
    return s;
}
static std::string deckSortKey(const std::string &n) {   // (A-Z, case not counted)
    std::string s = deckShownName(n);
    for (char &c : s) c = char(std::tolower(uint8_t(c)));
    // THE LAND TORTOISE RIGHT AFTER THE TURTLE (user 2026-12-08: "put it next to the current turtle in asset.bat"): A-Z put
    // it four before (toucan, starfish, turkey between) -- its key is the turtle's, one step on. life/tortoise, WildMesh's
    if (s == "tortoise") s = "turtle~";
    return s;
}

// THE SHOWN SHELF'S TREES, A-Z (user 2026-12-02: "alphabtatize them" / "a-z"): the decor shelf the scanned ferns (TreeStream's
// kFernSlot0 = 3500 .. +500, scanFernFiles), the tree shelf everything else
std::vector<TreeStream::DeckTree> ForestApp::deckShelfTrees() const {
    constexpr int kDecorSlot0 = 3500, kDecorSlotN = 500;   // (treestream.cpp kFernSlot0 -- the deck's decor slots)
    std::vector<TreeStream::DeckTree> all = trees_.deckTrees(), out;
    const bool decor = deckDecor();
    for (auto &d : all)
        if ((d.slot >= kDecorSlot0 && d.slot < kDecorSlot0 + kDecorSlotN) == decor) out.push_back(d);
    std::stable_sort(out.begin(), out.end(), [](const TreeStream::DeckTree &a, const TreeStream::DeckTree &b) {
        return deckSortKey(a.name) < deckSortKey(b.name);
    });
    return out;
}

// THE LIFE SHELF A-Z, ONE ENTRY A NAME (user 2026-12-02: "alphabtatize them" / "you have 2 wren on 5 and 6, just have one"): two
// entries of one name keep the one the wood draws (a marcher kind, >= 0), else the first. The one shown stays shown
void ForestApp::orderDeckAnimals() {
    if (deckAnimals_.empty() || deckKinds_.size() != deckAnimals_.size()) return;
    const std::string cur = deckAnimal_ >= 0 && deckAnimal_ < int(deckAnimals_.size()) ? deckAnimals_[size_t(deckAnimal_)] : std::string();
    const bool shownIsCur = deckAnimalShown_ == deckAnimal_;
    std::vector<size_t> ix(deckAnimals_.size());
    for (size_t i = 0; i < ix.size(); ++i) ix[i] = i;
    std::stable_sort(ix.begin(), ix.end(), [&](size_t a, size_t b) { return deckSortKey(deckAnimals_[a]) < deckSortKey(deckAnimals_[b]); });
    std::vector<std::string> na;
    std::vector<int> nk;
    for (size_t i : ix) {
        if (!na.empty() && deckSortKey(na.back()) == deckSortKey(deckAnimals_[i])) {
            if (nk.back() < 0 && deckKinds_[i] >= 0) na.back() = deckAnimals_[i], nk.back() = deckKinds_[i];   // (the wood's own)
            continue;
        }
        na.push_back(deckAnimals_[i]), nk.push_back(deckKinds_[i]);
    }
    deckAnimals_ = std::move(na), deckKinds_ = std::move(nk);
    int at = 0;
    for (size_t i = 0; i < deckAnimals_.size(); ++i)
        if (deckSortKey(deckAnimals_[i]) == deckSortKey(cur)) { at = int(i); break; }
    deckAnimal_ = at;
    if (shownIsCur && deckAnimals_[size_t(at)] == cur) deckAnimalShown_ = at;   // (the same one: not staged again)
    else deckAnimalShown_ = -1;
}

void ForestApp::setDeckScans(bool on) {
    if (on == TreeStream::deckScans()) return;
    _putenv_s("V2_DECK_SCANS", on ? "1" : "0");   // (the process's own: lives through a live reload, as a member would not)
    if (deckTrees_.empty() || trees_.modelsLoading()) return;   // (taken with it when the list is)
    // (kept on the same tree where it can be: the shown one's name, or else the first Douglas-fir of the other kind)
    const std::string was = deckTrees_[size_t(deckTree_)].name;
    releaseDeckGrown();
    deckTrees_ = deckShelfTrees();
    int pick = -1, firstDf = -1;
    for (int i = 0; i < int(deckTrees_.size()); ++i) {
        if (was == deckTrees_[size_t(i)].name && pick < 0) pick = i;
        if (firstDf < 0 && std::string(deckTrees_[size_t(i)].name).rfind("Douglas-fir", 0) == 0) firstDf = i;
    }
    const bool wasDf = was.rfind("Douglas-fir", 0) == 0;
    deckTree_ = pick >= 0 && !wasDf ? pick : firstDf >= 0 && wasDf ? firstDf : std::clamp(deckTree_, 0, std::max(0, int(deckTrees_.size()) - 1));
    std::printf("v2: asset room -- %s Douglas-firs (deck %d of %zu)\n", on ? "the scanned" : "the game's", deckTree_ + 1, deckTrees_.size());
}

void ForestApp::stageSubject() {
    // V2_DECK_SHELF=n: open on shelf n (0 trees, 1 life, 2 decor) -- a headless look at the decor (2026-12-03, the mushrooms)
    if (deckLifeNow_ < 0 && std::getenv("V2_DECK_SHELF")) deckLifeNow_ = std::clamp(std::atoi(std::getenv("V2_DECK_SHELF")), 0, 2);
    const Vec3 c = World::stageCentre();
    bunnies_.despawnAll();
    bunnies_.publish(world_, kBunnySlot0);        // every slot, written empty
    // ...AND THE MARCHERS AND THE BEES TOO, or the deck keeps whatever the
    // band was holding when you pressed the key. despawnAll clears the
    // POPULATION; only a publish clears the BAND, and the live path stops
    // writing these runs the moment the stage is up.
    bunnies_.publishSkunks(world_, kMarchSlot0);
    bees_.despawnAll();
    bees_.publish(world_, kBeeSlot0);
    critters_.despawnAll();
    critters_.publish(world_, kCritterSlot0);
    // REDSTONE.BAT: no tree, no subject -- the rig (publishRedstone), and the player a few metres off its lever end, looking
    // down the line toward the bulb
    if (redstoneOn()) {
        releaseDeckGrown();
        deckTrees_.clear();
        publishDeckTree();
        const float fy = World::stageFloorY(), x0 = World::stageMinX(), z0 = World::stageMinZ();
        player_.pos = Vec3(x0 + 2.6f, fy, z0 + 11.4f);
        player_.fly = false;
        player_.onGround = true;
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
        lookAt(Vec3(x0 + 8.0f, fy, z0 + 8.55f));
        return;
    }
    // THE VR HEADSET, NOT THE TREES (vr.bat, --deck-vr): no tree list, the editor's slots cleared, the headset in the
    // deck's slot (publishDeckTree hands over to publishDeckVr) and the eye on where it floats
    if (deckVr() && !vrTrees()) {   // (asseteditor.bat keeps the trees: on below)
        releaseDeckGrown();
        deckTrees_.clear();
        edit_.publish(world_, kBunnySlot0);
        publishDeckTree();
        lookAt(Vec3(c.x, c.y + vr::kFloatM, c.z));
        return;
    }
    // THE TREES, NOT THE TOUCAN (user 2026-10-23): the editor is not entered, so its toucan, its handles and its keys
    // stay down (AssetEdit::on false); its publish with nothing on clears its slots, then the tree takes the first
    // (a deck-grown tree let go first: the list is made again -- see publishDeckTree)
    // THE COW AND NOTHING ELSE (--deck-cow, asseteditor.bat): no tree list -- publishDeckTree hands over to publishDeckCow
    if (deckCow() || deckApple()) {   // (apple.bat's end card too -- publishDeckApple)
        releaseDeckGrown();
        deckTrees_.clear();
        edit_.publish(world_, kBunnySlot0);
        publishDeckTree();
        return;
    }
    releaseDeckGrown();
    deckTrees_ = trees_.modelsLoading() || deck1cm() ? std::vector<TreeStream::DeckTree>{} : deckShelfTrees();   // (the deck's own list instead: building.bat)
    if (deckTree_ >= int(deckTrees_.size())) deckTree_ = 0;
    // V2_DECK_TREE=n: open on tree n (1-based) -- a headless look at one model without fifty presses of [.]
    if (const char *e = std::getenv("V2_DECK_TREE"); e && !deckTrees_.empty())
        deckTree_ = std::clamp(std::atoi(e) - 1, 0, int(deckTrees_.size()) - 1);
    std::printf("v2: asset editor -- %zu trees on the deck (, and . to step)\n", deckTrees_.size());
    // V2_DECK_LIST=1: every one of them by its 1-based number (the shots' V2_DECK_TREE)
    if (std::getenv("V2_DECK_LIST"))
        for (size_t i = 0; i < deckTrees_.size(); ++i)
            std::printf("  deck %3zu  %-30s %5.1f m\n", i + 1, deckTrees_[i].name, double(deckTrees_[i].hM));
    edit_.publish(world_, kBunnySlot0);
    publishDeckTree();
    // ...and the eye on it: a tree is tall, so the aim is a third of the way up it (at most 6 m) rather than its foot
    // V2_DECK_FIT=1: THE WHOLE TREE IN THE FRAME (a 58 m Douglas-fir does not fit from the deck's corner) -- flying (the
    // deck's fence is the walker's: clampToStage), stood off along the same diagonal by its height, the eye at its middle
    if (!deckTrees_.empty() && std::getenv("V2_DECK_FIT")) {
        const float h = deckTrees_[size_t(deckTree_)].hM, b = std::max(4.5f, 0.8f * h + 2.0f);
        player_.fly = true;
        player_.pos = Vec3(c.x - b, c.y + std::max(0.0f, 0.5f * h - 2.0f), c.z + b);
        pos_ = player_.eyePosition();   // (lookAt aims from the eye: from the old corner it looked up into the sky)
        held_.shown = false;            // (a picture of the tree, not of the hand)
        lookAt(Vec3(c.x, c.y + 0.5f * h, c.z));
    } else if (!deckTrees_.empty())
        lookAt(Vec3(c.x, c.y + std::min(6.0f, 0.33f * deckTrees_[size_t(deckTree_)].hM), c.z));
    else if (deck1cm() && !deck1cm_.empty() && deck1cm_[size_t(deck1cmAt_)].cell >= 0.05f)   // (building.bat: the whole building)
        frameDeck1cm();
    else if (deck1cm() && !deck1cm_.empty())   // (the 1 cm trees: the eye on the trunk, a third of the way up at most 6 m)
        lookAt(Vec3(c.x, c.y + std::min(6.0f, 0.33f * deck1cm_[size_t(deck1cmAt_)].hM), c.z));
    // -- AND NOTHING ELSE STANDS ON IT ------------------------------
    //
    // The cardinal is gone (user 2026-09-13: "remove the cardinal from the
    // asset editor"). assetedit.h's own note already explains why it was
    // the odd one out: it "was a cardinal that you could look at and
    // nothing else. That is a VIEWER" -- and once the deck grew real tools
    // the bird was a second subject competing with whatever you actually
    // came here to look at.
    //
    // unstage() still runs on the way out, so a cardinal placed by an older
    // build cannot be left standing on an empty deck.
}

// THE DECK'S TREE: its model's own origin at the translation, so the trunk's middle on the deck's is half its footprint
// back; standing on the deck's top (stageCentre's y). Every frame on the deck, as the editor's subject was.
static int gDeckShownModel = -1;   // (the tree model on the deck's slots last frame -- publishDeckTree's "a new tree starts still")
// [F]'S FELLED TREE (deckFell): which of the deck's trees lies felled (-1: none -- the deck's own stands), and the floor laid
// under the deck for it (the deck is drawn, not a collider: under it are 640 m of nothing). Plain file statics -- blink takes them
static int gDeckFelledIx = -1;
static int gDeckFellFloor = -1;
void ForestApp::publishDeckTree() {
    if (redstoneOn()) {   // (redstone.bat: the lever, the wire and the bulb, nothing else -- ui/app_redstone.cpp)
        publishRedstone();
        return;
    }
    if (deck1cm()) {   // (1cm.bat: the laser-scanned trees, not the world's -- see publishDeck1cm)
        if (deckVr()) publishDeckVr();   // (building.bat, 2026-11-09: the asset editor's white room round them -- --deck-vr-trees too)
        publishDeck1cm();
        return;
    }
    if (deckVr()) {    // (vr.bat: the headset, not the trees -- see publishDeckVr)
        publishDeckVr();
        if (!vrTrees()) return;   // (asseteditor.bat: the room drawn, then the tree in it, below)
        if (deckCow()) {          // (--deck-cow: the cow in it instead -- see publishDeckCow)
            publishDeckCow();
            return;
        }
        if (deckApple()) {        // (--deck-apple: apple.bat's end card -- see publishDeckApple)
            publishDeckApple();
            return;
        }
    }
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // (the deck can open before the boot's tree models are in -- --stage, or [I] in the first seconds: take them then)
    if (deckTrees_.empty() && !trees_.modelsLoading()) {
        deckTrees_ = deckShelfTrees();
        if (deckTree_ >= int(deckTrees_.size())) deckTree_ = 0;
        if (std::getenv("V2_DECK_LIST"))   // (see stageSubject's)
            for (size_t i = 0; i < deckTrees_.size(); ++i)
                std::printf("  deck %3zu  %-30s %5.1f m\n", i + 1, deckTrees_[i].name, double(deckTrees_[i].hM));
    }
    // THE LIST TAKEN AGAIN ONCE A LOAD OF THIS FILE (2026-11-28: "remove all the trees in the asset.bat that is not being
    // actively used in earth.bat" -- TreeStream::deckTrees' filter changed with the game running; a live reload resets this
    // static, so a changed list reaches the open deck, the shown tree regrown in its place)
    static bool listFresh = false;
    if (!listFresh && !deckTrees_.empty() && !trees_.modelsLoading()) {
        listFresh = true;
        releaseDeckGrown();
        const int cur = deckTree_;
        deckTrees_ = deckShelfTrees();
        deckTree_ = deckTrees_.empty() ? 0 : std::clamp(cur, 0, int(deckTrees_.size()) - 1);
        std::printf("v2: asset room -- %zu trees on the deck\n", deckTrees_.size());
    }
    if (deckTrees_.empty()) return;
    // V2_DECK_ALL's species the map has no model for (TreeStream::DeckTree::slot): grown now, and the one grown before let
    // go -- one such tree in the world at a time (all of them at load were ~2.7 GB of VRAM)
    using Clk = std::chrono::steady_clock;
    auto msSince = [](Clk::time_point t) { return std::chrono::duration<double, std::milli>(Clk::now() - t).count(); };
    const Clk::time_point t0 = Clk::now();
    // [F]'S FELLED TREE GOES WITH ITS TREE (one tree on the deck -- user 2026-12-07): stepped off, its pieces are cleared
    // BEFORE its grown model is let go (they wear that model's colours); still on it, nothing standing is drawn
    if (gDeckFelledIx >= 0 && gDeckFelledIx != deckTree_) deckFellStand();
    if (gDeckFelledIx >= 0) {
        for (int i = 0; i < kDeckKitSlots - (vrTrees() ? 1 : 0); ++i)
            world_.setFlyerInstance(kDeckKitSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
        world_.setFlyerInstance(kBunnySlot0, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
        world_.flushFlyerInstances();
        return;
    }
    if (deckGrown_ >= 0 && deckGrown_ != deckTree_) releaseDeckGrown();
    const double tRel = msSince(t0);
    if (deckTrees_[size_t(deckTree_)].model < 0 && deckTrees_[size_t(deckTree_)].slot >= 0) {
        TreeStream::DeckTree &g = deckTrees_[size_t(deckTree_)];
        Clk::time_point t = Clk::now();
        const VoxModel vm = TreeStream::deckVoxels(g.slot);
        const double tGrow = msSince(t);
        // IN ONE FLYER BATCH (user 2026-10-30: "when switching trees in the asset editor.... the game froze" -- out of a
        // batch addFlyerModel builds each structure with a wait on the device and sends the whole material buffer, ~65 ms
        // a model here, and a grown tree is its model + a kit base + 48 crown pieces: 3-4 s of a frozen frame a step.
        // World::beginFlyerBatch records the structures and holds the materials to one drain and one upload -- the caves'
        // fix, app_cave.cpp)
        world_.beginFlyerBatch();
        t = Clk::now();
        g.model = vm.sx > 0 ? world_.addFlyerModel(vm, "deck tree", &g.sx, &g.sy, &g.sz, /*keepVoxels=*/false, World::kLifeMatch,
                                                    /*avoidFoliage=*/false)
                            : -1;
        const double tModel = msSince(t);
        double tKit = 0.0, tTables = 0.0;
        if (g.model >= 0) {
            t = Clk::now();
            TreeStream::deckKit(world_, vm, &g);   // ...and its crown kit, cut as the wood's are (DeckTree::kit)
            tKit = msSince(t);
        }
        t = Clk::now();
        world_.endFlyerBatch();
        const double tBatch = msSince(t);
        if (g.model >= 0) {
            t = Clk::now();
            world_.assignModelTables();   // (a model added after the load's tables: its own colour table -- the caves' trap)
            tTables = msSince(t);
            g.hM = float(g.sy) * VOXEL_M;
            deckGrown_ = deckTree_;
        }
        tTables += tBatch;
        // (user 2026-10-30: "when switching trees in the asset editor.... the game froze" -- where a grow's time goes)
        std::printf("v2: deck grow %s -- release %.0f ms, voxels %.0f ms, model %.0f ms, kit %.0f ms (%zu pieces), batch + tables %.0f ms\n",
                    g.name, tRel, tGrow, tModel, tKit, g.kit.size(), tTables);
        std::fflush(stdout);
    }
    const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
    const int nk = t.model >= 0 && t.kitBase >= 0 ? std::min(int(t.kit.size()), kDeckKitSlots) : 0;
    // (asseteditor.bat: the band's last slot is the room's cove -- publishDeckVr -- so the kit stops short of it)
    for (int i = nk; i < kDeckKitSlots - (vrTrees() ? 1 : 0); ++i)
        world_.setFlyerInstance(kDeckKitSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    if (t.model < 0) return;
    // A NEW TREE STARTS STILL (user 2026-11-28: "the trees are still glitching when I move onto them"): the deck's slots are
    // the same slots whatever tree is in them, and an instance's motion is read from where that SLOT was last frame -- so
    // stepping to the next tree, crown piece i jumped from the old tree's piece i to the new one's, and the denoiser dragged
    // every piece across the screen for a few frames. The first frame a different model is on the deck its slots go dark
    // ("not shown" -- place() then measures no motion), and the frame after the new tree comes in at rest
    // ...THAT WAS NOT IT (v2_edit_019, 09:27): the new tree came in with the OLD crown's ghost over it, fading over ~6 frames --
    // the denoiser's history, not motion: the room stands still, so the old crown's pixels were reprojected onto the new
    // tree's. A new model on the deck is a cut, as a teleport is: the history is dropped (Tracer::resetHistory), one frame
    // rebuilt from scratch, and the new tree stands clean. (A whole-frame reset for every model change would be wrong in the
    // wood -- see Tracer::resetHistory's note -- but here the deck's tree IS the frame, and it changes only on a step.)
    if (t.model != gDeckShownModel) {
        gDeckShownModel = t.model;
        tracer_.resetHistory();
    }
    const Vec3 c = World::stageCentre();
    // (a boulder's buried rows under the deck's top, as the ground takes them -- else they stood up as a pale wall)
    // ...LEANING IN THE WIND (deckLeanX_/Z_): a small turn about the trunk's foot, (lz, 0, -lx) -- a point y up moves
    // (lx, lz) * y, the wood's shear to the first order, and a turn is what setFlyerInstance derives its motion from
    const float hx = 0.5f * float(t.sx) * VOXEL_M, hz = 0.5f * float(t.sz) * VOXEL_M, gy = float(t.groundVox) * VOXEL_M;
    float m[9];
    std::copy(kI, kI + 9, m);
    const float ax = deckLeanZ_, az = -deckLeanX_, th = std::sqrt(ax * ax + az * az);
    if (th > 1e-6f) {   // Rodrigues about (ax, 0, az) / th
        const float kx = ax / th, kz = az / th, co = std::cos(th), si = std::sin(th), v = 1.0f - co;
        const float r[9] = {co + kx * kx * v, -kz * si, kx * kz * v,
                            kz * si,          co,       -kx * si,
                            kz * kx * v,      kx * si,  co + kz * kz * v};
        std::copy(r, r + 9, m);
    }
    // the foot (local (hx, gy, hz)) stays at the deck's centre: translation = foot - m * foot
    const float fx = c.x - (m[0] * hx + m[1] * gy + m[2] * hz), fy = c.y - (m[3] * hx + m[4] * gy + m[5] * hz),
                fz = c.z - (m[6] * hx + m[7] * gy + m[8] * hz);
    // ...IN PIECES (user 2026-10-29: "the foilage isnt moving right in the asset editor" -- it leaned as one block, where
    // a near tree in the wood flutters its crown): the kit's still base in the tree's place on the same turn, and each
    // crown piece at its own corner, carried by the turn, plus its own flutter (deckPieceX_/Z_, TreeStream::deckLean)
    world_.setFlyerInstance(kBunnySlot0, nk > 0 ? t.kitBase : t.model, m, fx, fy, fz, nullptr, true);
    for (int i = 0; i < nk; ++i) {
        const TreeStream::DeckTree::Piece &pc = t.kit[size_t(i)];
        const float px = float(pc.ox) * VOXEL_M, py = float(pc.oh) * VOXEL_M, pz = float(pc.oz) * VOXEL_M;
        const float ox = size_t(i) < deckPieceX_.size() ? deckPieceX_[size_t(i)] : 0.0f;
        const float oz = size_t(i) < deckPieceZ_.size() ? deckPieceZ_[size_t(i)] : 0.0f;
        world_.setFlyerInstance(kDeckKitSlot0 + i, pc.model, m, fx + m[0] * px + m[1] * py + m[2] * pz + ox,
                                fy + m[3] * px + m[4] * py + m[5] * pz, fz + m[6] * px + m[7] * py + m[8] * pz + oz, nullptr, true);
    }
    world_.flushFlyerInstances();
}

void ForestApp::releaseDeckGrown() {
    if (deckGrown_ >= 0 && deckGrown_ < int(deckTrees_.size())) {
        TreeStream::DeckTree &old = deckTrees_[size_t(deckGrown_)];
        if (old.model >= 0) world_.releaseFlyerModel(old.model);
        if (old.kitBase >= 0) world_.releaseFlyerModel(old.kitBase);
        for (const TreeStream::DeckTree::Piece &pc : old.kit)
            if (pc.model >= 0) world_.releaseFlyerModel(pc.model);
        old.model = old.kitBase = -1;
        old.kit.clear();
    }
    deckGrown_ = -1;
}

// THE 1 CM TREES' LIST (see Deck1cmTree): every <dir>/<tree>/tree.txt, the pines first, then by name
void ForestApp::loadDeck1cmList() {
    if (!deck1cm_.empty() || !deck1cm()) return;
    namespace fs = std::filesystem;
    std::error_code ec;
    for (const fs::directory_entry &e : fs::directory_iterator(opt_.deck1cm, ec)) {
        const fs::path txt = e.path() / "tree.txt";
        std::ifstream f(txt);
        if (!f) continue;
        Deck1cmTree t;
        t.dir = e.path().string();
        std::string line;
        while (std::getline(f, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream ss(line);
            std::string w;
            ss >> w;
            if (w == "name") {
                ss >> t.name;
                std::getline(ss >> std::ws, t.label);
            } else if (w == "height") {
                ss >> t.hM;
            } else if (w == "cells") {
                ss >> t.cells;
            } else if (w == "cell") {   // (metres a cell -- building.bat's 10 cm buildings say 0.1)
                ss >> t.cell;
            } else if (w == "span") {   // (its widest footprint, metres -- frameDeck1cm)
                ss >> t.span;
            } else if (w == "block") {
                Deck1cmTree::Block b;
                ss >> b.file >> b.ox >> b.oy >> b.oz;
                if (!b.file.empty()) t.blocks.push_back(b);
            }
        }
        if (!t.blocks.empty()) deck1cm_.push_back(std::move(t));
    }
    std::sort(deck1cm_.begin(), deck1cm_.end(), [](const Deck1cmTree &a, const Deck1cmTree &b) {
        const bool pa = a.label.find("pine") != std::string::npos, pb = b.label.find("pine") != std::string::npos;
        return pa != pb ? pa : a.name < b.name;
    });
    std::printf("v2: 1 cm deck -- %zu trees in %s\n", deck1cm_.size(), opt_.deck1cm.c_str());
    for (size_t i = 0; i < deck1cm_.size(); ++i)
        std::printf("  1cm %2zu  %-8s %-16s %5.1f m, %ld cells in %zu blocks\n", i + 1, deck1cm_[i].name.c_str(),
                    deck1cm_[i].label.c_str(), double(deck1cm_[i].hM), deck1cm_[i].cells, deck1cm_[i].blocks.size());
    std::fflush(stdout);
}

// THE 1 CM TREE ON THE DECK: its blocks loaded when it changes (the last tree's let go first), in ONE flyer batch -- the
// deck trees' fix for a frozen frame a model -- and every frame each block at its corner: the trunk's foot on the deck's
// middle, the .vox's z the world's y, a tenth of the flyer's 10 cm scale
void ForestApp::publishDeck1cm() {
    loadDeck1cmList();
    if (deck1cm_.empty()) return;
    deck1cmAt_ = std::clamp(deck1cmAt_, 0, int(deck1cm_.size()) - 1);
    if (!deck1cmBooted_) return;   // (the first frame brings it in -- see deck1cmBooted_)
    if (deck1cmLoaded_ != deck1cmAt_) {
        using Clk = std::chrono::steady_clock;
        const Clk::time_point t0 = Clk::now();
        if (deck1cmLoaded_ >= 0 && deck1cmLoaded_ < int(deck1cm_.size()))
            for (Deck1cmTree::Block &b : deck1cm_[size_t(deck1cmLoaded_)].blocks)
                if (b.model >= 0) world_.releaseFlyerModel(b.model), b.model = -1;
        Deck1cmTree &t = deck1cm_[size_t(deck1cmAt_)];
        world_.beginFlyerBatch();
        int bad = 0;
        for (Deck1cmTree::Block &b : t.blocks) {
            VoxModel vm;
            std::string err;
            if (!voxLoad(t.dir + "/" + b.file, &vm, &err) || vm.sx <= 0) {
                ++bad;
                continue;
            }
            int sx = 0, sy = 0, sz = 0;
            b.model = world_.addFlyerModel(vm, "1cm tree", &sx, &sy, &sz, /*keepVoxels=*/false, World::kLifeMatch,
                                           /*avoidFoliage=*/false);
        }
        world_.endFlyerBatch();
        world_.assignModelTables();   // (models added after the load's tables: their own colour tables -- the caves' trap)
        deck1cmLoaded_ = deck1cmAt_;
        // (building.bat: framed as each one COMES IN -- the stage's own framing ran before the first was loaded, and the
        //  room's setup moved the eye after it: the opening view was the empty cove)
        if (t.cell >= 0.05f) frameDeck1cm();
        std::printf("v2: 1 cm deck -- %s (%s), %zu blocks in %.0f ms%s\n", t.name.c_str(), t.label.c_str(), t.blocks.size(),
                    std::chrono::duration<double, std::milli>(Clk::now() - t0).count(), bad ? " -- SOME BLOCKS FAILED TO LOAD" : "");
        std::fflush(stdout);
    }
    const Deck1cmTree &t = deck1cm_[size_t(deck1cmAt_)];
    const Vec3 c = World::stageCentre();
    const float kCell = t.cell;                // a cell, metres (1 cm the scans, 10 cm building.bat's buildings)
    const float kScale = kCell / VOXEL_M;      // (meshed at VOXEL_M a cell, drawn at its own size)
    const float m[9] = {kScale, 0, 0, 0, kScale, 0, 0, 0, kScale};
    int n = 0;
    for (const Deck1cmTree::Block &b : t.blocks) {
        if (b.model < 0 || n >= kCaveSlots) continue;
        // (building.bat: the FIRST block in the deck's subject slot -- the white room's cinema orbit follows kBunnySlot0,
        //  so it frames the building, circles it slowly and turns with a drag, as the asset editor's trees; the rest in
        //  the cave slots as before)
        const int slot = deckVr() && n == 0 ? kBunnySlot0 : kCaveSlot0 + n;
        world_.setFlyerInstance(slot, b.model, m, c.x + float(b.ox) * kCell, c.y + float(b.oz) * kCell,
                                c.z + float(b.oy) * kCell, nullptr, true);
        ++n;
    }
    for (int i = n; i < deck1cmShown_; ++i) world_.setFlyerInstance(kCaveSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    deck1cmShown_ = n;
    // (building.bat: the room's orbit stood back for THIS building -- its distance is fixed for the trees and the headset,
    //  and a 25 m lighthouse overflowed it; the aim at the box's middle, the orbit's anchor. Opening zoom 1.667: the whole
    //  building fits at it, the wheel still zooms from there)
    if (deckVr() && t.cell >= 0.05f && cinema_) {
        const float need = std::max(t.span * 1.15f, t.hM * 1.45f) + 4.0f;
        cineBaseDist_ = need / 1.667f;
        cineLookUp_ = 0.42f * t.hM;   // (the anchor sits at the building's foot: aim up to its middle)
    }
    world_.flushFlyerInstances();
}

// BUILDING.BAT'S EYE (user 2026-11-09: ten buildings to step through with , and .): flying -- the deck's fence is the
// walker's -- stood back on the front-left diagonal (the buildings' doors face -z and -x) by enough to hold the whole
// plot and the height in the frame, the aim at the middle of the building's height
void ForestApp::frameDeck1cm() {
    if (deck1cm_.empty() || deckVr()) return;   // (in the white room the cinema orbit frames it -- see publishDeck1cm)
    const Deck1cmTree &t = deck1cm_[size_t(std::clamp(deck1cmAt_, 0, int(deck1cm_.size()) - 1))];
    const Vec3 c = World::stageCentre();
    const float span = t.span > 0.0f ? t.span : 20.0f, h = t.hM;
    const float d = std::max(span * 1.05f, h * 1.15f) + 4.0f;
    player_.fly = true;
    player_.pos = Vec3(c.x - d * 0.62f, c.y + std::max(2.0f, h * 0.38f + span * 0.18f), c.z - d * 0.78f);
    pos_ = player_.eyePosition();
    held_.shown = false;   // (a picture of the building, not of the hand)
    lookAt(Vec3(c.x, c.y + h * 0.4f, c.z));
}

// [F] THE DECK'S TREE FELLS ITSELF (asset.bat -- user 2026-12-07: "if I press [a key], the tree auto fells on the
// platform"; [L] stays the line-up card). The shown tree's own voxels, grown again from its slot (TreeStream::deckVoxels --
// deterministic, the drawn model's), become ONE felled body standing where it stood (World::fellDeckTree), cut clean through
// at its foot, under physics.bat's raw rules (asset.bat sets V2_RAW_PHYSICS / V2_FELL_RAW / V2_FELL_PHYSICS / V2_JOLT=0): its
// own green weight, a few degrees' lean away from you, and gravity -- nothing scripted. It lands, breaks into its pieces on
// the impact, and they lie on a floor laid under the deck (wider than the deck: a 50 m tree lies far past its 16 m).
// [F] again, or a step to another tree, clears it and the tree stands again
bool ForestApp::deckFellStand() {
    if (gDeckFelledIx < 0) return false;
    world_.clearLoose(physics_);   // (the tree and every piece of it -- the deck has nothing else loose)
    if (gDeckFellFloor >= 0) physics_.removeStatic(gDeckFellFloor, false);
    gDeckFellFloor = -1;
    gDeckFelledIx = -1;
    gDeckShownModel = -1;          // (comes back in clean -- a new tree on the deck: publishDeckTree's history reset)
    return true;
}

void ForestApp::deckFell() {
    if (deckFellStand()) {
        publishDeckTree();
        parrotNote_ = "tree: standing";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: deck fell -- cleared, the tree stands again\n");
        std::fflush(stdout);
        return;
    }
    if (!physics_.available() || deckTrees_.empty()) return;
    const TreeStream::DeckTree &t = deckTrees_[size_t(std::clamp(deckTree_, 0, int(deckTrees_.size()) - 1))];
    // A TREE ONLY: the pines' slots, the aspens (1000..) and the scanned firs (3000..) -- not the ferns', the mushrooms' or
    // the saplings' line-ups (3500.., 9000), and not a boulder (it does not sway)
    const bool tree = t.slot >= 0 && t.sways && (t.slot < pinegen::kPgLiveCount || (t.slot >= 1000 && t.slot < 3500));
    if (!tree || t.model < 0) {
        parrotNote_ = "only a tree can be felled";
        parrotNoteAtMs_ = simMs_;
        return;
    }
    const VoxModel vm = TreeStream::deckVoxels(t.slot);
    const float rho = t.slot < pinegen::kPgLiveCount ? pinegen::pgGreenDensity(pinegen::kPgSlotSpecs[size_t(t.slot)].kind)
                      : t.slot >= 3000                ? pinegen::pgGreenDensity(pinegen::kPgDouglasFirW)
                                                      : pinegen::pgGreenDensity(pinegen::kPgQAspen);
    const Vec3 c = World::stageCentre();
    // THE FLOOR FIRST, so it is there on the body's first step: one box, its top the deck's, 200 m across
    {
        VoxBox fl;
        fl.cx = c.x, fl.cz = c.z, fl.hx = fl.hz = 100.0f, fl.hy = 1.0f;
        fl.cy = World::stageFloorY() - fl.hy;
        // (holdsTrees FALSE: a window that "holds trees" is one a FALLING tree passes through -- v2FelledVsTrees. True,
        //  the first take dropped the tree straight through it, 640 m into the void: 12-07, "it slows down randomly")
        gDeckFellFloor = physics_.addStaticBoxes(&fl, 1, /*holdsTrees=*/false);
    }
    // ...AND IT GOES OVER AWAY FROM YOU, so the whole fall is in front of you (straight away along your look if you stand on it)
    float dx = c.x - player_.pos.x, dz = c.z - player_.pos.z;
    if (dx * dx + dz * dz < 0.25f) {
        const Vec3 fw = forward();
        dx = fw.x, dz = fw.z;
    }
    constexpr float kLeanRad = 6.0f * 0.017453293f;   // (rawLeanOf's 3-8 degrees, its middle)
    const int slot = world_.fellDeckTree(physics_, vm, t.model, c, t.groundVox, rho, kLeanRad, dx, dz, simMs_);
    if (slot < 0) {
        if (gDeckFellFloor >= 0) physics_.removeStatic(gDeckFellFloor, false);
        gDeckFellFloor = -1;
        parrotNote_ = "the tree could not be felled";
        parrotNoteAtMs_ = simMs_;
        return;
    }
    gDeckFelledIx = deckTree_;
    publishDeckTree();   // (the standing tree off the deck -- the felled body is drawn in its place)
    parrotNote_ = "timber!";
    parrotNoteAtMs_ = simMs_;
    std::printf("v2: deck fell -- %s (%.1f m) goes over, %.0f kg/m^3 green\n", t.name, double(t.hM), double(rho));
    std::fflush(stdout);
}

// [,] the tree before, [.] the next, round the list
bool ForestApp::deckTreeKey(const Falcor::KeyboardEvent &e) {
    if (e.type != Falcor::KeyboardEvent::Type::KeyPressed) return false;
    // [F] FELLS THE SHOWN TREE (asset.bat, user 2026-12-07) -- the tree shelf only, not the animals, the apple or 1 cm.
    // Off the controls list (new keybinds stay off it)
    if (e.key == Falcor::Input::Key::F && !deckCow() && !deckApple() && !deck1cm() && !videoEdit_.isOpen()) {
        deckFell();
        return true;
    }
    const int d = e.key == Falcor::Input::Key::Comma ? -1 : e.key == Falcor::Input::Key::Period ? 1 : 0;
    if (d == 0) return false;
    stepDeckTree(d);
    return true;
}

// ...AND THE WHEEL (user 2026-10-26: "put every tree in the world in the asset editor cycle. let me scroll the wheel to
// select a different one on the platform"): a notch a tree, up the next, as the hand's items go -- round the list, which
// is every tree model the world has (TreeStream::deckTrees: the conifers, the aspens, the Sierra's and the Great
// Basin's species, the desert's cacti and palo verdes)
void ForestApp::stepDeckTree(int d) {
    if (deckCow()) {   // (asseteditor.bat: the animals -- see publishDeckCow)
        if (d == 0 || deckAnimals_.empty()) return;
        deckAnimal_ += d;
        publishDeckTree();
        return;
    }
    if (deck1cm()) {
        loadDeck1cmList();
        const int n = int(deck1cm_.size());
        if (n == 0 || d == 0) return;
        deck1cmAt_ = ((deck1cmAt_ + d) % n + n) % n;
        const Deck1cmTree &t = deck1cm_[size_t(deck1cmAt_)];
        std::printf("v2: 1 cm deck tree %d/%d -- %s %s, %.1f m\n", deck1cmAt_ + 1, n, t.name.c_str(), t.label.c_str(), double(t.hM));
        publishDeck1cm();
        if (t.cell >= 0.05f) frameDeck1cm();   // (building.bat: each building framed whole as it comes on)
        return;
    }
    const int n = int(deckTrees_.size());
    if (n == 0 || d == 0) return;
    deckTree_ = ((deckTree_ + d) % n + n) % n;
    const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
    std::printf("v2: deck tree %d/%d -- %s, %.1f m\n", deckTree_ + 1, n, t.name, double(t.hM));
    publishDeckTree();
}

// THE VR SHOWCASE (vr.bat, --deck-vr; user 2026-11-06: "make me a vr showcase in the engine itself. give me a vr.bat file
// for it. I want you to set it up exactly like the current webgpu scene. put it in cinema mode with the vr headset being
// the focus. the player should not be able to control a player here"). The page's scene in the engine's own light:
//   the headset (vrheadset.h's smooth mesh) floating over a smooth white plinth on the dark deck (World::stageDark), a
//   lamp straight above it (the page's spotlight: a glowing disc, an emitter), the game's Sierra trees, shrubs and
//   boulders round it (the asset library's, as the page has them -- the small trees: "dont choose the super tall
//   trees"), and the game's three songbirds (songgen's hummingbird painted as the blue jay, the robin and the cardinal,
//   as Birds paints them) perching in the trees, flying and landing on others; the title over the cinema; the camera the
//   page's, held still on the headset.
// THE PAGE'S UNITS AS PROPORTIONS: its headset is 2 across, here kVrU each -- the engine's 10 cm voxels make the trees
// full size, so the headset is grown (kVrSize) to stand among them rather than the trees shrunk.
namespace {
constexpr float kVrSize = 15.0f;                          // the headset at 15x its real ~20 cm: ~3 m across
constexpr float kVrU = 1.5f;                              // one of the page's units, in metres
constexpr float kVrPlinthR = 1.95f * kVrU, kVrPlinthH = 0.64f * kVrU;
// THE PODIUMS (user 2026-11-06, the reference picture: three pale wooden drums, the tall one at the back, a middling one
// to its left and a short one in front on the right) -- each where it stands seen from the camera (metres to the
// camera's right, metres toward it), its radius and height; the headset floats over the first, the tallest
struct VrPodium { float right, toward, r, h; };
// (the headset's 25% wider -- user 2026-11-06: "make the vr platform 25% bigger/wider circumference": 1.7 -> 2.125 m,
//  the other two moved out to clear it)
constexpr VrPodium kVrPodium[] = {{0.0f, 0.0f, 2.125f, 2.2f}, {-4.0f, 1.2f, 1.8f, 1.5f}, {0.5f, 4.2f, 1.9f, 0.85f}};
// ONE PODIUM ONLY, THE HEADSET'S (user 2026-11-06: "remove the other 2 platforms. keep the vr only platform") -- the
// first kVrPodiumN are built and spot-lit; and no Corne (kVrKeyboard -- "remove the corne keyboard from it")
constexpr int kVrPodiumN = 1;
constexpr bool kVrKeyboard = false;
// THE CAMERA CIRCLES THE HEADSET BY ITSELF (user, same day: "have it rotate around the vr headset slowly"): kVrOrbitW
// rad/s (~a minute a turn) -- a drag still steers, and the circling carries on from where it leaves it
constexpr float kVrOrbitW = 0.0f;
// which compile of this file built the showcase (publishDeckVr): a hash of its __DATE__ __TIME__ (FNV-1a)
constexpr unsigned vrStampHash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) h = (h ^ unsigned((unsigned char)*s++)) * 16777619u;
    return h;
}
// THE BUCK'S WALK (life/deer_buck, clips.json "walk": 16 frames at 11.3 a second, ~1.6 m/s; the game's march table
// walks it at 1.45): an oval kVrDeerA wide and kVrDeerB deep, kVrDeerToward behind the podium -- the background
constexpr int kVrDeerFrames = 16;
// THE BEARS' WALKS (life/bear and life/bear_cub clips.json "walk": 24 frames each; 9.05 fps at 0.94 m/s, 12.8 at 0.62)
constexpr int kVrBearFrames = 24;
constexpr float kVrBearFps = 9.051f, kVrBearSpeed = 0.942f, kVrCubFps = 12.8f, kVrCubSpeed = 0.624f;
constexpr float kVrDoeSpeed = 1.568f;   // (life/deer_doe clips.json "walk": 16 frames at 11.3, 1.57 m/s)
// (6.5 x 1.6 at -7.5 since the nine big trees -- inside their ring, behind the bushes)
// ROUND THE PODIUM (user 2026-11-07: "make the deer walk around the podium instead of just back and forth"): the oval
// (was 6.5 x 1.6 at -7.5 -- seen from the camera, side to side) is now a circle on the podium's middle, 5.6 m out:
// clear of the three bushes behind (4.3-4.4 m) and the low one in front (3.3 m), well inside the camera (13 m)
constexpr float kVrDeerFps = 11.314f, kVrDeerSpeed = 1.45f, kVrDeerA = 5.6f, kVrDeerB = 5.6f, kVrDeerToward = 0.0f;   // (OFF -- user 2026-11-06: "remove the rotate the camera circles the headset feature")
constexpr float kVrHeadUp = 2.2f + 1.05f;                 // the headset's middle over the deck: over the tall podium
constexpr float kVrLampUp = kVrHeadUp + 3.4f * kVrU;      // the lamp over the deck
constexpr float kVrLampR = 1.2f;
constexpr float kVrSpotI = 0.0f;                          // the spotlight's intensity (160: ~4 on the old plinth; 0 off)
// the podiums' three spotlights (publishVrSpot): how high over each top, the gain, and bulbRadiance's white
// (9 m up, was 7 -- with the soft-box spot, user 2026-11-06 "the shadows dont look very good": higher, the podium's own
//  shadow round its foot is a narrower, softer band)
constexpr float kVrPodSpotUp = 9.0f, kVrPodSpotGain = 90.0f, kVrPodSpotI = 2.0f;
constexpr float kVrRingGain = 0.0f;                       // each of an ear ring's six point lights -- OFF: the ring is a real light now
constexpr float kVrKbdW = 1.275f;                         // the Corne's width over its podium's radius (1.7, then 25% smaller)
constexpr float kVrKbdFloat = 0.55f, kVrKbdBob = 0.12f;   // the Corne floating: its rest over the podium, its rise and fall (m)
constexpr float kVrBob = 0.16f, kVrBobW = 1.3f;           // the headset's rise and fall (m) and its pace (rad/s: ~5 s a breath)
// THE RED / LIME STUDIO (user 2026-11-06: "setup lights where half the room is red and the other half is lime green"):
// a cluster of lights each side, out to the camera's left (red) and right (lime), and a soft white over the top
// (the top one is the KEY since 2026-11-06 -- 90, overhead, over the middle; the sides and the wall fill under it, so
//  everything -- the buck too -- has a shadow under it that reads: "the deer doesnt seem to have a shadow")
constexpr float kVrSideGain = 30.0f, kVrWallGain = 90.0f, kVrTopGain = 90.0f;   // (front-side, back-wall, top -- gains, not watts)
constexpr float kVrLimeShare = 0.4f;                      // lime's gains against red's: lime is ~3x as bright a colour
// ...NOW WHITE (user 2026-11-06: "make the studio lights white instead of green and red"): the same lights, all white
// (code 600), at gains that keep the room as bright as the red / lime did (white is ~4x red's brightness a gain)
constexpr bool kVrStudioWhite = true;   // (red / lime tried again 2026-11-06, then "go back")
// NATURAL SUNLIGHT (user 2026-11-06: "can you use natural sunlight"): the shadow-only shell off, so the sun (vr.bat's
// --time 11) comes in through the cove (which no shadow ray meets) and its white walls bounce it back as the fill; the
// studio's lamps and the podium's spotlight off. kVrSunExposure: the exposure for it (set every frame -- live-tunable)
constexpr bool kVrSunlight = true;   // (back on -- the red / lime room was tried and taken back, user 2026-11-06: "go back")
// THE APPLE ROOM'S SUNBEAMS (user 2026-12-03, after the website got painted-on rays: "can you build the sunrays in the
// actual scene?" + "put the sun rays on the right side, not left"; V2_APPLE_RAYS=1, apple.bat's room only): real shafts --
// the sun from the camera's RIGHT, a little behind the apple, cut into beams by a big SHADOW-ONLY window between it and
// the room (no camera or bounce ray meets it -- World::shadowOnlySlot -- but the sun's shadow rays and the fog's do), and
// the fog volume marched indoors in fine steps (Tracer::roomFog) with its cells pinned round the apple. Every knob reads
// an env var once so a still can be retuned without a build: V2_RAYS_EL (sun height, deg), V2_RAYS_BACK (deg past the
// apple, away from the camera), V2_RAYS_TWIST (deg the slits turn off edge-on), V2_RAYS_FOG (sigma, 1/m),
// V2_RAYS_GAIN (the sun's share in the air), V2_RAYS_AMB (the dome's), V2_RAYS_DIST (window from the apple, m).
struct AppleRays {
    bool on = false;
    float elDeg = 34.0f, backDeg = 14.0f, twistDeg = 0.0f, fog = 0.02f, gain = 40.0f, amb = 0.05f, dist = 11.0f;
};
static const AppleRays &appleRays() {
    static const AppleRays r = [] {
        AppleRays a;
        const char *on = std::getenv("V2_APPLE_RAYS");
        a.on = on && *on && std::atoi(on) != 0;
        auto f = [](const char *k, float &v) { if (const char *e = std::getenv(k)) if (*e) v = float(std::atof(e)); };
        f("V2_RAYS_EL", a.elDeg), f("V2_RAYS_BACK", a.backDeg), f("V2_RAYS_TWIST", a.twistDeg), f("V2_RAYS_FOG", a.fog);
        f("V2_RAYS_GAIN", a.gain), f("V2_RAYS_AMB", a.amb), f("V2_RAYS_DIST", a.dist);
        return a;
    }();
    return r;
}
// toward the sun: the camera's right (cos yaw, 0, -sin yaw -- the room's camRight), turned backDeg away from the camera,
// up elDeg (the apple take's camera looks along -toward, kVrCamYaw)
static Vec3 appleRaysSun(float camYaw) {
    const AppleRays &r = appleRays();
    const float el = r.elDeg * (3.14159265f / 180.0f), bk = r.backDeg * (3.14159265f / 180.0f);
    const Vec3 right(std::cos(camYaw), 0.0f, -std::sin(camYaw)), toward(std::sin(camYaw), 0.0f, std::cos(camYaw));
    return normalize(right * (std::cos(el) * std::cos(bk)) - toward * (std::cos(el) * std::sin(bk)) + Vec3(0.0f, std::sin(el), 0.0f));
}
constexpr float kVrStudioExposure = 0.3f;   // the studio's exposure (the red / lime room was tuned at 0.3)
// (0.28 read dark -- user 2026-11-06: "make it lighter"; 0.45: "brighter still"; 0.7: "way too much exposer"; 0.5 still
//  blown -- the white room's bounce was the cause: the room is an off-white now (vrheadset.h kDome), and 0.4)
constexpr float kVrSunExposure = 0.4f;
constexpr float kVrSkyGlow = 2.2f;
constexpr float kVrSpinW = 0.3f;   // the headset's turn on its podium, rad/s (~21 s a turn) (reversed and BACK again 2026-11-07: "revert the spin of the headset back to normal")   // the sky's strength (Trace.cs.slang skyGlow: its horizon ~0.75 x this, linear)
constexpr float kVrWhiteSide = 6.0f, kVrWhiteWall = 12.0f;   // (fills -- were 10 / 18, before the top became the key)
constexpr float kVrRoomR = 22.0f;
// asseteditor.bat's room (--deck-vr-trees): the deck's trees reach ~58 m, so a cove 100 m to its curve, 60 m walls
constexpr float kVrTreeRoomR = 100.0f, kVrTreeFillet = 20.0f, kVrTreeWall = 60.0f;                         // the cove's flat floor (vr::buildCove), then its 8 m fillet
constexpr float kVrSoilR = 5.6f * kVrU;                   // the page's soil disc under the trees
// the camera: from the headset's front LEFT (user 2026-11-06, a screenshot: "keep it in this position" -- the visor to
// the right, the left ear ring to the left; it was the page's front right, atan2(3.3, 4.6))
constexpr float kVrCamYaw = -0.6214f;
// (the redesign's group is ~11 m across: the camera 19 m back frames it whole at the page's 30-degree lens)
constexpr float kVrCamPitch = 0.2f, kVrCamDist = 13.0f;   // (13 m with the one podium -- was 16 for the three)
constexpr float kVrLookUp = -0.7f;                        // (below the headset: the podium under it in the frame too)
struct VrNat { const char *file; char kind; };            // t tree, s shrub, r rock
// THE SPRIGS (the reference's green leaves peeking from behind the podiums): the library's leafy green shrubs, each at
// its place seen from the camera (right, toward, metres) -- no trees, no boulders since the redesign
struct VrSprig { const char *file; float right, toward; };
const VrSprig kVrSprig[] = {
    // (all green: the dogwood and the oaks had autumn's orange in them -- mountain alder and snowberry have none)
    // (2026-11-06, the one podium: "rearrange the bushes better" -- "put them more in the background": behind it, one
    //  each side and one between, the tall alder at the back left -- framing it, none in front of it)
    {"library/shrubs/snowberry/017_snowberry_130cm.vox", -0.4f, -4.3f},
    {"library/shrubs/mountain-alder/041_mountain-alder_200cm.vox", -3.3f, -2.9f},
    {"library/shrubs/snowberry/018_snowberry_180cm.vox", 3.5f, -2.5f},
};
// ...AND ONE IN FRONT (user 2026-11-06: "can you put a bush in front of the circular platform"): a low one, front left,
// so it covers the podium's foot and not the headset. (Its own constant: kVrSprig growing a row is a size change a live
// reload refuses.)
const VrSprig kVrSprigFront = {"library/shrubs/snowberry/017_snowberry_130cm.vox", -1.3f, 3.0f};
// THE WORD "VR" ON THE FLOOR, IN 10 cm VOXELS (user 2026-11-07: "put the text vr in the scene using 10cm voxels. put it
// here" -- a ring drawn on the floor in front of the podium, bottom centre of the shot -- then "have the v be a red and the
// r a lime green. make them textured as well with a smooth gradient"): px3's own "vr" (3x3-pixel.otf, the site's face;
// 8 x 4 of its squares), each square kVrWordS x kVrWordS voxels, kVrWordD deep, standing on the floor facing the camera,
// its middle kVrWordRight / kVrWordToward from the podium's (camera frame, metres) -- clear of the front bush (3.3 m out)
// and inside the buck's 5.6 m walk. Each letter a gradient, light at its top left to deep at its bottom right, and every
// voxel a touch lighter or darker over it (the headset's pixel texture) -- the red and lime of the headset's two halves.
constexpr bool kVrWord = true;
constexpr int kVrWordS = 3, kVrWordD = 3;
constexpr float kVrWordRight = 0.3f, kVrWordToward = 4.4f;
// THE TREES ROUND IT (user 2026-11-06: "put trees around the platform as well. similar to what we had before in
// webgpu"): the page's small Sierra trees, not the tall ones -- kVrTreeN of them seeded between kVrTreeR0 and kVrTreeR1 m
// from the podium's middle, round its sides and back (inside the buck's walk, which comes no nearer than 7.4 m)
// ...NOW THE USER'S NINE, by their numbers on the asset editor's deck (user 2026-11-06: "use tree 20 in the vrheadset
// showcase. 45. 49. 57. 58, 60 64 73 122 as well") -- library/trees/index.csv: 7 m to 26 m, so out in a wider ring
// (kVrTreeR0..R1), one of each, clear of the buck's walk (kVrTreeClear from its oval)
const char *const kVrTree[] = {
    "library/trees/lodgepole-pine/020_lodgepole-pine_16m.vox",                     // 20
    "library/trees/red-fir/045_red-fir_22m.vox",                                   // 45
    "library/trees/singleleaf-pinyon/049_singleleaf-pinyon_07m.vox",               // 49
    "library/trees/engelmann-spruce/057_engelmann-spruce_26m.vox",                 // 57
    "library/trees/engelmann-spruce/058_engelmann-spruce_18m.vox",                 // 58
    "library/trees/engelmann-spruce/060_engelmann-spruce_15m.vox",                 // 60
    "library/trees/subalpine-fir/064_subalpine-fir_15m.vox",                       // 64
    "library/trees/blue-spruce/073_blue-spruce_22m.vox",                           // 73
    "library/trees/mountain-hemlock-yosemite/122_mountain-hemlock-yosemite_22m.vox",   // 122
};
constexpr int kVrTreeN = 9;
constexpr float kVrTreeR0 = 11.0f, kVrTreeR1 = 17.0f, kVrTreeClear = 3.5f;
// THE LAWN (user 2026-11-06: "add grass" -> "fill in the patches" + "you also generated the patches of grass in squares
// which is wrong"): ONE CONTINUOUS MEADOW over the floor, grown here in kVrLawnTiles x kVrLawnTiles tiles of kVrLawnTileM
// that meet edge to edge (each its own model, so the gusts can move them -- all together, so no seam opens), its edge the
// floor's circle (kVrLawnR) broken by noise. Blades 1-4 voxels (10-40 cm), their height and the greens varying smoothly
// over the ground (value noise), and FLOWERS among them (kVrFlowerFill: a stem and a head, the head's colour shared by
// the flowers of a few metres -- a patch of yellow here, of purple there, as a meadow has)
constexpr int kVrLawnTiles = 4;
// (the flowers are THE GAME'S since 2026-11-06 -- user: "use the flowers from the game, not ones generated": plantgen's
//  generateFlowers, the six the wood is planted with -- shooting star, pussypaws, penstemon, lupine and the rest -- set
//  into the lawn's tiles in clumps of one kind; kVrFlowerFill a column)
// (THE LAWN TO THE SKY since 2026-11-06 -- user: "there seems to be a flat colored plane in the distance: remove it": the
// floor showed bare between the lawn's edge, ~20 m, and the cove's curve, 22 m. Now the lawn runs INTO the curve, its
// broken edge 22-23.6 m out, the tiles 11.8 m (4 x 4 = 47 m across), so grass meets the sky with no floor between)
constexpr float kVrLawnTileM = 11.8f, kVrLawnR = 23.6f, kVrLawnFill = 0.525f, kVrFlowerFill = 0.0045f;   // (0.93 -> 0.70 -> 0.525: 25% sparser, twice)
// ...AND THE GAME'S MUSHROOMS AND ROCKS (user 2026-11-06: "add flowers, muchrooms, rocks, make it resemble the game
// itself"): the asset library's -- the mushrooms in little clumps by the trees' feet (the game's fruit off a living
// tree's roots), the boulders the small ones, scattered
// (THE GAME'S BIG RED ONES since 2026-11-06 -- user: "use the bigger red mushrooms from the game, not the smaller ones":
//  the wood's amanitas, foilage/amanita, the medium and the large -- 1.2 m and 1.7 m)
const char *const kVrMushroom[] = {
    "game/assets/foilage/amanita/amanita_1.vox",
    "game/assets/foilage/amanita/amanita_2.vox",
};
const char *const kVrRock[] = {
    // (MEDIUM ONES since 2026-11-06 -- user: "put medium rocks on the field, you have tiny rocks": 1.3-1.6 m, were 0.6-0.8)
    "library/rocks/025_boulder_130cm.vox", "library/rocks/030_boulder_140cm.vox", "library/rocks/032_boulder_150cm.vox",
    "library/rocks/036_boulder_150cm.vox", "library/rocks/043_boulder_160cm.vox", "library/rocks/046_boulder_140cm.vox",
};
constexpr int kVrMushroomN = 10, kVrRockN = 10;
// THE SWAY (user 2026-11-06: "make all the foilage sway"): every tree, bush and grass patch leans with the wind -- a shear,
// so its foot stays put and its top moves most -- a gust travelling across the room along kVrWind. The lean a metre up:
constexpr float kVrSwayTree = 0.012f, kVrSwaySprig = 0.03f, kVrSwayGrass = 0.12f;
constexpr float kVrWindX = 0.93f, kVrWindZ = 0.37f;
// THE GROUND RISES AND FALLS (user 2026-11-06: "make the terrain have height varation like the real game"): a slow two-scale
// noise, up to kVrHillMaxM, flat round the podium (to 4.5 m, rising by 8) and flat again at the lawn's edge (14-17.5 m), so
// it meets the cove's floor. In metres over the floor, x z from the middle; in the game's 10 cm steps (vrHillVox).
// BACK TO THE SIMPLE ONE (user 2026-11-06: "remove the grass, remove the flowers. go back to the simple 3 bushes build"
// -- with a shot of it: the podium, the headset and the bushes in a plain off-white cove; "keep the natural lighting"):
// kVrMeadow -- the lawn (grass, flowers, the dirt and its hills), the trees, the mushrooms, the rocks; kVrAnimals -- the
// buck, the doe, the bear and her cubs. Off, not deleted: each comes back by its switch.
// (...THE BUCK STAYS -- user, the same minute: "also keep the buck": kVrAnimals on, kVrHerd -- the doe, the bear and her
//  cubs -- off)
constexpr bool kVrMeadow = false, kVrAnimals = true, kVrHerd = false;
constexpr float kVrHillMaxM = kVrMeadow ? 0.85f : 0.0f;   // (no meadow, no hills: the floor flat)
constexpr int kVrHillVox = 9;
inline float vrHash2(int a, int b, uint32_t salt) {
    uint32_t h = uint32_t(a) * 0x8DA6B343u ^ uint32_t(b) * 0xD8163841u ^ salt * 0xCB1AB31Fu;
    h ^= h >> 13, h *= 0x5BD1E995u, h ^= h >> 15;
    return float(h & 0xFFFFFFu) / float(0x1000000u);
}
inline float vrNoise(float x, float z, float cell, uint32_t salt) {
    const float fx = x / cell, fz = z / cell;
    const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
    const float u = fx - float(ix), v = fz - float(iz), su = u * u * (3.0f - 2.0f * u), sv = v * v * (3.0f - 2.0f * v);
    const float a = vrHash2(ix, iz, salt), b = vrHash2(ix + 1, iz, salt), cc = vrHash2(ix, iz + 1, salt), d = vrHash2(ix + 1, iz + 1, salt);
    return (a + (b - a) * su) + ((cc + (d - cc) * su) - (a + (b - a) * su)) * sv;
}
inline float vrSmooth(float e0, float e1, float x) {
    const float k = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return k * k * (3.0f - 2.0f * k);
}
inline float vrHillM(float x, float z) {
    const float r = std::hypot(x, z);
    const float fade = vrSmooth(4.5f, 8.0f, r) * (1.0f - vrSmooth(14.0f, 17.5f, r));
    const float n = 0.6f * vrNoise(x, z, 8.0f, 101u) + 0.4f * vrNoise(x, z, 3.5f, 103u);
    return kVrHillMaxM * fade * std::min(1.0f, 1.25f * n * n + 0.25f * n);
}
inline int vrHillVox(float x, float z) { return std::clamp(int(std::lround(vrHillM(x, z) / VOXEL_M)), 0, kVrHillVox); }
// ...the lowest step under a foot `rad` metres round (so a thing stands on the hill, never over a dip): metres
inline float vrHillUnder(float x, float z, float rad) {
    int lo = vrHillVox(x, z);
    for (int k = 0; k < 6; ++k) {
        const float a = 1.0471976f * float(k);
        lo = std::min(lo, vrHillVox(x + rad * std::cos(a), z + rad * std::sin(a)));
    }
    return float(lo) * VOXEL_M;
}
// a turn about the vertical, row-major (world = m * local + t): local -z (a songbird's facing) goes to (-sin a, 0, -cos a)
void vrYaw(float a, float *m) {
    const float c = std::cos(a), s = std::sin(a);
    const float r[9] = {c, 0.0f, s, 0.0f, 1.0f, 0.0f, -s, 0.0f, c};
    std::copy(r, r + 9, m);
}
Vec3 vrMul(const float *m, const Vec3 &v) {
    return Vec3(m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z);
}
Vec3 vrBez(const Vec3 *P, float s) {
    const float u = 1.0f - s;
    return P[0] * (u * u * u) + P[1] * (3.0f * u * u * s) + P[2] * (3.0f * u * s * s) + P[3] * (s * s * s);
}
Vec3 vrBezD(const Vec3 *P, float s) {
    const float u = 1.0f - s;
    return (P[1] - P[0]) * (3.0f * u * u) + (P[2] - P[1]) * (6.0f * u * s) + (P[3] - P[2]) * (3.0f * s * s);
}
}   // namespace

// Its colours go in through a seven-voxel model, one voxel a surface, so they land the way any model's do (the shared
// palette at an exact colour, or the model's own table where the wood has no room) -- then each gets its gloss, the LED
// and the lamp their glow, and the smooth meshes (headset, plinth, lamp) are cloned off that model so they read the same
// table. Then the nature, placed as the page places it, and the songbirds. Once: a model that fails is not retried.
void ForestApp::buildDeckVr() {
    vrTried_ = true;
    const auto t0 = std::chrono::steady_clock::now();
    // THE GLOWS FIRST, as the caves' crystals do it: the shader lights a hit by its material id, so the id must be a
    // SHARED one that nothing else wears (setNoShare) -- a private id would light whatever other model holds it
    auto glow = [&](int surface, const Vec3 &radiance, bool everyBounce = false) {
        bool refused = false;
        const uint8_t id = world_.palette.forModelColor(vr::kSurfaceRgb[size_t(surface) - 1], /*conifer=*/false, /*exact=*/true, 0,
                                                        false, &refused);
        const bool emit = id != mat::AIR && !refused && tracer_.addEmitter(id, radiance, everyBounce);
        std::printf("v2: vr showcase -- glow %d: id %u%s%s\n", surface, unsigned(id), refused ? " REFUSED by the palette" : "",
                    id != mat::AIR && !refused && !emit ? " (emitter table full)" : "");
        if (!emit) return false;
        world_.noteHeldMtl(id);
        world_.palette.setNoShare(id);
        return true;
    };
    // (the ear rings: the page's emissive 6 on 0xff2a1f / 0x8cff1a, linear; the soft boxes one radiance for all three --
    //  see vr::buildStudio)
    // THE EAR RINGS: white (user 2026-11-06), and a REAL light -- an emitter that lights by every bounce (everyBounce),
    // so the cups and the band take its light the way everything takes light here; no point lights faking it
    // (RED AND LIME AGAIN, user 2026-11-06: "bring back the red and lime green leds to the headset led rings" -- the
    //  page's colours, its chase run round each by ringChase: these are the light's level under the chase's ~1.3 mean)
    // (none in asseteditor.bat: no headset, no rings -- and an emitter's id would light a tree's own colour wearing it)
    const bool ledShared = !vrTrees() && glow(vr::kLed, Vec3(1.0f, 0.035f, 0.025f) * 3.0f, /*everyBounce=*/true);
    const bool limeShared = !vrTrees() && glow(vr::kLime, Vec3(0.42f, 1.0f, 0.015f) * 3.0f, /*everyBounce=*/true);
    // (NO LAMP DISC AND NO SOFT BOXES since 2026-11-06 -- user: "the light source looks terrible. just have a spotlight
    //  above it that the player cant see. similar to webgpu version": publishVrSpot, a bulb no ray meets; their two
    //  emitter slots are free again)
    const bool lampShared = false, softShared = false;
    VoxModel vm;
    vm.sx = vr::kSurfaceCount, vm.sy = 1, vm.sz = 1;
    vm.m.resize(size_t(vm.sx));
    for (int s = 1; s <= vr::kSurfaceCount; ++s) {
        vm.m[size_t(s) - 1] = uint8_t(s);
        vm.pal[size_t(s) - 1] = vr::kSurfaceRgb[size_t(s) - 1];
    }
    int bx = 0, by = 0, bz = 0;
    world_.beginFlyerBatch();
    vrBase_ = world_.addFlyerModel(vm, "vr headset colours", &bx, &by, &bz, /*keepVoxels=*/false, /*matchTol=*/0, /*avoidFoliage=*/false);
    world_.endFlyerBatch();
    if (vrBase_ < 0) {
        std::printf("v2: vr headset -- its colour model did not build; nothing on the deck\n");
        std::fflush(stdout);
        return;
    }
    world_.assignModelTables();   // (a model added after the load's tables: its own colour table -- the caves' trap)
    std::array<uint8_t, vr::kSurfaceCount + 1> ids{};
    for (int s = 1; s <= vr::kSurfaceCount; ++s) {
        ids[size_t(s)] = world_.flyerEntryId(vrBase_, s);
        world_.setFlyerLook(vrBase_, ids[size_t(s)], vr::kSurfaceRough[s - 1], vr::kSurfaceSpec[s - 1]);
    }
    world_.uploadMaterials();
    const vr::Built b = vr::buildHeadset(ids, kVrSize);
    vrModel_ = world_.cloneFlyerMesh(vrBase_, b.mesh, b.sx, b.sy, b.sz);
    vrSx_ = b.sx, vrSy_ = b.sy, vrSz_ = b.sz;
    const Vec3 c = World::stageCentre();
    vrPieces_.clear();
    // where a place seen from the camera is: metres to its right and toward it (the camera's own yaw)
    const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw)), camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
    // THE PODIUMS, standing on the deck: pale wooden drums with softly rounded edges (vr::buildPlinth in the wood)
    for (int pi = 0; pi < (vrTrees() ? 0 : kVrPodiumN); ++pi) { const VrPodium &pd = kVrPodium[pi];   // (none for the trees)
        std::array<uint8_t, vr::kSurfaceCount + 1> wood = ids;
        wood[vr::kWhite] = ids[vr::kSoil];   // (the plinth's white, worn as the wood)
        const vr::Built pl = vr::buildPlinth(wood, pd.r, pd.h);
        VrPiece p;
        p.model = world_.cloneFlyerMesh(vrBase_, pl.mesh, pl.sx, pl.sy, pl.sz);
        const Vec3 at = c + camRight * pd.right + camToward * pd.toward;
        p.tx = at.x - pl.origin.x;
        p.ty = c.y + 0.012f - pl.origin.y;   // (on the cove's floor)
        p.tz = at.z - pl.origin.z;
        if (p.model >= 0) vrPieces_.push_back(p);
    }
    // THE COVE ROUND IT ALL (vr::buildCove): the seamless peach room -- the deck's middle at its authored origin
    {
        const vr::Built st = vrTrees() ? vr::buildCove(ids, kVrTreeRoomR, kVrTreeFillet, kVrTreeWall)   // (the trees' -- far bigger)
                                       : vr::buildCove(ids, kVrRoomR, 8.0f, 10.0f);
        VrPiece p;
        p.model = world_.cloneFlyerMesh(vrBase_, st.mesh, st.sx, st.sy, st.sz);
        p.tx = c.x - st.origin.x, p.ty = c.y - st.origin.y, p.tz = c.z - st.origin.z;
        p.backdrop = true;   // (kMaskBackdrop: it hides the sky and the clouds without putting out the sun)
        if (p.model >= 0) vrPieces_.push_back(p);
        std::printf("v2: vr showcase -- the cove: %zu smooth triangles, %.0f m across\n", st.realTris, double(vrTrees() ? 2.0f * (kVrTreeRoomR + kVrTreeFillet) : 2.0f * (kVrRoomR + 8.0f)));
    }
    // THE SUNBEAMS' WINDOW (appleRays, V2_APPLE_RAYS): a plane square to the sun, dist m from the apple toward it, 80 m on a
    // side, SHADOW-ONLY, with slits cut in it -- each slit long along the camera's line of sight (turned twistDeg off it),
    // so the sheet of sun through it is seen near edge-on: a bright blade in the air. The middle slit lights the apple.
    if (deckApple() && appleRays().on) {
        const AppleRays &r = appleRays();
        const Vec3 S = appleRaysSun(kVrCamYaw);
        const Vec3 fwd(-std::sin(kVrCamYaw), 0.0f, -std::cos(kVrCamYaw));   // (the camera's look, level)
        Vec3 L0 = fwd - S * dot(fwd, S);
        L0 = normalize(L0);
        const float tw = r.twistDeg * (3.14159265f / 180.0f);
        const Vec3 L = normalize(L0 * std::cos(tw) + cross(S, L0) * std::sin(tw));
        const Vec3 W = normalize(cross(S, L));
        constexpr float kE = 40.0f;      // the plane's half-size
        // a slit's half-length, along L (V2_RAYS_SLIT) -- short of the camera, 9.5 m off: beams that pass by the lens are
        // huge soft bars across the frame
        // ...AND MOSTLY BEHIND THE APPLE: V2_RAYS_FRONT m toward the camera (L is the camera's look, so -l is toward it),
        // V2_RAYS_BACKL m away -- the beams fall round and behind the apple, not past the lens
        static const float kFront = [] { const char *e = std::getenv("V2_RAYS_FRONT"); return e && *e ? float(std::atof(e)) : 1.5f; }();
        static const float kBackL = [] { const char *e = std::getenv("V2_RAYS_BACKL"); return e && *e ? float(std::atof(e)) : 7.0f; }();
        // the slits across W: middle (m), half-width (m) -- uneven, as light through a slatted barn wall is
        static const float kSlit[][2] = {{-6.2f, 0.32f}, {-3.9f, 0.50f}, {-1.9f, 0.28f}, {0.0f, 0.60f},
                                         {2.0f, 0.34f},  {4.0f, 0.55f},  {6.3f, 0.30f}};
        vr::detail::Part part;
        auto quad = [&](float w0, float w1, float l0, float l1) {
            const uint32_t b = uint32_t(part.p.size());
            part.p.push_back(W * w0 + L * l0), part.p.push_back(W * w1 + L * l0);
            part.p.push_back(W * w1 + L * l1), part.p.push_back(W * w0 + L * l1);
            part.idx.insert(part.idx.end(), {b, b + 1, b + 2, b, b + 2, b + 3, b, b + 2, b + 1, b, b + 3, b + 2});   // (both faces)
        };
        // ...CUT INTO PANES (V2_RAYS_PANE m long, V2_RAYS_BAR m of bar between, a pane centred on the apple; PANE 0 = the
        // whole slit): a long slit throws a SHEET of sun along the line of sight, and the sheets fanned out from the camera
        // in the first still; a pane throws a bar along the sun, and the bars stream in from the right
        static const float kPane = [] { const char *e = std::getenv("V2_RAYS_PANE"); return e && *e ? float(std::atof(e)) : 0.0f; }();
        static const float kBar = [] { const char *e = std::getenv("V2_RAYS_BAR"); return e && *e ? float(std::atof(e)) : 0.9f; }();
        float w = -kE;
        for (const auto &sl : kSlit) {
            const float a = sl[0] - sl[1], z = sl[0] + sl[1];
            quad(w, a, -kE, kE);                                   // the solid run before the slit
            quad(a, z, -kE, -kFront), quad(a, z, kBackL, kE);      // the slit's ends
            if (kPane > 0.0f) {                                    // its bars
                const float per = kPane + kBar;
                for (int k = -int(kFront / per) - 1; k <= int(kBackL / per) + 1; ++k) {
                    const float b0 = std::max(-kFront, k * per + 0.5f * kPane), b1 = std::min(kBackL, k * per + 0.5f * kPane + kBar);
                    if (b1 > b0) quad(a, z, b0, b1);
                }
            }
            w = z;
        }
        quad(w, kE, -kE, kE);
        std::vector<vr::detail::Part> parts{part};
        const vr::Built wb = vr::bake(parts, 1.0f, ids);
        const Vec3 A(c.x, c.y + 0.35f, c.z);   // (the apple's middle, near enough)
        const Vec3 Q = A + S * r.dist;
        VrPiece p;
        p.model = world_.cloneFlyerMesh(vrBase_, wb.mesh, wb.sx, wb.sy, wb.sz);
        p.tx = Q.x - wb.origin.x, p.ty = Q.y - wb.origin.y, p.tz = Q.z - wb.origin.z;
        p.shadowOnly = true;
        if (p.model >= 0) vrPieces_.push_back(p);
        std::printf("v2: apple room -- sunbeam window: %zu triangles, sun (%.2f %.2f %.2f), %zu slits\n", wb.realTris,
                    double(S.x), double(S.y), double(S.z), sizeof(kSlit) / sizeof(kSlit[0]));
    }
    vrRingPts_[0] = b.ringPts[0], vrRingPts_[1] = b.ringPts[1];
    for (int s = 0; s < 2; ++s) vrRingC_[s] = b.ringC[s], vrRingEx_[s] = b.ringEx[s], vrRingEy_[s] = b.ringEy[s];
    vrRingMtl_[0] = ids[vr::kLime], vrRingMtl_[1] = ids[vr::kLed];   // (left lime, right red -- swapped 2026-11-06)
    // THE GAME'S BUCK, WALKING ROUND THE BACK (user 2026-11-06: "can you add a deer/buck to the scene walking around.
    // this should be imported from the game"): life/deer_buck/walk, the 16 frames the wood's bucks walk on
    if (kVrAnimals && !vrTrees()) {   // (kVrAnimals; none with the trees)
        // (one loader for every walker: the buck, and the bear and her cubs since 2026-11-06)
        auto loadWalk = [&](const char *dir, VrDeerFrame *fr, int count, const char *name) {
            int got = 0;
            for (int f = 0; f < count; ++f) {
                char rel[128];
                std::snprintf(rel, sizeof rel, "game/assets/life/%s/walk/%02d.vox", dir, f);
                VoxModel dv;
                std::string err;
                fr[f].model = -1;
                if (!voxLoad(asset(rel), &dv, &err)) {
                    std::fprintf(stderr, "v2: vr showcase -- %s: %s\n", rel, err.c_str());
                    continue;
                }
                fr[f].model = world_.addFlyerModel(dv, name, &fr[f].sx, &fr[f].sy, &fr[f].sz, false, World::kLifeMatch, false);
                got += fr[f].model >= 0;
            }
            std::printf("v2: vr showcase -- %s: %d of %d walk frames\n", name, got, count);
        };
        world_.beginFlyerBatch();
        loadWalk("deer_buck", vrDeer_, kVrDeerFrames, "vr buck");
        if (kVrHerd) {   // (kVrHerd: the buck alone in the simple build)
            loadWalk("bear", vrBear_, kVrBearFrames, "vr bear");
            loadWalk("bear_cub", vrCub_, kVrBearFrames, "vr bear cub");
            loadWalk("deer_doe", vrDoe_, kVrDeerFrames, "vr doe");
        }
        world_.endFlyerBatch();
        world_.assignModelTables();
        world_.uploadMaterials();
    }
    // THE CORNE ON THE SECOND-HIGHEST PODIUM (vr::buildKeyboard): kVrKbdW x its radius across, facing the camera
    // (OFF since 2026-11-06 -- user: "remove the corne keyboard from it" -- kVrKeyboard)
    if (kVrKeyboard) {
        const VrPodium &pd = kVrPodium[1];
        const vr::Built kbd = vr::buildKeyboard(ids, kVrKbdW * pd.r);
        VrPiece p;
        p.model = world_.cloneFlyerMesh(vrBase_, kbd.mesh, kbd.sx, kbd.sy, kbd.sz);
        // its x to the camera's right, its z toward the camera (a turn: camRight x up = camToward)
        const float mm[9] = {camRight.x, 0.0f, camToward.x, 0.0f, 1.0f, 0.0f, camRight.z, 0.0f, camToward.z};
        std::copy(mm, mm + 9, p.m);
        const Vec3 top = c + camRight * pd.right + camToward * pd.toward + Vec3(0.0f, 0.012f + pd.h, 0.0f);
        const Vec3 o = vrMul(p.m, kbd.origin);
        // FLOATING, AS THE HEADSET DOES (user 2026-11-06: "can you make the corne keyboard float like the vr headset"):
        // kVrKbdFloat over the podium, rising and falling kVrKbdBob out of step with the headset
        p.tx = top.x - o.x, p.ty = top.y + kVrKbdFloat - o.y, p.tz = top.z - o.z;
        p.bobAmp = kVrKbdBob, p.bobPhase = 2.1f;
        if (p.model >= 0) vrPieces_.push_back(p);
        std::printf("v2: vr showcase -- the corne:%zu smooth triangles, %.2f m across\n", kbd.realTris, double(kVrKbdW * pd.r));
    }
    // THE SHELL THAT SHUTS OUT THE SUN AND THE MOON (vr::buildShell, shadow-only) -- not with kVrSunlight
    if (!kVrSunlight) {
        const vr::Built sh = vr::buildShell(ids, kVrRoomR + 8.0f + 12.0f);
        VrPiece p;
        p.model = world_.cloneFlyerMesh(vrBase_, sh.mesh, sh.sx, sh.sy, sh.sz);
        p.tx = c.x - sh.origin.x, p.ty = c.y - sh.origin.y, p.tz = c.z - sh.origin.z;
        p.shadowOnly = true;
        if (p.model >= 0) vrPieces_.push_back(p);
    }
    // (the lamp disc over it: gone -- see publishVrSpot)
    vrHeadOrigin_ = b.origin;
    vrGlassMtl_ = ids[vr::kBlack];

    // THE NATURE: the asset library's models (.vox z up -> local (x, z, y) -- vox.h toWorldWhole), each once
    struct Nat { VoxModel vox; int model = -1; char kind = 't'; float footX = 0, footZ = 0, right = 0, toward = 0; };   // (foot: local metres)
    std::vector<Nat> nat;
    world_.beginFlyerBatch();
    // the bushes (kVrSprig), the one in front (kVrSprigFront), and the trees round it (kVrTree -- placed below, seeded)
    struct Load { const char *file; float right, toward; char kind; };
    std::vector<Load> loads;
    if (!vrTrees()) {   // (no bushes round the trees)
        for (const VrSprig &n : kVrSprig) loads.push_back({n.file, n.right, n.toward, 's'});
        loads.push_back({kVrSprigFront.file, kVrSprigFront.right, kVrSprigFront.toward, 's'});
    }
    if (kVrMeadow) {   // (the simple build: the bushes only -- kVrMeadow)
        for (const char *f : kVrTree) loads.push_back({f, 0.0f, 0.0f, 't'});
        for (const char *f : kVrMushroom) loads.push_back({f, 0.0f, 0.0f, 'm'});
        for (const char *f : kVrRock) loads.push_back({f, 0.0f, 0.0f, 'r'});
    }
    for (const Load &n : loads) {
        Nat a;
        a.kind = n.kind;
        a.right = n.right, a.toward = n.toward;
        std::string err;
        if (!voxLoad(asset(n.file), &a.vox, &err)) {
            std::fprintf(stderr, "v2: vr showcase -- %s skipped (%s)\n", n.file, err.c_str());
            continue;
        }
        int sx = 0, sy = 0, sz = 0;
        a.model = world_.addFlyerModel(a.vox, n.file, &sx, &sy, &sz, /*keepVoxels=*/false, World::kLifeMatch, /*avoidFoliage=*/false);
        if (a.model < 0) continue;
        // its foot: the middle of its lowest layer (the trunk's, for a tree)
        int zl = a.vox.sz;
        for (int z = 0; z < a.vox.sz && zl == a.vox.sz; ++z)
            for (int y = 0; y < a.vox.sy && zl == a.vox.sz; ++y)
                for (int x = 0; x < a.vox.sx; ++x)
                    if (a.vox.at(x, y, z)) { zl = z; break; }
        double fx = 0, fy = 0;
        int fn = 0;
        for (int y = 0; y < a.vox.sy; ++y)
            for (int x = 0; x < a.vox.sx; ++x)
                if (a.vox.at(x, y, zl)) fx += x + 0.5, fy += y + 0.5, ++fn;
        a.footX = float(fn ? fx / fn : a.vox.sx * 0.5) * VOXEL_M;
        a.footZ = float(fn ? fy / fn : a.vox.sy * 0.5) * VOXEL_M;
        nat.push_back(std::move(a));
    }
    // THE SONGBIRDS, grown as the game grows them (birds.cpp's humPaint: the hummingbird's body in each one's colours)
    // (NO SONGBIRDS since 2026-11-06 -- user: "remove the birds"; the loop is kept off, tickVrBirds idles on none)
    vrBirds_.clear();
    for (int s = 0; s < 0; ++s) {
        VrBird bd;
        bd.perchModel = world_.addFlyerModel(songgen::perchFrameAs(songgen::kHummingbird, songgen::Kind(s), 0, 10),
                                             "vr songbird perched", &bd.px, &bd.py, &bd.pz, false, World::kLifeMatch, false);
        for (int f = 0; f < songgen::kAirFrames; ++f)
            bd.airModel[f] = world_.addFlyerModel(songgen::airFrameAs(songgen::kHummingbird, songgen::Kind(s), f, 0.0f),
                                                  "vr songbird flying", &bd.ax, &bd.ay, &bd.az, false, World::kLifeMatch, false);
        if (bd.perchModel >= 0) vrBirds_.push_back(bd);
    }
    world_.endFlyerBatch();
    world_.assignModelTables();
    world_.uploadMaterials();

    // PLACED AS THE PAGE PLACES THEM (seeded): trees round the back and sides, never between the camera and the headset;
    // shrubs and boulders all round; nothing on the plinth or on top of another
    std::vector<std::array<float, 2>> placed;
    auto angFrom = [](float x, float z) { const float d = std::atan2(x, z) - kVrCamYaw; return std::fabs(std::atan2(std::sin(d), std::cos(d))); };
    auto ring = [&](float r0, float r1, float *x, float *z) {
        const float a = vrRand() * 6.2831853f, r = std::sqrt(r0 * r0 + vrRand() * (r1 * r1 - r0 * r0));
        *x = std::sin(a) * r, *z = std::cos(a) * r;
    };
    vrPerches_.clear();
    int treeN = 0;
    auto put = [&](const Nat &n, float x, float z, float gap) {
        for (const auto &p : placed)
            if (std::hypot(p[0] - x, p[1] - z) < gap) return false;
        VrPiece pc;
        pc.model = n.model;
        pc.sway = n.kind == 't' ? kVrSwayTree : n.kind == 's' ? kVrSwaySprig : 0.0f;   // (mushrooms, rocks: still)
        vrYaw(vrRand() * 6.2831853f, pc.m);
        const Vec3 foot = vrMul(pc.m, Vec3(n.footX, 0.0f, n.footZ));
        // (on the hill -- vrHillUnder -- a rock a little into it)
        pc.tx = c.x + x - foot.x, pc.tz = c.z + z - foot.z;
        pc.ty = c.y + vrHillUnder(x, z, n.kind == 'r' ? 0.7f : n.kind == 't' ? 0.5f : 0.3f) - (n.kind == 'r' ? 0.1f : 0.0f);
        vrPieces_.push_back(pc);
        placed.push_back({x, z});
        if (n.kind == 't') {   // ITS PERCHES: open-topped voxels in the upper crown, out from the trunk
            int zmax = 0;
            for (int zz = 0; zz < n.vox.sz; ++zz)
                for (int yy = 0; yy < n.vox.sy; ++yy)
                    for (int xx = 0; xx < n.vox.sx; ++xx)
                        if (n.vox.at(xx, yy, zz)) zmax = zz;
            std::vector<Vec3> cand;
            for (int zz = int(0.35f * zmax); zz <= int(0.9f * zmax); ++zz)
                for (int yy = 0; yy < n.vox.sy; ++yy)
                    for (int xx = 0; xx < n.vox.sx; ++xx) {
                        if (!n.vox.at(xx, yy, zz) || n.vox.at(xx, yy, zz + 1) || n.vox.at(xx, yy, zz + 2)) continue;
                        const float lx = (xx + 0.5f) * VOXEL_M, lz = (yy + 0.5f) * VOXEL_M;
                        if (std::hypot(lx - n.footX, lz - n.footZ) < 0.3f) continue;
                        cand.push_back(Vec3(lx, (zz + 1) * VOXEL_M, lz));
                    }
            for (int k = 0; k < 24 && !cand.empty(); ++k) {
                const size_t i = size_t(vrRand() * float(cand.size())) % cand.size();
                VrPerch pr;
                pr.p = vrMul(pc.m, cand[i]) + Vec3(pc.tx, pc.ty, pc.tz);
                pr.tree = treeN;
                vrPerches_.push_back(pr);
                cand[i] = cand.back(), cand.pop_back();
            }
            ++treeN;
        }
        return true;
    };
    // THE SPRIGS at their places (kVrSprig, in the order they loaded -- one skipped shifts none of the others' files)
    for (const Nat &n : nat) {
        if (n.kind != 's') continue;
        const Vec3 off = camRight * n.right + camToward * n.toward;
        put(n, off.x, off.z, 0.0f);
    }
    // THE WORD "VR" (kVrWord): built voxel by voxel; its colours exact (matchTol 0 -- what the wood has no room for goes in
    // the model's own table, as the headset's do)
    if (kVrWord && !vrTrees()) {
        static const char *const kWord[4] = {"#..#..##", "#..#.#..", "#.#..#..", "##...#.."};   // (top row first)
        constexpr int S = kVrWordS, D = kVrWordD, W = 8, H = 4, kLv = 8, kTx = 3;
        VoxModel wv;
        wv.sx = W * S, wv.sy = D, wv.sz = H * S;
        wv.m.assign(size_t(wv.sx) * size_t(wv.sy) * size_t(wv.sz), 0);
        static const float kHi[2][3] = {{255, 104, 92}, {206, 255, 96}}, kLo[2][3] = {{138, 18, 14}, {58, 142, 0}};
        static const float kTex[kTx] = {0.93f, 1.0f, 1.07f};
        for (int L = 0; L < 2; ++L)
            for (int l = 0; l < kLv; ++l)
                for (int k = 0; k < kTx; ++k) {
                    const float t = float(l) / float(kLv - 1);
                    auto ch = [&](int i) { return uint8_t(std::clamp((kHi[L][i] + (kLo[L][i] - kHi[L][i]) * t) * kTex[k], 0.0f, 255.0f)); };
                    wv.pal[size_t(L * kLv * kTx + l * kTx + k)] = {ch(0), ch(1), ch(2), 255};
                }
        for (int r = 0; r < H; ++r)
            for (int q = 0; q < W; ++q) {
                if (kWord[r][q] != '#') continue;
                const int L = q < 4 ? 0 : 1, lq = L ? q - 5 : q, lw = L ? 3 : 4;   // (the v: columns 0-3, the r: 5-7)
                for (int ca = 0; ca < S; ++ca)
                    for (int cb = 0; cb < S; ++cb) {
                        const int vx = q * S + ca, top = r * S + cb, vz = H * S - 1 - top;
                        // (BY THE VOXEL -- tried by the 3 x 3 block for "the texture on the vr is too tiny", then taken back the
                        //  same evening: "no bring back the textuing of the vr text from before")
                        const float g = 0.45f * float(lq * S + ca) / float(lw * S - 1) + 0.55f * float(top) / float(H * S - 1);
                        const int lev = std::clamp(int(std::lround(g * float(kLv - 1))), 0, kLv - 1);
                        for (int d = 0; d < D; ++d) {
                            uint32_t hsh = uint32_t(vx) * 73856093u ^ uint32_t(vz) * 19349663u ^ uint32_t(d) * 83492791u ^ 0x5652u;
                            hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
                            const int tx = int((hsh >> 9) % uint32_t(kTx));
                            wv.m[size_t(vx) + size_t(d) * size_t(wv.sx) + size_t(vz) * size_t(wv.sx) * size_t(wv.sy)] =
                                uint8_t(1 + L * kLv * kTx + lev * kTx + tx);
                        }
                    }
            }
        world_.beginFlyerBatch();
        int wx = 0, wy = 0, wz = 0;
        VrPiece pc;
        pc.model = world_.addFlyerModel(wv, "vr word", &wx, &wy, &wz, /*keepVoxels=*/false, /*matchTol=*/0, /*avoidFoliage=*/false);
        world_.endFlyerBatch();
        world_.assignModelTables();
        world_.uploadMaterials();
        if (pc.model >= 0) {
            vrYaw(kVrCamYaw, pc.m);   // (its x along the camera's right, its depth toward the camera)
            const Vec3 mid = camRight * kVrWordRight + camToward * kVrWordToward;
            const Vec3 half = vrMul(pc.m, Vec3(0.5f * float(wv.sx) * VOXEL_M, 0.0f, 0.5f * float(wv.sy) * VOXEL_M));
            pc.tx = c.x + mid.x - half.x, pc.ty = c.y + 0.012f, pc.tz = c.z + mid.z - half.z;
            vrPieces_.push_back(pc);
            placed.push_back({mid.x, mid.z});
        }
        std::printf("v2: vr showcase -- the word \"vr\" on the floor: %d x %d x %d voxels, model %d\n", wv.sx, wv.sz, wv.sy, pc.model);
    }
    // THE TREES ROUND THE PODIUM (user 2026-11-06: "put trees around the platform as well. similar to what we had before
    // in webgpu"): the page's small Sierra trees (kVrTree), seeded round the sides and the back -- never between the
    // camera and the headset (angFrom), inside the buck's walk, apart from each other and the bushes
    if (kVrMeadow) {   // (kVrMeadow)
        std::vector<const Nat *> trees;
        std::vector<std::array<float, 2>> treeAt;   // (where each stands -- the mushrooms grow by them)
        for (const Nat &n : nat)
            if (n.kind == 't') trees.push_back(&n);
        // (how near a point comes to the buck's oval, world offsets from the middle)
        auto toWalk = [&](float x, float z) {
            float best = 1e9f;
            for (int k = 0; k < 72; ++k) {
                const float a = 6.2831853f * float(k) / 72.0f;
                const Vec3 o = camRight * (kVrDeerA * std::cos(a)) + camToward * (kVrDeerToward + kVrDeerB * std::sin(a));
                best = std::min(best, std::hypot(o.x - x, o.z - z));
            }
            return best;
        };
        float x = 0.0f, z = 0.0f;
        for (int n = 0, tries = 0; !trees.empty() && n < kVrTreeN && tries < 4000; ++tries) {
            ring(kVrTreeR0, kVrTreeR1, &x, &z);
            if (angFrom(x, z) < 0.9f || toWalk(x, z) < kVrTreeClear) continue;
            if (put(*trees[size_t(n) % trees.size()], x, z, 4.5f)) ++n, treeAt.push_back({x, z});
        }
        // THE MUSHROOMS: little clumps at the trees' feet, 1.3-2.8 m out from the trunk
        std::vector<const Nat *> shrooms, rocks;
        for (const Nat &n2 : nat) {
            if (n2.kind == 'm') shrooms.push_back(&n2);
            if (n2.kind == 'r') rocks.push_back(&n2);
        }
        for (int n = 0, tries = 0; !shrooms.empty() && !treeAt.empty() && n < kVrMushroomN && tries < 2000; ++tries) {
            const auto &tr = treeAt[size_t(n / 2) % treeAt.size()];   // (two a tree, then on round)
            const float a = vrRand() * 6.2831853f, r = 1.3f + 1.5f * vrRand();
            if (put(*shrooms[size_t(n) % shrooms.size()], tr[0] + r * std::sin(a), tr[1] + r * std::cos(a), 0.6f)) ++n;
        }
        // THE ROCKS: scattered 3-19 m out, off the buck's walk
        for (int n = 0, tries = 0; !rocks.empty() && n < kVrRockN && tries < 2000; ++tries) {
            ring(3.2f, 19.0f, &x, &z);
            if (toWalk(x, z) < 1.4f) continue;
            if (put(*rocks[size_t(n) % rocks.size()], x, z, 2.8f)) ++n;
        }
    }
    // THE LAWN (kVrLawn*): kVrLawnTiles^2 tiles, edge to edge, unturned, each grown from the WORLD position of its columns
    // -- so a blade's neighbour across a seam is grown by the same rules as one inside a tile, and no square shows
    if (kVrMeadow) {   // (kVrMeadow)
        // value noise over the ground (metres): smooth in [0, 1), a cell `cell` metres wide
        auto hash2 = [](int a, int b, uint32_t salt) {
            uint32_t h = uint32_t(a) * 0x8DA6B343u ^ uint32_t(b) * 0xD8163841u ^ salt * 0xCB1AB31Fu;
            h ^= h >> 13, h *= 0x5BD1E995u, h ^= h >> 15;
            return float(h & 0xFFFFFFu) / float(0x1000000u);
        };
        auto noise = [&](float x, float z, float cell, uint32_t salt) {
            const float fx = x / cell, fz = z / cell;
            const int ix = int(std::floor(fx)), iz = int(std::floor(fz));
            const float u = fx - float(ix), v = fz - float(iz), su = u * u * (3.0f - 2.0f * u), sv = v * v * (3.0f - 2.0f * v);
            const float a = hash2(ix, iz, salt), b = hash2(ix + 1, iz, salt), cc = hash2(ix, iz + 1, salt), d = hash2(ix + 1, iz + 1, salt);
            return (a + (b - a) * su) + ((cc + (d - cc) * su) - (a + (b - a) * su)) * sv;
        };
        // the greens (darker low, lighter tips), and the flowers' heads
        static const uint8_t kPal[12][3] = {{58, 98, 36},  {72, 116, 42},  {88, 132, 50},  {104, 146, 56}, {122, 160, 62},
                                            {140, 170, 70}, {66, 108, 40},
                                            {236, 200, 54}, {240, 236, 222}, {156, 98, 196}, {206, 66, 58}, {92, 126, 214}};
        const int side = int(std::lround(kVrLawnTileM / VOXEL_M));
        const float half = 0.5f * kVrLawnTileM * float(kVrLawnTiles);
        const std::vector<VoxModel> flowers = generateFlowers(0xF10A5u);   // (the game's six)
        int tiles = 0;
        world_.beginFlyerBatch();
        std::vector<VrPiece> lawn;
        for (int ti = 0; ti < kVrLawnTiles; ++ti)
            for (int tj = 0; tj < kVrLawnTiles; ++tj) {
                const float ox = -half + kVrLawnTileM * float(ti), oz = -half + kVrLawnTileM * float(tj);   // (its corner)
                VoxModel gv;
                gv.sx = gv.sy = side, gv.sz = 10 + kVrHillVox;   // (over the hill: the lupine's 8 over its top)
                gv.m.assign(size_t(gv.sx) * gv.sy * gv.sz, 0);
                for (int k = 0; k < 12; ++k) gv.pal[size_t(k)] = {kPal[k][0], kPal[k][1], kPal[k][2], 255};
                // THE DIRT (user 2026-11-06: "make the ground a dirt texture just like in the game. not white"): a
                // layer of voxel earth under the whole lawn in the game's browns -- 13 to 16 -- mottled in patches,
                // with a voxel's own variation on top; the blades and the flowers stand on it
                static const uint8_t kDirt[4][3] = {{118, 88, 58}, {104, 77, 51}, {132, 100, 68}, {92, 70, 48}};
                for (int k = 0; k < 4; ++k) gv.pal[size_t(12 + k)] = {kDirt[k][0], kDirt[k][1], kDirt[k][2], 255};
                int filled = 0;
                std::vector<std::array<int, 4>> blooms;   // (where a flower goes, which, and the hill under it)
                int hillSum = 0, hillN = 0;   // (the tile's mean step: its sway pivots there)
                for (int yy = 0; yy < side; ++yy)
                    for (int xx = 0; xx < side; ++xx) {
                        const float wx = ox + (float(xx) + 0.5f) * VOXEL_M, wz = oz + (float(yy) + 0.5f) * VOXEL_M;
                        const float edge = kVrLawnR - 1.6f * noise(wx, wz, 2.5f, 7u);   // (the floor's circle, broken)
                        if (std::hypot(wx, wz) > edge) continue;
                        auto setv = [&](int zz, int col) { gv.m[size_t(xx) + size_t(yy) * gv.sx + size_t(zz) * gv.sx * gv.sy] = uint8_t(col); };
                        const int hz = vrHillVox(wx, wz);   // (the dirt's top step -- the "vr ground" models, below)
                        hillSum += hz, ++hillN;
                        ++filled;
                        const float tall = noise(wx, wz, 3.0f, 11u), tone = noise(wx, wz, 4.5f, 23u);
                        if (!flowers.empty() && vrRand() < kVrFlowerFill * (0.3f + 1.4f * noise(wx, wz, 6.0f, 31u)))
                            // A FLOWER here, of the kind this stretch of meadow grows (clumps of one kind)
                            blooms.push_back({xx, yy, int(noise(wx, wz, 5.0f, 47u) * float(flowers.size()) * 0.999f), hz});
                        // (THE DENSITY VARIES, as the game's does -- user 2026-11-06: "make the grass 25% sparser. also make
                        //  the density have variety": thick in one stretch, thin in the next, by a slow noise round
                        //  kVrLawnFill)
                        // (...MORE VARIETY, user 2026-11-06: "give it more variety in sparsness": two scales -- broad
                        //  stretches ~7 m and clumps ~2 m -- and a square on them, so near-bare ground and thick tufts
                        //  both happen; the mean stays about kVrLawnFill)
                        const float vary = 0.65f * noise(wx, wz, 7.0f, 59u) + 0.35f * noise(wx, wz, 2.2f, 61u);
                        if (vrRand() > std::min(0.97f, kVrLawnFill * (0.07f + 3.2f * vary * vary))) continue;
                        // A BLADE: 1-4 voxels, taller where the noise says, its greens by the tone noise
                        const int h = 1 + std::min(3, int((0.35f + 0.9f * tall) * 3.0f * vrRand() + 0.6f * tall));
                        const int base = vrRand() < 0.15f ? 7 : 1 + int(tone * 2.999f);   // (1-3, or the odd dark 7)
                        for (int zz = 0; zz < h; ++zz)   // (on the dirt: over its top step)
                            setv(hz + zz + 1, zz + 1 == h && h > 1 ? std::min(6, base + 2 + int(vrRand() * 1.999f)) : std::min(7, base));
                    }
                // THE FLOWERS, stamped over the grass: each the game's model, its colours given entries of this tile's
                // palette as they are first met (13 up), centred on its column, its foot on the floor
                {
                    int nextPal = 17;   // (after the greens and the dirt)
                    std::vector<std::array<int, 256>> remap(flowers.size());
                    for (auto &rm : remap) rm.fill(0);
                    for (const auto &bl : blooms) {
                        const VoxModel &fm = flowers[size_t(bl[2])];
                        for (int vz = 0; vz < fm.sz && vz + bl[3] + 1 < gv.sz; ++vz)   // (on the dirt: over its top step)
                            for (int vy = 0; vy < fm.sy; ++vy)
                                for (int vx = 0; vx < fm.sx; ++vx) {
                                    const uint8_t ci = fm.at(vx, vy, vz);
                                    if (!ci) continue;
                                    const int tx = bl[0] + vx - fm.sx / 2, ty = bl[1] + vy - fm.sy / 2;
                                    if (tx < 0 || ty < 0 || tx >= gv.sx || ty >= gv.sy) continue;
                                    int &to = remap[size_t(bl[2])][ci];
                                    if (!to) {
                                        if (nextPal > 255) continue;
                                        to = nextPal++;
                                        gv.pal[size_t(to - 1)] = fm.pal[size_t(ci - 1)];
                                    }
                                    gv.m[size_t(tx) + size_t(ty) * gv.sx + size_t(vz + bl[3] + 1) * gv.sx * gv.sy] = uint8_t(to);
                                }
                        ++filled;
                    }
                }
                if (!filled) continue;   // (a corner tile wholly off the floor)
                int gx = 0, gy = 0, gz = 0;
                VrPiece pc;
                pc.model = world_.addFlyerModel(gv, "vr lawn", &gx, &gy, &gz, false, World::kLifeMatch, false);
                if (pc.model < 0) continue;
                pc.sway = kVrSwayGrass;
                // unturned: its local x, z the world's from its corner (the box's origin), its floor on the cove's
                pc.tx = c.x + ox, pc.ty = c.y + 0.012f, pc.tz = c.z + oz;
                pc.swayY0 = (hillN ? float(hillSum) / float(hillN) + 1.0f : 1.0f) * VOXEL_M;   // (the lean pivots on its ground)
                lawn.push_back(pc);
                ++tiles;
            }
        // THE GROUND ITSELF (vrHillM): the dirt as kVrLawnTiles/2 squared STILL models, 2 x 2 tiles each -- a column of
        // voxel earth under every blade, up to its step, in the game's browns mottled -- apart from the grass, which
        // sways (a sheared hill would sway with it)
        for (int qi = 0; qi < kVrLawnTiles / 2; ++qi)
            for (int qj = 0; qj < kVrLawnTiles / 2; ++qj) {
                const float ox = -half + 2.0f * kVrLawnTileM * float(qi), oz = -half + 2.0f * kVrLawnTileM * float(qj);
                VoxModel dv;
                dv.sx = dv.sy = 2 * side, dv.sz = kVrHillVox + 1;
                dv.m.assign(size_t(dv.sx) * dv.sy * dv.sz, 0);
                static const uint8_t kEarth[4][3] = {{118, 88, 58}, {104, 77, 51}, {132, 100, 68}, {92, 70, 48}};
                for (int k = 0; k < 4; ++k) dv.pal[size_t(k)] = {kEarth[k][0], kEarth[k][1], kEarth[k][2], 255};
                int cols = 0;
                for (int yy = 0; yy < dv.sy; ++yy)
                    for (int xx = 0; xx < dv.sx; ++xx) {
                        const float wx = ox + (float(xx) + 0.5f) * VOXEL_M, wz = oz + (float(yy) + 0.5f) * VOXEL_M;
                        if (std::hypot(wx, wz) > kVrLawnR - 1.6f * noise(wx, wz, 2.5f, 7u)) continue;   // (the lawn's edge)
                        const int hz = vrHillVox(wx, wz);
                        const int col = 1 + std::clamp(int(noise(wx, wz, 1.6f, 73u) * 3.2f + (vrRand() - 0.5f) * 1.4f), 0, 3);
                        for (int zz = 0; zz <= hz; ++zz)
                            dv.m[size_t(xx) + size_t(yy) * dv.sx + size_t(zz) * dv.sx * dv.sy] = uint8_t(zz == hz ? col : 1 + (col + zz) % 4);
                        ++cols;
                    }
                if (!cols) continue;
                int gx = 0, gy = 0, gz = 0;
                VrPiece pc;
                pc.model = world_.addFlyerModel(dv, "vr ground", &gx, &gy, &gz, false, World::kLifeMatch, false);
                if (pc.model < 0) continue;
                pc.tx = c.x + ox, pc.ty = c.y + 0.012f, pc.tz = c.z + oz;
                lawn.insert(lawn.begin(), pc);
            }
        world_.endFlyerBatch();
        world_.assignModelTables();
        world_.uploadMaterials();
        // (first in the band: the lawn under everything)
        vrPieces_.insert(vrPieces_.begin() + 1, lawn.begin(), lawn.end());
        std::printf("v2: vr showcase -- the lawn: %d tiles of %.1f m, flowers through it\n", tiles, double(kVrLawnTileM));
    }
    // the birds on their first perches
    for (VrBird &bd : vrBirds_) {
        bd.at = vrPickPerch(bd);
        bd.yaw = bd.yawTo = vrRand() * 6.2831853f;
        bd.stay = 2.5f + vrRand() * 5.0f;
        if (bd.at >= 0) bd.pos = vrPerches_[size_t(bd.at)].p;
    }
    std::printf("v2: vr showcase -- headset %zu smooth triangles, box %d x %d x %d voxels; %zu pieces (plinth, lamp, %d trees ...), "
                "%zu perches, %zu songbirds; red %s, lime %s, lamp %s, soft boxes %s; %.0f ms\n",
                b.realTris, b.sx, b.sy, b.sz, vrPieces_.size(), treeN, vrPerches_.size(), vrBirds_.size(),
                ledShared && !world_.flyerOwnsEntry(vrBase_, ids[vr::kLed]) ? "glowing" : "NOT glowing",
                limeShared && !world_.flyerOwnsEntry(vrBase_, ids[vr::kLime]) ? "glowing" : "NOT glowing",
                lampShared && !world_.flyerOwnsEntry(vrBase_, ids[vr::kLamp]) ? "glowing" : "NOT glowing",
                softShared && !world_.flyerOwnsEntry(vrBase_, ids[vr::kSoft]) ? "glowing" : "NOT glowing",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

// THE SPOTLIGHT (user 2026-11-06: "just have a spotlight above it that the player cant see. similar to webgpu version"):
// the page's three.js SpotLight -- 3.6 of its units over the headset's middle, straight down, its 0.36 rad cone with a
// 0.55 penumbra -- as one of the tracer's bulbs, flagged a spot (w 300 + its gain: TraceLights bulbSpot). A bulb is a
// light and nothing else: no ray meets it, so nobody sees it. Each frame, after app_frame has rebuilt the list.
// ...AND THE EAR RINGS' LIGHT (user 2026-11-06: "I dont think the leds are emmitting any light"): six bulbs round each
// ring (vr::Built::ringPts), coded 400 + gain red and 500 + gain lime -- TraceLights gives them their own colour and
// weighs them by it (bulbTintOf, bulbWeight). Unseen, like every bulb. kVrSpotI 0: no spotlight (the redesign's daylight
// room, 2026-11-06 -- the sun lights it, the peach walls fill it)
void ForestApp::publishVrSpot() {
    if (!deckVr() || vrModel_ < 0) return;
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    if (kVrSpotI > 0.0f) {
        const Vec3 c = World::stageCentre();
        tracer_.bulbs.push_back(Vec3(c.x, c.y + kVrHeadUp + 3.6f * kVrU, c.z));
        tracer_.bulbGain.push_back(301.0f);
    }
    // THREE WHITE SPOTLIGHTS, ONE ON EACH PODIUM (user 2026-11-06: "I want white spotlights coming from the top of the
    // screen. I want a spotlight to shine on each circular platform. so 3 in total"): straight down from kVrPodSpotUp
    // over each podium's top, the spot cone of TraceLights bulbSpot (0.36 rad, a soft edge) -- ~2.5 m across on the top,
    // a pool round each; unseen, no halo. Code 300 + gain, its colour bulbRadiance (white, kVrPodSpotI a gain)
    // (none with kVrSunlight -- the sun is the light)
    if (!kVrSunlight) {
        const Vec3 c = World::stageCentre();
        const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw)), camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
        for (int pi = 0; pi < (vrTrees() ? 0 : kVrPodiumN); ++pi) { const VrPodium &pd = kVrPodium[pi];   // (none for the trees)
            tracer_.bulbs.push_back(c + camRight * pd.right + camToward * pd.toward + Vec3(0.0f, pd.h + kVrPodSpotUp, 0.0f));
            tracer_.bulbGain.push_back(300.0f + kVrPodSpotGain);
        }
    }
    // THE RED / LIME STUDIO LIGHTS (kVrSideGain, kVrTopGain): four a side in a 3 m square, out past the cove's middle to
    // the camera's left and right and a little toward it; one white over the top. Coded 400 / 500 / 600 + gain: their
    // own colours, unseen, no halo (TraceLights bulbTintOf) -- none with kVrSunlight
    if (!kVrSunlight) {
        const Vec3 c = World::stageCentre();
        const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw)), camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
        for (int s = 0; s < 2; ++s)
            for (int k = 0; k < 4; ++k) {
                const Vec3 at = c + camRight * ((s == 0 ? -11.0f : 11.0f)) + camToward * (3.0f + 1.5f * float(k & 1) - 0.75f) +
                                Vec3(0.0f, 4.5f + 1.5f * float(k >> 1), 0.0f);
                tracer_.bulbs.push_back(at);
                tracer_.bulbGain.push_back(kVrStudioWhite ? 600.0f + kVrWhiteSide
                                           : s == 0       ? 400.0f + kVrSideGain
                                                          : 500.0f + kVrSideGain * kVrLimeShare);
            }
        // ...AND EACH COLOUR'S HALF OF THE BACK WALL: a pair near it, far out to its side, so red holds the left half and
        // lime the right (one wash from the front mixed them to yellow over the whole wall)
        for (int s = 0; s < 2; ++s)
            for (int k = 0; k < 2; ++k) {
                tracer_.bulbs.push_back(c + camRight * ((s == 0 ? -1.0f : 1.0f) * (13.0f + 3.0f * float(k))) - camToward * 17.0f +
                                        Vec3(0.0f, 6.0f + 2.0f * float(k), 0.0f));
                tracer_.bulbGain.push_back(kVrStudioWhite ? 600.0f + kVrWhiteWall
                                           : s == 0       ? 400.0f + kVrWallGain
                                                          : 500.0f + kVrWallGain * kVrLimeShare);
            }
        tracer_.bulbs.push_back(c + Vec3(0.0f, 14.0f, 0.0f));   // (the key: right over the middle, 14 m up -- a soft box)
        tracer_.bulbGain.push_back(600.0f + kVrTopGain);
    }
    for (int s = 0; s < 2 && kVrRingGain > 0.0f; ++s)
        for (const Vec3 &q : vrRingPts_[s]) {
            tracer_.bulbs.push_back(vrHeadT_ + q);
            tracer_.bulbGain.push_back((s == 0 ? 400.0f : 500.0f) + kVrRingGain);
        }
    if (tracer_.bulbs.empty()) return;
    tracer_.bulbPos = tracer_.bulbs.front();
    tracer_.bulbRadius = 0.05f;
    // (the podiums' spotlights wear it: white, kVrPodSpotI times their gain)
    tracer_.bulbRadiance = kVrSpotI > 0.0f ? Vec3(1.0f, 0.95f, 0.86f) * kVrSpotI : Vec3(1.0f, 1.0f, 1.0f) * kVrPodSpotI;
}

// a free perch, on another tree than the bird's, not right next to it
int ForestApp::vrPickPerch(const VrBird &b) {
    if (vrPerches_.empty()) return -1;
    for (int t = 0; t < 60; ++t) {
        const int c = int(vrRand() * float(vrPerches_.size())) % int(vrPerches_.size());
        if (b.at >= 0 && (vrPerches_[size_t(c)].tree == vrPerches_[size_t(b.at)].tree ||
                          length(vrPerches_[size_t(c)].p - vrPerches_[size_t(b.at)].p) < 1.8f))
            continue;
        bool taken = false;
        for (const VrBird &o : vrBirds_)
            if (&o != &b && (o.at == c || o.to == c)) taken = true;
        if (!taken) return c;
    }
    return int(vrRand() * float(vrPerches_.size())) % int(vrPerches_.size());
}

// THE SONGBIRDS' LIVES, as the game's (and the page's): sit, turn the head now and then, take off after a while, fly an
// arc to a perch on another tree -- beating, gliding on the way down, flaring to land -- and settle again
void ForestApp::tickVrBirds(float dt) {
    for (VrBird &b : vrBirds_) {
        if (b.at < 0) continue;
        b.t += dt;
        if (!b.flying) {
            if (b.t > b.nextTurn) b.yawTo = b.yaw + (vrRand() - 0.5f) * 2.6f, b.nextTurn = b.t + 1.0f + vrRand() * 2.6f;
            b.yaw += (b.yawTo - b.yaw) * std::min(1.0f, dt * 7.0f);
            b.pos = vrPerches_[size_t(b.at)].p;
            if (b.t > b.stay) {
                b.to = vrPickPerch(b);
                const Vec3 A = vrPerches_[size_t(b.at)].p, D = vrPerches_[size_t(b.to)].p;
                const float dist = length(D - A);
                Vec3 dir = D - A;
                dir.y = 0.0f;
                dir = lengthSq(dir) > 1e-6f ? normalize(dir) : Vec3(1, 0, 0);
                const float up = 0.75f + dist * 0.22f;
                b.P[0] = A, b.P[1] = A + Vec3(0, up, 0) + dir * (dist * 0.25f);
                b.P[2] = D + Vec3(0, up * 0.8f, 0) - dir * (dist * 0.25f), b.P[3] = D;
                b.T = 0.7f + dist / 2.6f;
                b.flying = true, b.t = 0.0f;
            }
        } else {
            const float u = std::min(1.0f, b.t / b.T), s = 0.5f - 0.5f * std::cos(3.14159265f * u);
            b.pos = vrBez(b.P, s);
            const Vec3 d = vrBezD(b.P, s);
            if (d.x * d.x + d.z * d.z > 1e-6f) {   // face where it is going
                float dy = std::atan2(-d.x, -d.z) - b.yaw;
                dy = std::atan2(std::sin(dy), std::cos(dy));
                b.yaw += dy * std::min(1.0f, dt * 8.0f);
            }
            if (u >= 1.0f) {
                b.flying = false, b.t = 0.0f, b.at = b.to, b.to = -1;
                b.stay = 3.0f + vrRand() * 8.0f, b.nextTurn = 0.8f, b.yawTo = b.yaw;
            }
        }
    }
}

// Every staged frame: the headset over the plinth on a slow bob, the pieces, the birds; and once it has been drawn a
// moment, cinema mode on the headset from the page's camera, held there (no orbit, no keys -- see keyBody)
void ForestApp::publishDeckVr() {
    vrCursorApply();   // (the cursor hidden while you watch -- Esc frees it: vrCursorFree_)
    if (!deck1cmBooted_) return;   // (after onLoad -- see deck1cmBooted_: a model added during it took the palette's last entries)
    // A LIVE RELOAD OF THIS FILE REBUILDS THE SHOWCASE (vr.bat under blink, user 2026-11-06: "so I dont have to keep
    // shutting down the window"): the scene in the game was made by the old code, so it is made again by the new, in
    // place; the camera stays. (Every change to ui\vrheadset.h recompiles this file too. Old models stay loaded --
    // nothing frees a flyer model -- fine for a session of edits. gLiveVrReloads, the counter tried first, reads 0 in a
    // reloaded object: it is that object's own fresh copy.)
    // (NOT a file static that a reload starts over: blink starts one over only the FIRST time it appears, and binds every
    //  later reload to that copy -- the trees' reload never rebuilt. The compile's own time is new every compile: its hash
    //  against vrLiveSeen_, the member, says this code is not the code that built the scene.)
    if (const unsigned stamp = vrStampHash(__DATE__ " " __TIME__); stamp != vrLiveSeen_) {
        vrLiveSeen_ = stamp;
        if (vrTried_) {
            vrTried_ = false;
            std::printf("v2: vr showcase -- the code was reloaded: building the scene again\n");
            std::fflush(stdout);
        }
    }
    if (!vrTried_) buildDeckVr();
    for (int i = 0; i < kDeckKitSlots; ++i) world_.setFlyerInstance(kDeckKitSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    if (vrModel_ < 0) {
        world_.flushFlyerInstances();
        return;
    }
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    tracer_.indoors = true;   // (inside the studio: no cloud deck or fog marched in it -- see Tracer::indoors)
    // (in the sun: [L]'s brightness slider, vrExposure_ -- it starts at kVrSunExposure)
    (void)kVrSunExposure;
    opt_.r.exposure = kVrSunlight ? vrExposure_ : kVrStudioExposure;   // (set here, so a live edit tunes it)
    const Vec3 c = World::stageCentre();
    // THE LOOP TAKE (vrLoopSec, V2_VR_LOOP): t on a fixed step that wraps every loop, and lq() snapping a rate (cycles a
    // second) to a whole number of cycles in it -- so the picture at t = loop is the picture at t = 0
    const int loopFps = std::max(1, opt_.recFps);
    const int64_t loopN = vrLoopSec() > 0.0 && !vrTrees() ? std::max<int64_t>(1, std::llround(vrLoopSec() * loopFps)) : 0;
    const double loopL = double(loopN) / double(loopFps);
    const float t = loopN > 0 ? float(double(vrLoopN_++ % loopN) / double(loopFps)) : float(simMs_ * 0.001);
    auto lq = [&](float hz) {   // (a negative rate -- the reversed spin -- keeps its sign)
        return loopN > 0 ? float(std::copysign(std::max(1.0, std::round(std::fabs(double(hz)) * loopL)), double(hz)) / loopL) : hz;
    };
    constexpr float kTau = 6.2831853f;
    // THE LEVITATION, PLAIN TO SEE (user 2026-11-06: "make the levitating effect more obvious? its too subtle" -- it was
    // +-5 cm on a 3 m headset): a slow rise and fall of kVrBob, a smaller quicker one over it
    const float bob = kVrBob * std::sin(t * kTau * lq(kVrBobW / kTau)) + 0.2f * kVrBob * std::sin(t * kTau * lq(2.3f * kVrBobW / kTau) + 1.0f);
    const float hx = 0.5f * float(vrSx_) * VOXEL_M, hy = 0.5f * float(vrSy_) * VOXEL_M, hz = 0.5f * float(vrSz_) * VOXEL_M;
    // THE HEADSET TURNS ON ITS PODIUM (user 2026-11-06: "make the headset itself rotate on the podium"): kVrSpinW a second
    // about the vertical through its middle -- the box's middle stays where it was (t = middle - R middle_local); the
    // shader's panel, rings and textures follow it through gClip28 (Trace.cs.slang hsToLocal)
    // (...STOPPED AND STARTED FROM [L] -- user 2026-11-06: "one option to stop and start the headset rotation": the
    //  turn is kept as an angle, run while vrSpinOn_, so it stops where it is and goes on from there)
    if (vrSpinMs_ >= 0.0 && vrSpinOn_) vrSpinA_ += kVrSpinW * float(std::clamp((simMs_ - vrSpinMs_) * 0.001, 0.0, 0.1));
    vrSpinMs_ = simMs_;
    const float spin = loopN > 0 && vrSpinOn_ ? t * kTau * lq(kVrSpinW / kTau) : vrSpinA_;   // (the loop take: whole turns a loop)
    float hm[9];
    vrYaw(spin, hm);
    const Vec3 headMid(c.x, c.y + kVrHeadUp + bob, c.z), boxMid(hx, hy, hz);
    const Vec3 headT = headMid - vrMul(hm, boxMid);
    (void)kI;
    if (!vrTrees())   // (asseteditor.bat: the deck's tree takes this slot -- publishDeckTree)
        world_.setFlyerInstance(kBunnySlot0, vrModel_, hm, headT.x, headT.y, headT.z, nullptr, true);
    tracer_.headCos = vrTrees() ? 1.0f : hm[0], tracer_.headSin = vrTrees() ? 0.0f : hm[2];
    // THE FRONT PANEL (user 2026-11-06: "show the gameplay in the headset like on the webgpu version"): the page's LEDs
    // from game/assets/vr_panel.png (tools/vr_panel_atlas.py: 300 frames of the gameplay at 15 a second), on the glass
    // where the headset is this frame -- Trace.cs.slang panelGlow
    vrHeadT_ = headT;   // (the ear rings' lights hang off it -- publishVrSpot; unturned there, and off)
    vrCamAnchor_ = Vec3(c.x, c.y + kVrHeadUp, c.z);                    // (the camera's: the headset at rest -- app_cinema)
    // ASSETEDITOR.BAT'S CAMERA ON THE TREE: aimed at 45% of its height, stood off by it (0.65 h + 2 m, the zoom on that),
    // so a 7 m pine and a 58 m fir both fill the frame
    if (deckApple()) {   // (apple.bat: the logo's middle, the apple over its i -- publishDeckApple)
        vrCamAnchor_ = Vec3(c.x, c.y + 2.05f, c.z);
    } else if (deckCow() && deckCowH_ > 0.0f) {   // (--deck-cow: framed on the cow -- its length counts, it stands side-on)
        const float h = std::max(2.0f, std::max(deckCowH_, 0.75f * deckCowL_));
        vrCamAnchor_ = Vec3(c.x, c.y + 0.45f * deckCowH_, c.z);
        if (vrCineDone_) cineBaseDist_ = 0.72f * h + 2.0f;
    } else if (vrTrees() && !deckTrees_.empty()) {
        const TreeStream::DeckTree &dt = deckTrees_[size_t(deckTree_)];
        const float h = std::max(2.0f, dt.hM);
        // (...AND AS WIDE AS IT IS -- user 2026-11-29, all the saplings on one scene: a row is wider than it is tall, so the
        //  stand-off takes the footprint too; a tree, taller than wide, frames as it did)
        const float span = float(std::max(dt.sx, dt.sz)) * VOXEL_M;
        vrCamAnchor_ = Vec3(c.x, c.y + 0.48f * h, c.z);
        if (vrCineDone_) cineBaseDist_ = 0.72f * std::max(h, 0.5f * span) + 2.0f;   // (the whole tree in the frame at the zoom it opens on, a 62 m redwood too)
    }
    tracer_.coveR = vrTrees() ? kVrTreeRoomR : kVrRoomR;   // (the sky's and the floor fade's scale -- Trace.cs.slang)
    // THE RINGS' CHASE (Trace.cs.slang ringChase): where each ring is, in the headset's authored frame, and the clock
    for (int s = 0; s < 2; ++s) {
        float *a = tracer_.ring[3 * s], *x = tracer_.ring[3 * s + 1], *y = tracer_.ring[3 * s + 2];
        a[0] = vrRingC_[s].x, a[1] = vrRingC_[s].y, a[2] = vrRingC_[s].z, a[3] = t * lq(0.55f) / 0.55f;   // (ringChase: frac(t 0.55))
        // (the right row's w carries THE HEADSET'S TEXTURED PARTS -- Trace.cs.slang headsetTexture: the shell's, the
        //  strap's and the cushions' material bytes, packed one a byte)
        if (s == 1)   // (none in asseteditor.bat: no headset to texture)
            a[3] = vrTrees() ? 0.0f
                             : float(uint32_t(world_.flyerEntryId(vrBase_, vr::kWhite)) | uint32_t(world_.flyerEntryId(vrBase_, vr::kStrap)) << 8 |
                                     uint32_t(world_.flyerEntryId(vrBase_, vr::kRubber)) << 16);
        x[0] = vrRingEx_[s].x, x[1] = vrRingEx_[s].y, x[2] = vrRingEx_[s].z;
        x[3] = vrTrees() ? 1.0e6f : float(vrRingMtl_[s]);   // (no ring: a byte nothing wears)
        // (the spare w's carry THE SKY -- Trace.cs.slang skyGlow: the left row its material, the right its strength)
        y[0] = vrRingEy_[s].x, y[1] = vrRingEy_[s].y, y[2] = vrRingEy_[s].z;
        y[3] = s == 0 ? float(world_.flyerEntryId(vrBase_, vr::kSky1)) : kVrSkyGlow;
        tracer_.floorMtl = float(world_.flyerEntryId(vrBase_, vr::kDome));   // (the floor fades into the sky -- floorFade)
    }
    tracer_.panelPath = asset("game/assets/vr_panel.png");
    tracer_.panelOrigin = vrTrees() ? Vec3(c.x, c.y + kVrHeadUp, c.z)   // (asseteditor.bat: the sky's middle only)
                                    : headT + vrMul(hm, vrHeadOrigin_);   // (the authored origin, turned with it)
    tracer_.panelUnit = 0.1f * kVrSize;
    tracer_.panelMtl = vrTrees() ? 1.0e6f : float(vrGlassMtl_);   // (no visor in asseteditor.bat: a byte nothing wears)
    tracer_.panelFrame = float(int(t * 300.0f * lq(15.0f / 300.0f)) % 300);
    tracer_.panelCols = 40.0f;   // (vr_panel_atlas.py's COLS: 40 frames a row of 400 x 128)
    tracer_.panelGain = 3.6f;   // (over a bright room: the exposure comes down, the panel goes up)   // (the page's 2.4 over a 4-of-6 lit square, filled whole: ~1.1, a touch over)
    const int slotEnd = kDeckKitSlot0 + kDeckKitSlots;
    // (asseteditor.bat: the room at the band's END -- its first slots are the tree's crown pieces, publishDeckTree)
    int slot = vrTrees() ? std::max(kDeckKitSlot0, slotEnd - int(vrPieces_.size())) : kDeckKitSlot0;
    world_.backdropSlot = world_.shadowOnlySlot = -1;   // (set again below -- a rebuilt scene may hold its pieces elsewhere)
    for (const VrPiece &p : vrPieces_) {
        if (slot >= slotEnd) break;
        if (p.backdrop) world_.backdropSlot = slot;
        if (p.shadowOnly) world_.shadowOnlySlot = slot;
        const float lift = p.bobAmp > 0.0f ? p.bobAmp * std::sin(t * kVrBobW * 1.15f + p.bobPhase) : 0.0f;   // (the Corne's float)
        // THE SWAY (kVrSway*): a shear along the wind, x += wx a y, z += wz a y -- the foot (local y 0, which the turn keeps
        // at y 0) stays where it is, the top leans; a gust travels across the room (the phase by where it stands)
        float m[9];
        std::copy(p.m, p.m + 9, m);
        float pivX = 0.0f, pivZ = 0.0f;   // (the lean about swayY0: the translation takes back what the shear gives there)
        if (p.sway > 0.0f) {
            // (the lawn's tiles all on one phase -- each its own would open a seam between them as they lean)
            const float ph = p.sway >= kVrSwayGrass ? 0.0f : 0.22f * (p.tx * kVrWindX + p.tz * kVrWindZ);
            const float a = p.sway * (0.7f * std::sin(kTau * lq(1.1f / kTau) * t - ph) + 0.3f * std::sin(kTau * lq(2.7f / kTau) * t - 1.6f * ph));
            for (int k = 0; k < 3; ++k) m[k] += kVrWindX * a * p.m[3 + k], m[6 + k] += kVrWindZ * a * p.m[3 + k];
            pivX = -kVrWindX * a * p.swayY0, pivZ = -kVrWindZ * a * p.swayY0;
        }
        world_.setFlyerInstance(slot++, p.model, m, p.tx + pivX, p.ty + lift, p.tz + pivZ, nullptr, true);
    }
    // THE BUCK: round an oval in the background (kVrDeerC.. -- behind the podium and the bushes), at the game's walk pace
    // and frame rate, nose along the way it goes, its feet (the middle of its box's floor) on the cove's floor
    if (kVrAnimals && !vrTrees() && slot < slotEnd) {   // (kVrAnimals)
        const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw)), camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
        const float perim = 6.2831853f * std::sqrt(0.5f * (kVrDeerA * kVrDeerA + kVrDeerB * kVrDeerB));
        const float ph = kTau * t * lq(kVrDeerSpeed / perim);
        const Vec3 mid = c + camToward * kVrDeerToward;
        const Vec3 at = mid + camRight * (kVrDeerA * std::cos(ph)) + camToward * (kVrDeerB * std::sin(ph));
        const Vec3 go = camRight * (-kVrDeerA * std::sin(ph)) + camToward * (kVrDeerB * std::cos(ph));   // (d at / d ph)
        const VrDeerFrame &d = vrDeer_[int(t * kVrDeerFrames * lq(kVrDeerFps * (lq(kVrDeerSpeed / perim) * perim / kVrDeerSpeed) / kVrDeerFrames)) % kVrDeerFrames];   // (the stride kept to the pace)
        const float hyD = vrHillM(at.x - c.x, at.z - c.z);   // (over the hill)
        if (d.model >= 0) {
            float m[9];
            vrYaw(std::atan2(-go.x, -go.z), m);   // (local -z, the nose, along `go`)
            const Vec3 foot = vrMul(m, Vec3(0.5f * float(d.sx) * VOXEL_M, 0.0f, 0.5f * float(d.sz) * VOXEL_M));
            const float anchor[3] = {at.x, at.y + hyD + 0.012f, at.z};
            world_.setFlyerInstance(slot++, d.model, m, at.x - foot.x, at.y + hyD + 0.012f - foot.y, at.z - foot.z, nullptr, true,
                                    nullptr, anchor);
        }
        // A BEAR AND HER CUBS (user 2026-11-06: "add a bear and its cubs to the scene"): the game's own (life/bear,
        // life/bear_cub walk), on the buck's oval -- kept clear of the trees, rocks and bushes -- half a lap away from
        // him, so they never meet; the sow leading, the two cubs behind her side by side. They go the buck's pace, so
        // each one's stride plays faster to match (the clip's own fps x the pace over its walk speed)
        // (`lap`: where on the oval, against the buck -- the bears half a lap round, the doe with him)
        auto walker = [&](const VrDeerFrame *fr, int n, float fps, float behindM, float sideM, float lap) {
            if (slot >= slotEnd || n <= 0) return;
            const float phw = ph + lap - 6.2831853f * behindM / perim;
            const Vec3 out = camRight * (kVrDeerA * std::cos(phw)) + camToward * (kVrDeerB * std::sin(phw));   // (from the oval's middle)
            const Vec3 side = Vec3(out.x, 0.0f, out.z) * (1.0f / std::max(0.01f, length(Vec3(out.x, 0.0f, out.z))));
            const Vec3 p = mid + out + side * sideM;
            const float hyW = vrHillM(p.x - c.x, p.z - c.z);   // (over the hill)
            const Vec3 dir = camRight * (-kVrDeerA * std::sin(phw)) + camToward * (kVrDeerB * std::cos(phw));
            const VrDeerFrame &d2 = fr[int(t * fps) % n];
            if (d2.model < 0) return;
            float mm[9];
            vrYaw(std::atan2(-dir.x, -dir.z), mm);
            const Vec3 foot2 = vrMul(mm, Vec3(0.5f * float(d2.sx) * VOXEL_M, 0.0f, 0.5f * float(d2.sz) * VOXEL_M));
            const float anc[3] = {p.x, p.y + hyW + 0.012f, p.z};
            world_.setFlyerInstance(slot++, d2.model, mm, p.x - foot2.x, p.y + hyW + 0.012f - foot2.y, p.z - foot2.z, nullptr, true,
                                    nullptr, anc);
        };
        if (kVrHerd) {   // (kVrHerd)
            walker(vrBear_, kVrBearFrames, kVrBearFps * kVrDeerSpeed / kVrBearSpeed, 0.0f, 0.0f, 3.14159265f);
            walker(vrCub_, kVrBearFrames, kVrCubFps * kVrDeerSpeed / kVrCubSpeed, 2.4f, -0.45f, 3.14159265f);
            walker(vrCub_, kVrBearFrames, kVrCubFps * kVrDeerSpeed / kVrCubSpeed, 3.1f, 0.5f, 3.14159265f);
            // THE DOE, WITH THE BUCK (user 2026-11-06: "throw in the doe with the buck into the scene"): a couple of metres
            // behind him and a little outside (the game's life/deer_doe walk; 11.3 fps at 1.57 m/s, so at his 1.45 a touch slower)
            walker(vrDoe_, kVrDeerFrames, kVrDeerFps * kVrDeerSpeed / kVrDoeSpeed, 2.6f, 0.55f, 0.0f);
        }
    }
    // THE SONGBIRDS: their feet at the middle of the box's floor (songgen grows them so), turned to their heading
    const float dt = loopN > 0 ? 1.0f / float(loopFps) : vrLastMs_ < 0.0 ? 0.0f : float(std::min(0.1, (simMs_ - vrLastMs_) * 0.001));
    vrLastMs_ = simMs_;
    tickVrBirds(dt);
    for (const VrBird &b : vrBirds_) {
        if (b.at < 0 || slot >= slotEnd) continue;
        int model = b.perchModel, bx = b.px, bz = b.pz;
        if (b.flying) {   // the game's air frames: 0-6 the beat, 7 the glide on the way down, 8 the flare to land
            const float u = std::min(1.0f, b.t / b.T);
            const Vec3 d = vrBezD(b.P, 0.5f - 0.5f * std::cos(3.14159265f * u));
            const int f = (b.T - b.t) < 0.3f ? songgen::kAirFlare
                        : (d.y < -0.25f * length(d) && u > 0.5f) ? songgen::kAirGlide
                        : int(b.t * 15.0f) % songgen::kFlightFrames;
            model = b.airModel[f], bx = b.ax, bz = b.az;
        }
        if (model < 0) continue;
        float m[9];
        vrYaw(b.yaw, m);
        const Vec3 foot = vrMul(m, Vec3(0.5f * float(bx) * VOXEL_M, 0.0f, 0.5f * float(bz) * VOXEL_M));
        world_.setFlyerInstance(slot++, model, m, b.pos.x - foot.x, b.pos.y - foot.y, b.pos.z - foot.z, nullptr, true);
    }
    world_.flushFlyerInstances();
    // THE CAMERA ON IT: the cinema follow, as a click on it would start -- then the page's framing, held (no orbit)
    // (V2_VR_TRACE=1: where the cinema rig is, every 120 frames)
    static const bool kTrace = std::getenv("V2_VR_TRACE") != nullptr;
    if (kTrace && vrCineDone_ && (++vrFrames_ % 120) == 0)
        std::printf("v2: vr trace -- cinema %d rig %d slot %d cam (%.2f %.2f %.2f) headset (%.2f %.2f %.2f) eye (%.2f %.2f %.2f)\n",
                    int(cinema_), int(cineRig_), cineSlot_, double(cineCam_.x), double(cineCam_.y), double(cineCam_.z), double(c.x),
                    double(c.y + kVrHeadUp), double(c.z), double(pos_.x), double(pos_.y), double(pos_.z)),
            std::fflush(stdout);
    if (!vrCineDone_ && ++vrFrames_ > 30) {
        vrCineDone_ = true;
        // THE LIGHT HOLDS STILL (user 2026-11-06: "keep the lighting still on vr.bat"): the day clock stopped at its
        // --time -- the sun and every shadow where they are; X + the wheel steps it by hand (app_input.cpp)
        clock_.paused = true;
        // THE ANIMALS ARE FILMED TOO (user 2026-11-28: "I dont want the player in this" -- they were walked round in first
        // person): the cinema on the animal, stood off by its size (toggleCinema's own framing, done here as well when the
        // cinema was already on for the trees), the same held, mouse-turned camera as the trees'
        if (!cinema_) toggleCinema();
        if (deckCow() && cinemaFollow(kBunnySlot0)) {
            const float h = std::max(2.0f, std::max(deckCowH_, 0.75f * deckCowL_));
            cineBaseDist_ = 0.72f * h + 2.0f;
            cineLookUp_ = 0.0f;
            cineElevGoal_ = cineElev_ = kVrCamPitch;
            cineAzAuto_ = cineAzGoal_ = cineAz_ = kVrCamYaw;
            cineAzUser_ = 0.0f;
            cineZoom_ = cineZoomSm_ = 1.667f;
            cineSteered_ = true;
        }
        if (!deckCow() && cinemaFollow(kBunnySlot0)) {
            cineBaseDist_ = kVrCamDist;
            cineLookUp_ = kVrLookUp;
            cineElevGoal_ = cineElev_ = kVrCamPitch;
            cineAzAuto_ = cineAzGoal_ = cineAz_ = kVrCamYaw;
            cineAzUser_ = 0.0f;
            cineZoom_ = cineZoomSm_ = vrTrees() ? 1.667f : kVrZoomOut;   // (ZOOMED OUT -- vr.bat 2.000; asseteditor.bat keeps 1.667, its trees framed for it)
            // (V2_VR_CAM="az,elev,dist,lookUp": a close look for a test shot -- radians, metres; the zoom 1)
            if (const char *vc = std::getenv("V2_VR_CAM")) {
                float az = 0, el = 0, di = 0, lu = 0;
                if (std::sscanf(vc, "%f,%f,%f,%f", &az, &el, &di, &lu) == 4) {
                    cineAzAuto_ = cineAzGoal_ = cineAz_ = az;
                    cineElevGoal_ = cineElev_ = el;
                    cineBaseDist_ = di, cineLookUp_ = lu;
                    cineZoom_ = cineZoomSm_ = 1.0f;
                }
            }
            cineSteered_ = true;   // (held: no slow orbit -- the page's camera holds still; the mouse turns it, mouseBody)
            if (deckApple()) {     // (apple.bat: straight on to the logo, a little above, the whole word and the apple in the frame)
                cineBaseDist_ = 27.0f, cineLookUp_ = 0.0f;
                cineElevGoal_ = cineElev_ = 0.07f;
                cineZoom_ = cineZoomSm_ = 1.0f;
            }
        }
    }
    // ...AND IT CIRCLES (kVrOrbitW), but not under a drag
    if (vrCineDone_ && !vrDrag_ && vrOrbit()) cineAzUser_ += kVrOrbitW * dt;
    // ...THE LOOP TAKE'S ONE TURN A LOOP (vrLoopSec, V2_VR_LOOP_ORBIT): set, not added -- the angle IS the loop's clock (app_cinema takes it
    // undamped while a loop runs, so the wrap's whole turn is no swing)
    // (ONLY WITH V2_VR_LOOP_ORBIT=1 since 2026-11-07 -- user: "dont spin the environment": the camera holds and the headset's
    //  own turn is what goes round; tools/vr_loop.py --orbit for the circling take)
    static const bool loopOrbit = std::getenv("V2_VR_LOOP_ORBIT") != nullptr;
    if (vrCineDone_ && loopN > 0 && loopOrbit) cineAzUser_ = kTau * float(double(t) / loopL);
}

// THE SHOWCASE'S TITLE (the page's: "halo", and its line under it -- user 2026-11-06 "redesigning personal computers."),
// in the game's pixel font, at whole cells (multiples of ten pixels -- see app_hud.inl), tracked out like the page's
void ForestApp::drawVrTitle(Gui *pGui, float fbW, float fbH) {
    static bool said = false;
    if (!said) said = true, std::printf("v2: vr showcase -- the title is up (font %s)\n", px3_ ? "px3" : "MISSING"), std::fflush(stdout);
    if (!px3_ || px3Size_ <= 0.0f || noticeUi_ <= 0.0f) return;
    const float h = fbH > 0.0f ? fbH : 720.0f;
    (void)fbW;
    const float titlePx = std::max(30.0f, std::round(h * 0.11f / 10.0f) * 10.0f);
    const float linePx = std::max(10.0f, std::round(h * 0.022f / 10.0f) * 10.0f);
    const float top = std::round(h * 0.09f);
    const float cx = (fbW > 0.0f ? fbW : 1280.0f) * 0.5f;
    // THE HEADSET'S NAME, AN H1 IN TWO LINES (user 2026-11-06: "put the text vr concept as an h1 header on the vr.bat. all
    // lowercase. have vr on one line and concept on the line beneath it. actually put the name as bitlense. lowercase."):
    // "bitlense" over "concept", both at the title's size, white, in the game's pixel face, top middle. (Was "halo" and
    // its line "redesigning personal computers.", off since "remove the text from the screen".)
    (void)linePx;
    noticeText(pGui, "bitlense", cx, top, titlePx / (px3Size_ * noticeUi_), 1.0f, ImVec4(1.0f, 1.0f, 1.0f, 1.0f),
               0.14f * titlePx / noticeUi_);
    noticeText(pGui, "concept", cx, top + titlePx * 1.15f, titlePx / (px3Size_ * noticeUi_), 1.0f, ImVec4(1.0f, 1.0f, 1.0f, 1.0f),
               0.14f * titlePx / noticeUi_);
}

// THE PLAYER'S OWN ROOM (user 2026-12-14: "when I hit esc, spawn the player in a empty white room, this is seperate from
// the game world. this is the players own world. this is the beggining of the 3d UI design"). test.bat only for now.
// ...OFF AGAIN, THE CODE KEPT (user 2026-12-16: "can you remove the white box esc menu? restore the old ui before it.
// keep the white box in code though"): ESC on test.bat opens the settings panel as it did before 12-14. The room comes
// back with V2_HOME_ROOM=1 (still test.bat's env only, never the players' build).
bool homeRoomAllowed() {
    const char *h = std::getenv("V2_HOME_ROOM");
    if (!(h && h[0] && h[0] != '0')) return false;
    const char *e = std::getenv("V2_BLOCKY_CLOUDS");
    return e && e[0] && e[0] != '0';
}

// In: where you stand in the wood is kept (as the deck's door keeps it), the stage goes up as the room, and you stand in
// its middle facing the way you faced. Out: leaveStage, which puts you back exactly there.
void ForestApp::setHomeRoom(bool on) {
    if (on == gHomeRoom) return;
    if (on) {
        if (pauseOpen_) setRoomOpen(false);
        if (world_.staged() || world_.levelOn() || car_.on) return;
        woodPos_ = player_.pos;
        woodYaw_ = yaw_;
        woodPitch_ = pitch_;
        woodFly_ = player_.fly;
        gHomeRoom = true;
        world_.setStage(true);
        const Vec3 c = World::stageCentre();
        player_.pos = Vec3(c.x, World::stageFloorY(), c.z);
        player_.fly = false;
        player_.onGround = true;
        stageHoldY_ = std::numeric_limits<float>::quiet_NaN();
        pitch_ = 0.0f;
        tracer_.indoors = true;   // (no cloud deck or fog in here -- see Tracer::indoors)
        if (!looking_) setCapture(true);
    } else {
        leaveStage();   // (clears gHomeRoom -- any way off the stage leaves the room)
    }
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    tracer_.resetAccumulation();
    volfog_.invalidate();
    std::printf("v2: %s\n", on ? "home -- the player's own room" : "back to the wood");
    std::fflush(stdout);
}

void ForestApp::leaveStage() {
    if (gHomeRoom) gHomeRoom = false, tracer_.indoors = false;
    edit_.leave();
    birds_.unstage();
    world_.hideFlyerBand(kDeckKitSlot0, kDeckKitSlots);   // (the deck tree's crown pieces: nothing of theirs in the wood)
    if (deck1cm() && deck1cmShown_ > 0) world_.hideFlyerBand(kCaveSlot0, deck1cmShown_), deck1cmShown_ = 0;   // (the 1 cm tree's blocks)
    world_.setStage(false);
    if (deckHandWas_ >= 0) held_.select(deckHandWas_);   // the kit's tool back in the hand (see deckHandWas_)
    deckHandWas_ = -1;
    player_.pos = woodPos_;
    player_.fly = woodFly_;
    yaw_ = woodYaw_;
    pitch_ = woodPitch_;
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
}

void ForestApp::standInLevel() {
    player_.pos = world_.levelSpawn();
    player_.fly = false;
    player_.onGround = true;
    player_.vy = 0.0f;
    yaw_ = world_.levelSpawnYaw();
    // The wood's own default rather than dead level -- Options::pitch is 7
    // and a body standing still looks very slightly up, not at its feet.
    pitch_ = 7.0f;
    pos_ = player_.eyePosition();
    // -- THE GUN ------------------------------------------------------
    //
    // give() then select(), and both are needed: give() only moves the
    // hand when the hand is EMPTY (its note says why -- walking over a
    // pick while swinging an axe must not swap the axe out), and arriving
    // at a shooting map holding a stone axe is not what was asked for.
    // select() is what makes it the thing you are carrying.
    // -- ...AND NOTHING ELSE (user 2026-09-17: "remove all the tools from
    // the hand on the nuketown level. only the gun should be in the hand").
    //
    // THE WHEEL IS SAVED, NOT REBUILT. See HeldItem::snapshotKit: stowing
    // and re-giving would reset every stack to one, so nine stalks of wheat
    // would come home as one. The snapshot is the pair (carried, stack) per
    // slot, and it is what leaveLevel puts back -- which also puts the
    // rifle back to "not carried" for free, because it never was in the
    // wood.
    woodKit_ = held_.snapshotKit();
    for (int i = 0; i < held_.count(); ++i) held_.stow(i);
    // ...OR THE BARE HAND (--level-no-guns, earth.bat 2026-11-10: "remove the guns. just have the players hand")
    if (opt_.levelNoGuns) {
        levelBareHand();
        return;
    }
    if (rifleTool_ >= 0) {
        held_.give(rifleTool_);
        held_.select(rifleTool_);
        // -- AND IT ARRIVES LOADED -------------------------------------
        //
        // (user 2026-09-18: "have it start with 20 bullets".)
        //
        // AT THE DOOR, NOT AT START-UP. A magazine set once when the kit is
        // built is a magazine that is however empty you left it the last
        // time you were here -- walk out of nuketown on your last round and
        // walk back in with one round. The gun is handed over here and
        // nowhere else, so this is the moment it is a fresh gun.
        rifleAmmo_ = kRifleMag;
        held_.cancelReload();
    }

    // -- ...AND THE PISTOL IS IN THE WHEEL BESIDE IT -------------------
    //
    // (user 2026-09-18: "put it in the inventory, when the player scrolls
    // up it selects it".)
    //
    // GIVEN, NOT SELECTED. The rifle is what the map hands you and the
    // pistol is what scrolling up finds -- which is the whole of the ask,
    // and it is `give` without `select` that says it. See the kit block for
    // why the slot order is what makes "scroll up" mean this one.
    if (pistolTool_ >= 0) {
        held_.give(pistolTool_);
        // ...AND IT IS LOADED TOO, for the reason the rifle's magazine is
        // filled here and not at start-up: this is the moment it becomes a
        // fresh gun.
        pistolAmmo_ = kPistolMag;
    }

    // -- AND THE LAMP IS NOT (user 2026-09-17: "remove the lightbulb from
    // the hand on the fps map").
    //
    // It used to be given here so it sat one scroll up from the rifle, on
    // the reasoning that the map is where the pendants are and so the map
    // is where you would want to place one. In the hand it is a second
    // thing to scroll past on a map whose whole kit is meant to be the gun
    // -- the same instruction that emptied the wheel in the first place.
    //
    // NOTHING ELSE CHANGES. The bulb is still a tool and still works in the
    // wood, and shooting a pendant out still runs through
    // takeLevelBulbNear, which has never cared what is in the hand.
}

// THE BARE HAND IN A LEVEL (--level-no-guns): the empty hand given and in the hand, nothing else in the wheel
void ForestApp::levelBareHand() {
    for (int i = 0; i < held_.count(); ++i) held_.stow(i);
    for (int b = 0; b < held_.count(); ++b)
        if (held_.tool(b).bare >= 0) {
            held_.give(b);
            held_.select(b);
            break;
        }
    held_.shown = true;
}

bool ForestApp::enterLevelAt(const World::LevelMap &m) {
    if (!world_.levelOn()) {
        woodPos_ = player_.pos;
        woodYaw_ = yaw_;
        woodPitch_ = pitch_;
        woodFly_ = player_.fly;
        if (!world_.setLevel(true)) return false;
        // The kit swap is standInLevel's, and it is the whole of what
        // arriving means beyond a position -- the rifle, the stowed wood
        // tools, the badge. Called for its side effects; the position it
        // picks is overwritten immediately below.
        standInLevel();
    }
    player_.pos = world_.levelMapSpawn(m);
    yaw_ = world_.levelMapYaw(m);
    pitch_ = 7.0f;               // the wood's default -- see standInLevel
    player_.fly = false;
    player_.onGround = true;
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    tracer_.resetAccumulation();
    volfog_.invalidate();
    return true;
}

// [,] AND [.] -- THE MAP BEFORE / AFTER THE ONE YOU STAND IN, round the .maps' order (fps.bat, user 2026-11-12: "let me
// swap maps with the , and . keys"). Out of the car first (it stays parked on its own map); you arrive where that map
// names (LevelMap::spawnX), facing its middle.
void ForestApp::stepLevelMap(int d) {
    const auto &maps = world_.levelMaps();
    const int n = int(maps.size());
    if (n < 2 || d == 0 || player_.dead || deathAtMs_ >= 0.0) return;
    if (car_.on) carExit();
    const World::LevelMap *here = world_.levelMapAt(player_.pos.x, player_.pos.z);
    int at = 0;
    for (int i = 0; i < n; ++i)
        if (here && maps[size_t(i)].name == here->name) at = i;
    const int to = ((at + d) % n + n) % n;
    const World::LevelMap &m = maps[size_t(to)];
    if (!enterLevelAt(m)) return;
    std::printf("v2: map %d/%d -- %s (%.0f x %.0f m)\n", to + 1, n, m.name.c_str(), float(m.x1 - m.x0) * VOXEL_M,
                float(m.z1 - m.z0) * VOXEL_M);
    std::fflush(stdout);
}

void ForestApp::leaveLevel() {
    world_.setLevel(false);
    player_.pos = woodPos_;
    player_.fly = woodFly_;
    yaw_ = woodYaw_;
    pitch_ = woodPitch_;
    player_.vy = 0.0f;
    player_.onGround = false;   // the wood's ground decides, not this
    pos_ = player_.eyePosition();
    // ...AND THE GUN STAYS AT THE DOOR ("dont let the player have the gun
    // in the regular sandbox yet").
    //
    // stow() RATHER THAN dropSelected(), and the difference matters: drop
    // leaves the thing lying in the world as a pickup, which would put a
    // rifle in the wood the moment you walked home with one. stow just
    // takes the slot out of the wheel. It does not move the selection, so
    // the hand is pointed back at something that is actually carried here.
    if (rifleTool_ >= 0) held_.stow(rifleTool_);
    // ...AND THE PISTOL GOES BACK THROUGH THE SAME DOOR.
    if (pistolTool_ >= 0) held_.stow(pistolTool_);
    if (bulbTool_ >= 0) held_.stow(bulbTool_);
    // A CYCLE HALF PLAYED DOES NOT WALK HOME WITH YOU. stow() takes the
    // gun out of the wheel but not out of the clock -- leaving through
    // the door mid-reload would finish it in the wood, on whatever is in
    // your hand there. cycle() already does this when you scroll off the
    // gun; the door is the other way out. See HeldItem::cancelReload.
    held_.cancelReload();
    // ...AND THE WOOD'S OWN KIT COMES BACK, stacks and all. restoreKit
    // steps the hand off the rifle on its own if that is what was selected,
    // so there is no cycle() to get wrong here.
    if (!woodKit_.empty()) {
        held_.restoreKit(woodKit_);
        woodKit_.clear();
    }
}

void ForestApp::resetLevel() {
    if (!world_.levelOn()) return;
    const auto t0 = std::chrono::steady_clock::now();
    if (!world_.resetLevel(physics_)) return;
    const World::LevelMap *m = world_.levelMapAt(player_.pos.x, player_.pos.z);
    player_.pos = m ? world_.levelMapSpawn(*m) : world_.levelSpawn();
    yaw_ = m ? world_.levelMapYaw(*m) : world_.levelSpawnYaw();
    pitch_ = 7.0f;   // the wood's default -- see standInLevel
    player_.fly = false;
    player_.onGround = true;
    player_.vy = 0.0f;
    pos_ = player_.eyePosition();
    // FRESH GUNS, for the reason standInLevel fills them at the door and
    // not at start-up: this is the moment the map becomes new again.
    if (opt_.levelNoGuns) levelBareHand();
    else if (rifleTool_ >= 0) {
        held_.select(rifleTool_);
        rifleAmmo_ = kRifleMag;
        held_.cancelReload();
    }
    if (pistolTool_ >= 0) pistolAmmo_ = kPistolMag;
    // The film and the fog both describe a map with holes in it. The same
    // pair refreshWorld resets, for the same reason -- and resetHistory
    // rather than just accumulation, because this IS the screen-wide case
    // it is for: every pixel changed at once.
    tracer_.resetHistory();
    tracer_.resetAccumulation();
    volfog_.invalidate();
    std::printf("v2: level reset in %.0f ms -- damage undone, lamps back, %s\n",
                std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0)
                    .count(),
                m ? m->name.c_str() : "the arcade");
    std::fflush(stdout);
}

void ForestApp::clampToLevel() {
    if (!world_.levelOn()) return;
    const float r = 0.32f;   // shoulders -- clampToStage's number
    Vec3 p = player_.pos;
    const World::LevelMap *m = world_.levelMapAt(p.x, p.z);
    const float x0 = m ? world_.levelMapMinX(*m) : world_.levelMinX();
    const float x1 = m ? world_.levelMapMaxX(*m) : world_.levelMaxX();
    const float z0 = m ? world_.levelMapMinZ(*m) : world_.levelMinZ();
    const float z1 = m ? world_.levelMapMaxZ(*m) : world_.levelMaxZ();
    p.x = clampf(p.x, x0 + r, x1 - r);
    p.z = clampf(p.z, z0 + r, z1 - r);
    // ...AND A FLOOR UNDER THE WHOLE OF IT. The slab's underside is the
    // bottom of this world; nothing below it is anywhere.
    const float floorY = World::levelOrigin().y;
    if (p.y <= floorY) {
        p.y = floorY;
        player_.vy = 0.0f;
        player_.onGround = true;
    }
    player_.pos = p;
}

void ForestApp::setRoomOpen(bool on) {
    // The green button (and anything else that closes the panel) puts
    // the ladder back at the bottom. See escRung_.
    if (!on) escRung_ = 0, gButtonOnly = -1;
    if (on == pauseOpen_) return;
    pauseOpen_ = on;   // (no menu chime here -- the crafting grid's only: user 2026-10-13, "dont play the opening ui sound on
                       //  the esc menu. just the crafting menu")
    // Nothing half-pressed carries across -- see tickButtons.
    for (int b = 0; b < kButtonSlots; ++b) btnPress_[b] = btnHover_[b] = 0.0f;
    btnHeld_ = -1;
    btnPend_ = -1;
    if (!on) {
        tracer_.clearHolos();
        // ...AND ITS WINGS GO WITH IT: the settings are opened with the panel and
        // closed with it (the green button, a quit) -- see the ESC ladder
        if (menuOpen_) setMenuOpen(false);
        if (!captureBeforeRoom_ && looking_) setCapture(false);
        return;
    }

    // -- WHERE IT STANDS -------------------------------------------------
    //
    // A panel's width in front of the eye, level with it, and square to the
    // way you are facing. The heading is taken FLAT: pitch is deliberately
    // dropped, so looking at your feet when you press the key does not bury
    // the buttons in the ground or hang them over your head.
    const Vec3 f = forward();
    const float fl = sqrtf(f.x * f.x + f.z * f.z);
    const Vec3 flat = (fl > 1e-3f) ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, -1.0f);
    panelUp_ = Vec3(0.0f, 1.0f, 0.0f);
    // -- forward x up, AND THE ORDER OF THE THREE IS WHY -------------
    //
    // It was up x forward, and that is the player's LEFT: facing -Z, which
    // is where the camera points at a yaw of zero, cross((0,1,0),(0,0,-1))
    // is (-1,0,0). The row came out MIRRORED -- discord, back, quit from
    // left to right, where the room's wall had always read quit, back,
    // discord -- and it is only visible because button 0 and button 2 are
    // different colours; a symmetric panel would have hidden it.
    //
    // forward x up gives (1,0,0) for the same facing, which is +X, which is
    // the player's right. Button 0 is then on the left where it was.
    panelRight_ = normalize(cross(flat, panelUp_));
    // The face looks BACK at you, so the press travels away from you.
    panelInto_ = flat;
    panelFlat_ = flat;
    panelAt_ = player_.eyePosition() + flat * kPanelReachM;
    gMenuLift = 0.0f, gMenuDrag = false;   // (a fresh open stands in front of you -- see gMenuDrag)

    captureBeforeRoom_ = looking_;
    if (!looking_) setCapture(true);
    setRoomLabels();
    if (gButtonOnly >= 0)   // (the Esc compass alone: the other buttons' words off too)
        for (int b = 0; b < kButtonSlots; ++b)
            if (b != gButtonOnly) tracer_.holo[buttonHolo(b)] = V2Holo{};
}

auto ForestApp::panelButtonAt(int b) const -> Vec3 {
    if (gButtonOnly >= 0 && b == gButtonOnly) return panelAt_;   // (the Esc compass alone stands in the middle)
    // -- THE FOURTH IS NOT ON THE ROW (user 2026-09-21: "put it under the
    //    back green sphere").
    //
    //    So it is button 1's own column, dropped by one spacing along the
    //    panel's up. Written off panelButtonAt(1) rather than off panelAt_
    //    so it cannot drift from the button it is under -- the same reason
    //    this function exists at all.
    if (b == 3) return panelButtonAt(1) - panelUp_ * World::kBtnDropM;
    // -- THE GLOBE AND THE BOOK, THE COMPASS'S ROW (user 2026-11-01: "put the book on the esc menu somewhere in the
    //    middle, aligned with the other icons") -- the globe under quit, the book under discord, so the six stand as two
    //    rows of three
    if (b == 4) return panelButtonAt(0) - panelUp_ * World::kBtnDropM;
    if (b == 5) return panelButtonAt(2) - panelUp_ * World::kBtnDropM;
    return panelAt_ + panelRight_ * (float(b - 1) * World::kBtnSpacingM);
}

int ForestApp::buttonUnderCrosshair() const {
    if (!pauseOpen_) return -1;
    const Vec3 o = pos_;
    const Vec3 d = Camera::direction(yaw_, pitch_);
    const float r = World::buttonRadiusM();
    // A RAY AGAINST THE SPHERES. It was a ray against discs on the
    // wall plane, which was right while the buttons were painted on it --
    // now they are balls standing proud of it, and a plane test would let
    // you press one by looking at the wall BESIDE it from far enough to the
    // side. The nearest root wins, so a ball in front of another cannot be
    // pressed through.
    // kButtonSlots, NOT 3 -- AND THIS IS WHY THE FOURTH DID NOTHING.
    //
    // The settings sphere published, drew, wore its label and had an action
    // wired to it, and was still dead: every OTHER loop over the buttons
    // had been widened and the PICKER had not, so nothing could ever
    // return its index. It was a ball you could look straight at and not
    // press. A count written as a literal in one of five places is the
    // whole bug, and it is the fifth place that decides.
    int best = -1;
    float bestT = 1e9f;
    for (int b = 0; b < kButtonSlots; ++b) {
        if (gButtonOnly >= 0 && b != gButtonOnly) continue;   // (the Esc compass alone: nothing else to press)
        const Vec3 c = panelButtonAt(b);
        const float ox = o.x - c.x, oy = o.y - c.y, oz = o.z - c.z;
        const float half = ox * d.x + oy * d.y + oz * d.z;
        const float cq = ox * ox + oy * oy + oz * oz - r * r;
        const float disc = half * half - cq;
        if (disc < 0.0f) continue;
        const float sq = sqrtf(disc);
        float t = -half - sq;
        if (t <= 0.0f) t = -half + sq;      // standing inside it
        if (t <= 0.0f || t >= bestT) continue;
        bestT = t;
        best = b;
    }
    return best;
}

bool ForestApp::sandAt(float x, float z) {
    // -- A DESERT IS NOT A BEACH, AND THIS FUNCTION COULD NOT TELL ------
    //
    // The note above says what this is FOR -- "is the ground here a beach"
    // -- and the body answers "is the surface material sand", which was the
    // same question right up until there was a band whose whole floor is
    // sand. Then it silently became "is this the desert or a shore", and
    // Bunnies::blocked treats a true as an obstacle for every walker in the
    // engine.
    //
    // So the desert was uninhabitable, and in the exact way that is hardest
    // to read: the gecko, the cobra and the scorpion loaded, reported their
    // frames and their slots, and every one of them printed "none placed".
    // Nothing was wrong with the species, the gate or the lattice -- every
    // site they tried was, correctly, sand.
    //
    // THE ASK THIS RULE CAME FROM IS UNCHANGED (user 2026-09-14: "avoid
    // putting landmammals on the sand banks"). A bank is a strip of shore
    // beside water. The dunes are not that, and the 0.5 here is the same
    // line woodBit, waterAt and the tree scatter all draw -- so a rim
    // column that is half sand is still a shore to this test, and the
    // desert proper is not.
    if (world_.terrain.desertMix(x, z) >= 0.5f) return false;
    const int ci = int(std::floor(x / VOXEL_M)), cj = int(std::floor(z / VOXEL_M));
    TerrainMemo memo;
    const int h = world_.terrain.heightVox(ci, cj, memo);
    // ...and the tropics' beach, which is a ramp entry, not mat::SAND -- see colcache
    if (world_.terrain.hasTropicsMap() && world_.terrain.tropicsAt(x, z) && world_.terrain.tropicsBeach(x, z)) return true;
    return isSand(world_.terrain.topMaterial(ci, cj, h, memo));
}

float ForestApp::waterTopAt(float x, float z) {
    const int ci = int(std::floor(x / VOXEL_M)), cj = int(std::floor(z / VOXEL_M));
    TerrainMemo memo;
    const int line =
        world_.terrain.lakeLineAt(world_.terrain.wx(ci), world_.terrain.wx(cj), memo);
    if (line == VoxelTerrain::kNoWaterVox) return -1.0e30f;
    const int h = world_.terrain.heightVox(ci, cj, memo);
    if (!world_.terrain.wetColumn(ci, cj, h, line, memo)) return -1.0e30f;
    return float(line + 1) * VOXEL_M;
}

auto ForestApp::looseSwing(const DebrisHit &h, const Vec3 &eye, const Vec3 &dir) -> Swing {
    Swing s;
    s.hit = true;
    s.kind = Swing::Loose;
    s.debris = h.slot;
    s.takesAs = h.takes == kDebrisWood   ? Takes::Wood
                : h.takes == kDebrisSoil ? Takes::Soil
                                         : Takes::Stone;
    // ...AND WHETHER IT IS A MUSHROOM, which Takes above cannot say: a cap
    // answers to the axe AND the pick, and that enum holds one tool's worth
    // of material. Swing::soft is the same flag a STANDING cap arrives with
    // (swingRayModels, off Solid::bouncy), so toolTakes needs one rule for
    // both and the fallen half of a mushroom cannot end up cuttable by a
    // different tool than the standing half. See kDebrisSoft.
    s.soft = h.takes == kDebrisSoft;
    s.dist = h.t;
    s.point = h.point;
    s.material = h.mat;
    s.eye = eye;
    s.dir = dir;
    s.reach = swingReachM(dir);
    return s;
}

void ForestApp::clampToStage() {
    if (!world_.staged()) return;
    // THE PLAYER'S ROOM HAS WALLS (setHomeRoom): its four walls and its ceiling hold the body in, walking or flying -- the
    // shoulders (0.32 m) off each wall, the head (2.1 m over the feet) under the ceiling, the floor below as the deck's
    if (gHomeRoom) {
        constexpr float kR = 0.32f, kHead = 2.1f;
        Vec3 p = player_.pos;
        const float in = World::homeWallIn() + kR;
        p.x = std::clamp(p.x, World::stageMinX() + in, World::stageMaxX() - in);
        p.z = std::clamp(p.z, World::stageMinZ() + in, World::stageMaxZ() - in);
        if (p.y > World::homeCeilingY() - kHead) p.y = World::homeCeilingY() - kHead, player_.vy = std::min(player_.vy, 0.0f);
        if (p.y <= World::stageFloorY()) {
            p.y = World::stageFloorY();
            player_.vy = std::max(player_.vy, 0.0f);
            player_.onGround = !player_.fly;
        }
        player_.pos = p;
        return;
    }
    // FLYING, THE DECK HAS NO FENCE (user 2026-10-23: "let me fly outside of the grid platform") -- round a tree, under
    // the deck, anywhere. Flight off puts the walker back on it: the fence below takes the nearest point of the deck, and
    // a body below the floor is lifted onto it, so landing off the edge is never a fall into nothing.
    // ...NO FENCE NOW, AND NO LIFT (user 2026-10-29: "when pressing f in the asset editor to disable fly, it spawns me back
    // on the platform. prevent that"): flight off, you stay where you are -- the deck's floor reaches past its edges at
    // its own height (you come down to it and walk round the trees there), and under it you stand where flight ended
    if (player_.fly) {
        stageHoldY_ = std::numeric_limits<float>::quiet_NaN();
        return;
    }
    Vec3 p = player_.pos;
    float floorY = World::stageFloorY();
    if (std::isnan(stageHoldY_)) stageHoldY_ = p.y < floorY - 0.05f ? p.y : floorY;   // (the floor from the moment flight ended)
    floorY = std::min(floorY, stageHoldY_);
    if (p.y <= floorY) {
        p.y = floorY;
        player_.vy = 0.0f;
        player_.onGround = true;
    }
    player_.pos = p;
}

void ForestApp::tickButtons(float dt) {
    btnClock_ += dt;
    // V2_ROOM_HOLD=<b> holds button b at the bottom of its press and never
    // fires it -- the only way a --room --shot-ui can photograph a press,
    // since a headless run has no click.
    static const char *holdEnv = std::getenv("V2_ROOM_HOLD");
    if (holdEnv && pauseOpen_ && btnPend_ < 0) {
        const int hb = std::atoi(holdEnv);
        if (hb >= 0 && hb < kButtonSlots) btnHeld_ = hb;
    }
    for (int b = 0; b < kButtonSlots; ++b) {
        const float want = (btnHeld_ == b) ? 1.0f : 0.0f;
        const float step = dt / ((btnHeld_ == b) ? kBtnDownSec : kBtnUpSec);
        btnPress_[b] += clampf(want - btnPress_[b], -step, step);
    }
    // HOVER, off the same crosshair ray the click uses, so the tool that
    // lifts is the one a click would press. A tool being pressed stays
    // lifted: the press is measured down from where it hovers.
    const int over = pauseOpen_ ? buttonUnderCrosshair() : -1;
    // THE HOVER TICK, on the frame the crosshair comes onto a button --
    // not every frame it stays there, and not when it leaves
    if (over >= 0 && over != btnOverLast_) toolSfx_.uiHover();
    btnOverLast_ = over;
    for (int b = 0; b < kButtonSlots; ++b) {
        const float want = (over == b || btnHeld_ == b) ? 1.0f : 0.0f;
        btnHover_[b] += clampf(want - btnHover_[b], -dt / kBtnHoverSec, dt / kBtnHoverSec);
    }

    // CONTACT. The order matters: the button is put at the bottom of its
    // travel and PUBLISHED there before the action runs, so the last frame
    // the player sees -- which for the red one is the last frame there is
    // -- has the button fully down in it.
    if (btnPend_ >= 0 && btnClock_ >= btnAt_) {
        const int b = btnPend_;
        btnPend_ = -1;
        btnHeld_ = -1;              // ...and it springs back from here
        btnPress_[b] = 1.0f;
        publishPanel(true);
        pressButton(b);
        return;
    }
    // THE PANEL NO LONGER STEPS ASIDE (user 2026-10-07: "put the current esc menu in
    // the middle, the sliders on the left side and the keybinds on the right side") --
    // the settings are its two wings now, see tickVolume3d
    publishPanel(pauseOpen_);
}

void ForestApp::publishPanel(bool show) {
    if (show) {
        // THE HEADING OF THE OPEN, KEPT; THE BODY FOLLOWED -- NO SHIFT (user 2026-10-13: "when pressing esc for the
        // menu, remove the shift mechanic. like it was before"): setRoomOpen takes the flat heading, and only the
        // distance in front of the eye is re-taken here. (repositionPanel's camera follow + SHIFT pin is not used.)
        panelAt_ = player_.eyePosition() + panelFlat_ * kPanelReachM + Vec3(0.0f, gMenuLift, 0.0f);
        // -- AND THE WORDS COME WITH THEM ---------------------------
        //
        // (user 2026-09-20: "when pressing esc to bring up the esc sphere
        //  menu, the words dont stay with the spheres".)
        //
        // repositionPanel moves panelAt_ to follow the player every frame,
        // and the BUTTONS are published from panelButtonAt(b) -- which
        // reads it. The labels were written once, in openPause, off the
        // panelAt_ of that instant. So the balls walked with you and their
        // words stayed where you pressed the key.
        //
        // Re-set here, beside the publish that moves them, because that is
        // the one place the two can be seen to agree. The HEADING is still
        // never re-taken: setRoomLabel reads panelRight_/panelUp_, which
        // repositionPanel deliberately leaves alone (see its note) -- so
        // this follows the position without the mouse-follow that note is
        // about.
        setRoomLabels();
        if (gButtonOnly >= 0)
            for (int b = 0; b < kButtonSlots; ++b)
                if (b != gButtonOnly) tracer_.holo[buttonHolo(b)] = V2Holo{};
    } else {
        // ...and their words go with them: a hidden panel leaves no label
        // hanging in the air (slots 0..kButtonSlots-1 are the panel's alone)
        for (int b = 0; b < kButtonSlots; ++b) tracer_.holo[buttonHolo(b)] = V2Holo{};
    }
    // -- HOVER UP, PRESS DOWN (user 2026-09-26: "when the player hovers
    //    over the object, have it hover, then when the user left clicks
    //    to select, it presses down").
    //
    //    Both along the panel's UP. The press used to push the ball away
    //    from you, into a wall that no longer exists; a tool floating in
    //    the air reads as pressed when it is pushed down. kBtnTravelM is
    //    more than the lift, so a full press ends below where it rests.
    //    The pick sphere stays on the REST centre -- see
    //    buttonUnderCrosshair -- so the lift cannot move a tool out from
    //    under the crosshair that lifted it.
    Vec3 at[kButtonSlots];
    for (int b = 0; b < kButtonSlots; ++b) {
        const float h = btnHover_[b] * btnHover_[b] * (3.0f - 2.0f * btnHover_[b]);
        const float bob = kBtnBobM * sinf(btnClock_ * 2.4f + float(b)) * h;
        const float lift = kBtnHoverM * h + bob - World::kBtnTravelM * btnPress_[b];
        // ...AND AN IDLE FLOAT, the slider rows' own (user 2026-10-07: "make the quit,
        // back, and discord icons shake like the sliders") -- ~1.2 cm up and down and
        // ~0.8 cm sideways, each on its own slow phase; picking stays on the rest centre
        const float drift = 1.2f * float(b);
        at[b] = panelButtonAt(b) + panelUp_ * (lift + 0.012f * sinf(1.3f * btnClock_ + 0.9f * drift)) +
                panelRight_ * (0.008f * sinf(0.9f * btnClock_ + 1.7f * drift));
    }
    // ...AND EACH WORD RIDES WITH ITS BALL (user 2026-10-07: "make the text bounce with the
    // main menu icons, like the text bounces with the sliders") -- setRoomLabels put it
    // over the REST centre; it takes the same offset the ball just did (hover, press, drift)
    if (show)
        for (int b = 0; b < kButtonSlots; ++b) {
            const Vec3 dl = at[b] - panelButtonAt(b);
            V2Holo &h = tracer_.holo[buttonHolo(b)];
            if (h.cell > 0.0f) h.org = float3(h.org.x + dl.x, h.org.y + dl.y, h.org.z + dl.z);
        }
    // ...AND EVERY ICON TURNING SLOWLY (user 2026-11-01: "make the globe spin slowly like the inventory items" / "have
    // all the icons on the middle esc menu, turns slowly") -- kCraftSpinRad's 0.45 rad/s on the buttons' own clock;
    // the words stay square to you
    // (held still since 2026-11-18: "stop rotating objects in the ui")
    world_.publishButtons(show, at, panelRight_, panelUp_, panelInto_, 0.0f);
}

void ForestApp::setCraftOpen(bool on) {
    if (on == craftOpen_) return;
    craftOpen_ = on;
    // (NOT FOR A BARREL'S STORAGE -- user 2026-12-05: "theres 2 sounds associated with opening up the barrel, remove the other
    //  sound": its open plays the Esc menu's cue alone, openBarrel)
    if (on && barrelOpen_ < 0) toolSfx_.menuOpened();   // (user 2026-10-13: the 8-bit bonus chime as the crafting grid comes up -- this menu only)
    craftDenyMs_ = -1e9;
    if (on) {
        // THE HEADING OF THIS MOMENT, FLAT (pitch dropped -- looking at your feet must not bury the
        // grid), never re-taken; right = cross(forward, up), the panel's own rule (the other order is
        // the player's LEFT and mirrors the grid)
        const Vec3 f = Camera::direction(yaw_, 0.0f);
        const float l = sqrtf(f.x * f.x + f.z * f.z);
        craftFlat_ = l > 1e-4f ? Vec3{f.x / l, 0.0f, f.z / l} : Vec3{0.0f, 0.0f, -1.0f};
        craftRight_ = Vec3{-craftFlat_.z, 0.0f, craftFlat_.x};
        // THE FEATHER IN THE HAND (user 2026-10-12: "when pressing e, have the feather appear in the right hand")
        craftPrevTool_ = held_.ready() ? held_.selected() : -1;
        showcaseHand();
    } else {
        // ...and the hand gets back what it held
        if (held_.ready()) {
            if (craftPrevTool_ >= 0 && !menuHandTool(craftPrevTool_)) held_.select(craftPrevTool_);
            if (featherTool_ >= 0) held_.stow(featherTool_);
            if (invHandTool_ >= 0) held_.stow(invHandTool_);
        }
        craftPrevTool_ = -1;
    }
    tickCraft(0.0f);
}

// THE TORCH (see torchModels_): torch.vox is a stick and a five-frame flame on one shape. The shape with several
// pieces is the animation; every other piece stands in each frame. One box round all of them, so the frames line up.
// Its ORANGE is the sparks' own voxel -- a forced colour (World::forceModelColour), off the list again once the
// frames are in so no later model of the same colour catches it.
static VoxModel gTorchShowVox;   // the torch's first frame, for the inventory's showcase (craftShowVox)
static std::vector<VoxModel> gTorchShowFrames;   // ...and every frame, its flame burning there too (loadCraftItems)

// THE TORCH'S FRAMES, composed: the still pieces and each frame's flame in one box, the file's palette. loadTorch's,
// and the showcase's when a live reload has started this file's statics over (craftFrameModels)
static bool torchFrameVox(std::vector<VoxModel> *out, std::string *err) {
    out->clear();
    std::vector<uint8_t> raw;
    VoxScene sc;
    if (!voxLoadScene(v2::asset("source/wip/technology/torch.vox"), &raw, &sc, err) || sc.pieces.empty()) return false;
    int animShape = -1;
    for (size_t i = 0; i < sc.pieces.size(); ++i)
        for (size_t j = i + 1; j < sc.pieces.size(); ++j)
            if (sc.pieces[i].shape == sc.pieces[j].shape) animShape = sc.pieces[i].shape;
    long long lo[3] = {1LL << 40, 1LL << 40, 1LL << 40}, hi[3] = {-(1LL << 40), -(1LL << 40), -(1LL << 40)};
    std::vector<const VoxScene::Piece *> frames, still;
    for (const VoxScene::Piece &pc : sc.pieces) {
        (pc.shape == animShape ? frames : still).push_back(&pc);
        for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
            const long long p[3] = {pc.ox + pc.voxels[q], pc.oy + pc.voxels[q + 1], pc.oz + pc.voxels[q + 2]};
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        }
    }
    if (hi[0] < lo[0]) return false;
    if (frames.empty()) frames.push_back(nullptr);
    VoxModel mo;
    mo.sx = int(hi[0] - lo[0] + 1), mo.sy = int(hi[1] - lo[1] + 1), mo.sz = int(hi[2] - lo[2] + 1);
    mo.pal = sc.pal;
    for (size_t f = 0; f < frames.size(); ++f) {
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        auto put = [&](const VoxScene::Piece *pc) {
            if (!pc) return;
            for (size_t q = 0; q + 4 <= pc->voxelBytes; q += 4) {
                const long long x = pc->ox + pc->voxels[q] - lo[0], y = pc->oy + pc->voxels[q + 1] - lo[1],
                                z = pc->oz + pc->voxels[q + 2] - lo[2];
                mo.m[size_t(x + y * mo.sx + z * mo.sx * mo.sy)] = pc->voxels[q + 3];
            }
        };
        for (const VoxScene::Piece *pc : still) put(pc);
        put(frames[f]);
        out->push_back(mo);
    }
    return true;
}

void ForestApp::loadTorch() {
    torchModels_.clear();
    std::vector<VoxModel> held;   // every frame -- the left hand's, and kept for the right hand's torch below
    std::string err;
    if (!torchFrameVox(&held, &err)) {
        std::fprintf(stderr, "v2: torch: torch.vox %s -- no torch in the left hand%s", err.c_str(), "\n");
        return;
    }
    // ORANGE: a hue of 20-45 degrees, saturated and bright -- the flame's (252, 171, 62), not the stick's browns
    const size_t forcedWas = world_.forcedColour_.size();
    const uint8_t spark = world_.behaviourMtl(0);
    for (const auto &c : held[0].pal) {
        const int r = c[0], g = c[1], b = c[2];
        const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        if (mx != r || mx - mn < 1) continue;
        const float hue = 60.0f * float(g - b) / float(mx - mn), sat = float(mx - mn) / float(mx);
        if (hue >= 20.0f && hue <= 45.0f && sat >= 0.5f && mx >= 180) world_.forceModelColour(c[0], c[1], c[2], spark);
    }
    const VoxModel &mo = held[0];
    for (size_t f = 0; f < held.size(); ++f) {
        const int m = world_.addHeldVox(held[f], "torch.vox frame " + std::to_string(f), &torchSx_, &torchSy_, &torchSz_, 0);
        if (m >= 0) torchModels_.push_back(m);
    }
    // ...AND AS PROPS, for the placed ones (placeTorch): the same frames, flyer models, the flame the same spark
    torchPropModels_.clear();
    for (size_t f = 0; f < held.size(); ++f) {
        const int m = world_.addFlyerModel(held[f], "placed torch frame " + std::to_string(f), &torchPropSx_, &torchPropSy_,
                                           &torchPropSz_, false, 0);
        if (m < 0) break;
        torchPropModels_.push_back(m);
    }
    if (torchPropModels_.size() != held.size()) torchPropModels_.clear();
    // ...AND ONE TO CARRY (user 2026-10-26: "put the torch in the inventory along with everything else in run.bat make sure
    // its animated as well"): a tool in the right hand, its flame looping through the same frames at the same 24 a second
    // (Held::addLoopFrames, as the carried campfire's) and lit (publishHeldCampfireLight). Stowed with the rest; the opening
    // kit hands it over (giveRodKit). The pose is the left hand's, mirrored -- upright, the flame up
    if (!held.empty()) {
        gTorchShowVox = held[0];
        gTorchShowFrames = held;
        const int t = held_.count();
        if (held_.addVox(world_, "torch", held[0], "torch (technology/torch.vox)",
                         HeldPose{8.0f, -2.0f, 8.73f, 0.12f, -1.42f, 0.0f, 1.0f}, Takes::Nothing)) {
            torchTool_ = t;
            if (!held_.addLoopFrames(world_, t, held, "torch", float(kTorchFrameMs)))
                std::printf("  torch: the hand's flame frames did not load -- it is held still%c", 10);
        }
    }
    world_.forcedColour_.resize(forcedWas);
    std::printf("v2: torch: %zu frames, %d x %d x %d, flame = spark material %u\n", torchModels_.size(), mo.sx, mo.sy,
                mo.sz, unsigned(spark));
}

// The left hand's torch, a frame: at NIGHT, while the ESC menu or the crafting grid is up, never in cinema or F5's
// outside views (the right hand's rule, app_frame's handDrawn). The pose mirrors the E menu's hammer, upright.
void ForestApp::tickTorch(const V6Camera &cam, float dt) {
    const bool on = !torchModels_.empty() && isNight() && (pauseOpen_ || craftOpen_) && !cinema_ && view_ == 0;
    tracer_.offHandOn = on;
    if (!on && !torchWasOn_) return;
    torchWasOn_ = on;
    if (!on) {
        world_.setOffHandInstance(-1, nullptr, 0.0f, 0.0f, 0.0f, false);
        return;
    }
    torchClockMs_ += double(dt) * 1000.0;
    const int f = int(std::fmod(torchClockMs_ / kTorchFrameMs, double(torchModels_.size())));
    // V2_TORCH_PROBE=1 prints each step of the flame (a headless run proves it plays through its frames)
    static const bool kProbe = std::getenv("V2_TORCH_PROBE") != nullptr;
    static int lastF = -1;
    if (kProbe && f != lastF) std::printf("[torch] frame %d at %.0f ms\n", f, torchClockMs_), lastF = f;
    static const HeldPose kTorchPose{-8.0f, -2.0f, 8.73f, 0.12f, -1.42f, 0.0f, 1.0f};
    const HeldXform tx = held_.offHandXform(cam, player_.bobPhase, player_.bobAmp, kTorchPose, torchSx_, torchSy_,
                                            torchSz_);
    world_.setOffHandInstance(torchModels_[size_t(f)], tx.m, tx.tx, tx.ty, tx.tz, true);

    // ...AND THE FLAME LIGHTS, as a spark does (user 2026-10-12: "the torch voxels are not emitting light like the
    // spark voxels"). The spark MATERIAL only draws the voxel bright; lighting is the bulb list's (publishSparkLights),
    // which ran earlier this frame, so the flame joins it here, after its pose is known and before the trace.
    // Where: the box's long axis, at whichever end is higher, three voxels in -- the middle of the flame.
    const Vec3 col[3] = {Vec3(tx.m[0], tx.m[3], tx.m[6]), Vec3(tx.m[1], tx.m[4], tx.m[7]),
                         Vec3(tx.m[2], tx.m[5], tx.m[8])};
    const int sz3[3] = {torchSx_, torchSy_, torchSz_};
    const int ax = (sz3[0] >= sz3[1] && sz3[0] >= sz3[2]) ? 0 : (sz3[1] >= sz3[2] ? 1 : 2);
    const Vec3 mid = Vec3(tx.tx, tx.ty, tx.tz) + col[0] * (0.5f * float(sz3[0])) + col[1] * (0.5f * float(sz3[1])) +
                     col[2] * (0.5f * float(sz3[2]));
    const float up = col[ax].y >= 0.0f ? 1.0f : -1.0f;
    const Vec3 flame = mid + col[ax] * (up * (0.5f * float(sz3[ax]) - 3.0f));
    if (tracer_.bulbs.size() >= size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - 1);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    tracer_.bulbs.push_back(flame);
    tracer_.bulbGain.push_back(kSparkLightGain);
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all ember, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
    if (kProbe) std::printf("[torch] light at (%.2f %.2f %.2f), %zu lights\n", flame.x, flame.y, flame.z,
                            tracer_.bulbs.size());
}

// THE FISHING ROD AND THE STONE SPEAR (see rodTool_), at the END of the kit so no tool's index moves (the tests'
// --tool N). fishing_rod.vox: the pole along x, the handle at high x, the line down a column from the tip -- creams of
// string, the red and white bobber, the grey hook. (It was 11 x 1 x 10 with the pole on the top row; 10-25 it is
// 11 x 5 x 11 with a REEL on the pole whose crank, eight frames, stands a voxel above it and hangs one below.)
// THE ROD CUT IN TWO: the pole -- its longest row and everything on it, the reel and its crank above or below -- and
// the line hung under the tip, a row a model, top first -- each in the file's own box so one transform places them
// all. The line is the column with the longest run under the pole and what stands within kRodLineReach of it on each
// row (the hook beside the bobber); the reel is further along the pole and stays with it. `stringN`: how many of those
// rows, from the tip down, are STRING -- the light creams (255,246,206 .. 255,244,194), warm and pale, not the bobber's
// white or red or the hook's greys. poleZ / poleY: the pole's row and depth in the box (the fist's grip -- setGrip).
// (10-25, user video "it is completely glitched and messed up": the old cut took the box's TOP row for the pole, which
// the new crank had become -- the pole and the reel were hung on the rope as ten rows of "line".)
struct RodSplit {
    VoxModel pole;
    std::vector<VoxModel> rows;
    std::vector<float> rowY;
    float lineX = 0.5f, lineZ = 0.5f;
    int stringN = 0;
    int poleZ = 0, poleY = 0;
};
static constexpr int kRodLineReach = 2;
// THE REEL ON THE LEFT, AS DRAWN (user 2026-10-25: "you put the reel on the right side instead of the left side"): the
// held tool's box puts the file's y (depth) the other way round from MagicaVoxel's view, so the rod is mirrored across
// it as it loads -- the whole rod in the kit slot, its pole and line, every crank frame -- and the reel the user built
// on the left of the pole is on the left in the hand
static void mirrorRodY(VoxModel &vm) {
    for (int z = 0; z < vm.sz; ++z)
        for (int x = 0; x < vm.sx; ++x)
            for (int y = 0; y < vm.sy / 2; ++y)
                std::swap(vm.m[size_t(x + y * vm.sx + z * vm.sx * vm.sy)],
                          vm.m[size_t(x + (vm.sy - 1 - y) * vm.sx + z * vm.sx * vm.sy)]);
}
static bool splitRod(const VoxModel &vm, RodSplit *out) {
    if (vm.sz < 2) return false;
    // the pole's row: the most voxels in one z (the highest of a tie), its depth the commonest y on it
    int best = -1;
    for (int z = 0; z < vm.sz; ++z) {
        int n = 0;
        for (int y = 0; y < vm.sy; ++y)
            for (int x = 0; x < vm.sx; ++x) n += vm.at(x, y, z) != 0;
        if (n >= best) best = n, out->poleZ = z;
    }
    if (out->poleZ < 1) return false;
    {
        std::vector<int> ys(size_t(vm.sy), 0);
        for (int y = 0; y < vm.sy; ++y)
            for (int x = 0; x < vm.sx; ++x) ys[size_t(y)] += vm.at(x, y, out->poleZ) != 0;
        out->poleY = int(std::max_element(ys.begin(), ys.end()) - ys.begin());
    }
    // the line's column: the longest unbroken run down from the row under the pole
    int lx = -1, ly = -1, run = 0;
    for (int y = 0; y < vm.sy; ++y)
        for (int x = 0; x < vm.sx; ++x) {
            int n = 0;
            for (int z = out->poleZ - 1; z >= 0 && vm.at(x, y, z); --z) ++n;
            if (n > run) run = n, lx = x, ly = y;
        }
    if (run < 1) return false;
    out->lineX = float(lx) + 0.5f, out->lineZ = float(ly) + 0.5f;
    auto inLine = [&](int x, int y, int z) {
        return z < out->poleZ && std::abs(x - lx) <= kRodLineReach && std::abs(y - ly) <= kRodLineReach;
    };
    out->pole = vm;
    for (int z = 0; z < out->poleZ; ++z)
        for (int y = 0; y < vm.sy; ++y)
            for (int x = 0; x < vm.sx; ++x)
                if (inLine(x, y, z)) out->pole.m[size_t(x + y * vm.sx + z * vm.sx * vm.sy)] = 0;
    for (int z = out->poleZ - 1; z >= 0 && int(out->rows.size()) < kLinePieceInstances; --z) {
        VoxModel row = vm;
        std::fill(row.m.begin(), row.m.end(), uint8_t(0));
        int n = 0;
        bool cream = true;
        for (int y = 0; y < vm.sy; ++y)
            for (int x = 0; x < vm.sx; ++x) {
                const uint8_t v = vm.at(x, y, z);
                if (!v || !inLine(x, y, z)) continue;
                row.m[size_t(x + y * vm.sx + z * vm.sx * vm.sy)] = v, ++n;
                const auto &c = vm.pal[size_t(v - 1)];
                if (!(c[0] >= 200 && c[1] >= 200 && c[2] >= 140 && int(c[2]) <= int(c[0]) - 20)) cream = false;
            }
        if (!n) break;   // (the line ends where a row is empty)
        if (cream && out->stringN == int(out->rows.size())) ++out->stringN;
        out->rows.push_back(std::move(row));
        out->rowY.push_back(float(z));
    }
    if (out->stringN <= 0) out->stringN = int(out->rows.size());   // (no cream found: the whole line bends)
    return !out->rows.empty();
}

void ForestApp::loadRod() {
    // the rod: the pole up and away from the hand at the lower right, its tip right of the crosshair, the line hanging
    // under it -- solved for that framing (no shot taken); tune it live (Y) and bake the copy row back here
    // (the user's tuned rows, 2026-10-25: x 3.188 -> 4.674, then x 5.789, z 11.233, roll 1.540 for the reel)
    static const HeldPose kRodPose{5.789f, -4.993f, 11.233f, 0.060f, -2.077f, 1.540f, 1.000f};
    rodTool_ = held_.count();
    if (!held_.add(world_, "fishing rod", opt_.rod, kRodPose, Takes::Nothing)) {
        rodTool_ = -1;
    } else {
        VoxModel vm;
        std::string err;
        RodSplit rs;
        bool read = voxLoadRef(opt_.rod, &vm, &err);
        if (read) {
            mirrorRodY(vm);   // (the reel on the left -- see mirrorRodY)
            // (THE WHOLE ROD -- models[0], what a DROPPED rod is drawn with -- NO LONGER MIRRORED IN PLACE (user
            //  2026-11-29: "when dropping the fishing rod on the ground, the string is yellow, fix the pallet"):
            //  replaceHeldVox maps colours through the shared table only, and with it full the line's colour -- held in
            //  the model's PRIVATE table by the load -- snapped to a yellow. The hand draws the split pole and line rows
            //  below (their own tables, mirrored), so only the ground ever showed it; the loaded rod keeps its exact
            //  colours, the reel on its file's side. kRodMirrorWhole brings the in-place mirror back)
            constexpr bool kRodMirrorWhole = false;
            if (kRodMirrorWhole) {
                int sx = 0, sy = 0, sz = 0;
                world_.replaceHeldVox(held_.tool(rodTool_).models[0], vm, opt_.rod, &sx, &sy, &sz);
            }
        }
        if (read && splitRod(vm, &rs)) {
            int sx = 0, sy = 0, sz = 0;
            rodPole_ = world_.addHeldVox(rs.pole, "fishing rod pole", &sx, &sy, &sz, 0);
            for (size_t j = 0; j < rs.rows.size(); ++j) {
                const int m = world_.addHeldVox(rs.rows[j], "fishing rod line " + std::to_string(int(rs.rowY[j])), &sx,
                                                &sy, &sz, 0);
                if (m < 0) break;
                rodRows_.push_back(m);
                rodRowY_.push_back(rs.rowY[j]);
            }
            rodLineX_ = rs.lineX, rodLineZ_ = rs.lineZ;
            rodStringN_ = std::min(rs.stringN, int(rodRows_.size()));
            if (rodPole_ < 0 || rodRows_.empty()) rodPole_ = -1, rodRows_.clear(), rodRowY_.clear();
            // ...and the crank's other frames: MagicaVoxel's animation, every frame a model of its own under the one shape
            // (voxLoadShapeFrames -- voxParse composes only the first; voxLoadAll would take orphaned models too), each
            // the pole of its frame
            std::vector<VoxModel> frames;
            if (rodPole_ >= 0 && voxLoadShapeFrames(opt_.rod, &frames, &err)) {
                rodPoleFrames_.assign(1, rodPole_);
                for (size_t f = 1; f < frames.size(); ++f) {
                    RodSplit fs;
                    mirrorRodY(frames[f]);
                    if (frames[f].sx != vm.sx || frames[f].sy != vm.sy || frames[f].sz != vm.sz || !splitRod(frames[f], &fs))
                        break;
                    const int m = world_.addHeldVox(fs.pole, "fishing rod pole " + std::to_string(f), &sx, &sy, &sz, 0);
                    if (m < 0) break;
                    rodPoleFrames_.push_back(m);
                }
            }
            // ...and the F5 fist takes it by the handle: a voxel in from the pole's end, on the top row
            held_.setGrip(rodTool_, float(vm.sx) - 1.5f, float(rs.poleZ) + 0.5f, float(rs.poleY) + 0.5f);
        }
        std::printf("  rod      fishing rod (slot %d), its line %zu rows (%d string, the rest rigid), %zu crank frame(s)%s\n",
                    rodTool_, rodRows_.size(), rodStringN_, rodPoleFrames_.size(),
                    rodPole_ >= 0 ? "" : " -- NOT split: drawn whole and still");
    }
    // THE SPEAR, the axe's bake (a haft long up z, as the axe's); it takes nothing from the ground -- it is for life
    // (strikeLife: any life in one blow)
    spearTool_ = held_.count();
    if (!held_.add(world_, "stone spear", opt_.spear,
                   HeldPose{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f}, Takes::Nothing))
        spearTool_ = -1;
}

// the opening kit on run.bat / developer.bat (rodKit): the rod in hand, the spear, the four stone tools, the bow, a
// steak, bread and seeds beside it -- nothing else carried (the empty hand's slot stays, as keepBareArmSlot keeps it)
void ForestApp::giveRodKit() {
    if (rodTool_ < 0 && spearTool_ < 0) return;
    for (int i = 0; i < held_.count(); ++i)
        if (held_.tool(i).bare < 0) held_.stow(i);
    // ...AND THE STONE TOOLS AND THE BOW (user 2026-10-25: "spawn me with a stone axe, stone pick, stone hoe, and
    // stone shovel. and bow")
    for (const char *kit : {"stone axe", "stone pick", "stone hoe", "stone shovel", "bow"})
        for (int i = 0; i < held_.count(); ++i)
            if (std::string(held_.tool(i).name) == kit) held_.give(i);
    // ...and food and seed (user 2026-10-25: "actually give me steak on spawn" -- "give me seeds, and bread too")
    for (const int food : {steakTool_, breadTool_, seedsTool_})
        if (food >= 0) held_.give(food);
    // ...and the Esc menu's things (user 2026-10-25: "put the feather, pencil, hammer, clippers, and compass in the
    // inventory") -- the pencil the second one, not featherTool_ (the crafting menu's hand)
    // ...and the flint and steel (user 2026-10-26), and the torch ("put the torch in the inventory along with everything
    // else in run.bat")
    for (const char *kit : {"feather", "pencil", "hammer", "clippers", "compass", "flint and steel", "torch"})
        for (int i = 0; i < held_.count(); ++i)
            if (!menuHandTool(i) && std::string(held_.tool(i).name) == kit) held_.give(i);
    if (spearTool_ >= 0) held_.give(spearTool_);
    if (rodTool_ >= 0) held_.give(rodTool_);
    held_.select(rodTool_ >= 0 ? rodTool_ : spearTool_);
    held_.shown = true;
}

int ForestApp::heldDrawModel(const float *xf) const {
    const int m = held_.model();
    flintShown_ = -1;   // (the flint and steel's frame on show, -1 none -- its pieces' motion, app_frame)
    if (rodPole_ >= 0 && rodTool_ >= 0 && held_.ready() && held_.drawnTool() == rodTool_ && m >= 0)
        return rodPoleFrames_.empty() ? rodPole_ : rodPoleFrames_[size_t(rodCrank_) % rodPoleFrames_.size()];
    // THE COMPASS, ITS RED END NORTH (see compassModels_): the file's x is the instance's first column and its y the
    // third (toWorld: file z up is the instance's y) -- each needle's red end carried into the world by them, the one
    // nearest world -z shown
    if (compassTool_ >= 0 && !compassModels_.empty() && held_.ready() && held_.drawnTool() == compassTool_ && m >= 0 && xf) {
        const Vec3 cx = normalize(Vec3(xf[0], xf[3], xf[6])), cz = normalize(Vec3(xf[2], xf[5], xf[8]));
        const Vec3 north(0.0f, 0.0f, -1.0f);
        auto facing = [&](int k) {
            const Vec3 w = cx * compassRed_[size_t(k)].first + cz * compassRed_[size_t(k)].second;
            return lengthSq(w) > 1e-8f ? dot(normalize(w), north) : -2.0f;
        };
        int best = compassAt_ < int(compassModels_.size()) ? compassAt_ : 0;
        float bestF = facing(best) + 0.05f;   // (a little to beat: no flicker between two on the line between them)
        for (int k = 0; k < int(compassModels_.size()); ++k)
            if (const float f = facing(k); f > bestF) best = k, bestF = f;
        compassAt_ = best;
        return compassModels_[size_t(best)];
    }
    // THE FLINT AND STEEL (see flintFrames_): at rest its first frame; the right button held, the strike round and round
    if (flintTool_ >= 0 && !flintFrames_.empty() && held_.ready() && held_.drawnTool() == flintTool_ && m >= 0) {
        const int f = !flintStriking_ ? 0 : int(std::max(0.0, simMs_ - flintStrikeAtMs_) / (kFlintFrameMs * kFlintSlow)) % int(flintFrames_.size());
        flintShown_ = f;
        if (gFlintSmoothBase >= 0) return gFlintSmoothBase;   // (the white piece drawn apart, slid -- publishHeldFlintLight)
        return flintFrames_[size_t(f)];
    }
    return m;
}

// THE LINE, A FRAME: a rope of points hung off the tip -- gravity, the grass's wind (the prevailing wind times the shared
// gust at the player, TreeStream::gustAt, so a gust that bends the meadow bends the line with it, plus a flutter of its
// own) as a drag, and the walk, the turn, the jump and the swing through the tip it hangs from. IN THE WORLD, first
// person too (user 2026-10-24: "make the string react to the movement of the player as well"). Only the STRING bends
// (rodStringN_ rows): the bobber and the hook ride its end as one piece (user: "the white voxels and the red voxel ...
// need to be sturdy").
// ...AND CAST (rodCast_, user 2026-10-24): the LEFT button draws the rod back, the release flicks it out and throws
// the bobber off the tip, the line paying out a voxel every 10 cm behind it -- out to rodCastMaxM_, which the hold
// sets -- until it lands on the ground or floats on a lake; the RIGHT button reels it back in, a voxel at a time.
// Hanging, each row is drawn on the rod's own transform, moved (the camera's held trace in first person); cast, every
// voxel of line is a thing in the world, upright, where its stretch of rope is.
void ForestApp::tickRodLine(const V6Camera &cam, const HeldXform &hx, const HeldXform &fist, bool firstPerson,
                            bool inFist, float dt) {
    (void)cam;
    // THE CRANK HOME: not turned by the reeling this frame, it finishes its turn to frame 0 (see rodCrank_)
    if (!rodPoleFrames_.empty() && simMs_ - rodCrankAtMs_ > 50.0 && rodCrank_ > 0.0f) {
        const float n = float(rodPoleFrames_.size());
        if (rodCrankDir_ >= 0) {
            const float home = std::ceil(rodCrank_ / n) * n;
            rodCrank_ += kRodCrankFps * dt;
            if (rodCrank_ >= home) rodCrank_ = 0.0f;
        } else {   // (turned back by a cast: home backward)
            const float home = std::floor(rodCrank_ / n) * n;
            rodCrank_ -= kRodCrankFps * dt;
            if (rodCrank_ <= home) rodCrank_ = 0.0f;
        }
    }
    const int nRows = int(rodRows_.size());
    const bool rodDrawn = rodPole_ >= 0 && nRows > 0 && held_.ready() && held_.drawnTool() == rodTool_;
    const bool inWorld = rodDrawn && view_ != 0 && inFist;
    const bool on = rodDrawn && (inWorld || (firstPerson && view_ == 0));
    auto hideFrom = [&](int from) {
        for (int i = from; i < rodPiecesWas_; ++i) world_.setLinePieceInstance(i, -1, nullptr, 0.0f, 0.0f, 0.0f, false, false);
        world_.flushLinePieces(rodPiecesWas_);
        rodPiecesWas_ = std::min(rodPiecesWas_, from);
    };
    if (!on || held_.selected() != rodTool_) {   // (put away, or scrolled off: the line comes back with it)
        if (rodCast_ != 0) std::printf("v2: fishing rod: the line is in (put away)%c", 10);
        if (rodFish_ == 5) rodLandFish();   // (a fish already on the line is taken, not lost)
        else if (rodFish_ != 0) rodFishLost("the rod was put away");
        rodCast_ = 0;
        if (held_.nudgeTool == rodTool_) held_.nudgeTool = -1;
    }
    if (!on) {
        if (rodLineWas_) hideFrom(0);
        rodLineWas_ = false;
        rodRope_.on = false;
        return;
    }
    const HeldXform &x = inWorld ? fist : hx;
    const Vec3 colX(x.m[0], x.m[3], x.m[6]), colY(x.m[1], x.m[4], x.m[7]), colZ(x.m[2], x.m[5], x.m[8]);
    const Vec3 T(x.tx, x.ty, x.tz);
    auto toW = [&](float lx, float ly, float lz) { return T + colX * lx + colY * ly + colZ * lz; };

    const Vec3 tipW = toW(rodLineX_, rodRowY_[0] + 1.0f, rodLineZ_);   // the bottom of the tip's voxel
    // THE ROPE LIVES ROUND AN ANCHOR NEAR THE TIP (r.o), not in the world's own numbers (user 2026-10-24: the hanging
    // line "keeps swinging in a slow circle"): a kilometre out a float steps 0.12 mm, and a step's damping on a swinging
    // line is ~0.04 mm -- rounded away every step, so a swing never lost its energy (and a still line froze a few degrees
    // off plumb). Everything below is anchor-relative; the world is asked (surfaceAt, topAt), the fish told and the
    // pieces drawn at +O. Re-anchored, every point moved with it, once the tip is kRodAnchorM from it
    RodRope &r = rodRope_;
    if (!r.on) {
        r.o = tipW;
    } else if (lengthSq(tipW - r.o) > kRodAnchorM * kRodAnchorM) {
        const Vec3 sh = tipW - r.o;
        for (int k = 0; k <= r.n; ++k) r.p[k] = r.p[k] - sh, r.q[k] = r.q[k] - sh;
        r.tipWas = r.tipWas - sh;
        r.o = tipW;
    }
    const Vec3 O = r.o;
    const Vec3 tip = tipW - O;
    auto surfaceL = [&](const Vec3 &p, bool *wet) { return surfaceAt(p.x + O.x, p.z + O.z, wet) - O.y; };
    const float L = std::max(1e-3f, length(colY));                  // one row of line
    const Vec3 g(0.0f, -9.8f, 0.0f);
    const int nS = std::max(1, std::min(rodStringN_, nRows));        // the string's rows; the rest ride its end
    const int nTail = nRows - nS;
    // the rope's points: one every row of line up to kRodMaxNodes, then further apart -- the DRAWING still puts a voxel
    // every 10 cm along it (see below), so a 250 m cast is 400 points to move and 2,500 voxels to show
    const int maxString = std::min(kRodMaxNodes, kLinePieceInstances - nTail);
    const float restLen = L * float(nS);

    // -- THE CAST: drawn back, flicked out, reeled in --------------------------------------------------------------
    float nP = 0.0f, nY = 0.0f, nZ = 0.0f;
    bool launched = false;
    if (rodCast_ == 0 && rodCastBtn_) rodCast_ = 1, rodChargeS_ = 0.0f;
    if (rodCast_ == 1) {
        rodChargeS_ += dt;
        rodCharge_ = std::min(1.0f, rodChargeS_ / kRodChargeS);
        const float e = rodCharge_ * rodCharge_ * (3.0f - 2.0f * rodCharge_);
        nP = -0.95f * e, nY = 1.6f * e, nZ = -1.2f * e;   // the tip up and back over the shoulder
        if (!rodCastBtn_) {
            if (rodChargeS_ < 0.12f) {
                rodCast_ = 0;   // (a tap: nothing thrown)
            } else {
                rodCast_ = 2, rodFlickS_ = 0.0f, rodLanded_ = rodWet_ = false, launched = true;
                rodPullSm_ = rodDipSm_ = 0.0f;   // (a new cast carries no pull of the last fish)
                rodCastMaxM_ = kRodCastMinM + (kRodCastMaxM - kRodCastMinM) * rodCharge_;
                rodLineM_ = std::max(restLen, length((r.on ? r.p[r.n] : tip) - tip));
                std::printf("v2: fishing rod: cast -- drawn %.0f%%, up to %.1f m of line%c", rodCharge_ * 100.0f,
                            rodCastMaxM_, 10);
            }
        }
    }
    if (rodCast_ == 2) {
        rodFlickS_ += dt;
        // the flick: from drawn back to out past level in kFlick, then easing to the fishing hold
        static constexpr float kFlick = 0.16f;
        const float k = std::min(1.0f, rodFlickS_ / kFlick), ke = k * k * (3.0f - 2.0f * k);
        const float back = -0.95f * (rodCharge_ * rodCharge_ * (3.0f - 2.0f * rodCharge_));
        const float out = 0.30f;
        nP = back + (out - back) * ke, nY = 1.6f * (1.0f - ke) * (back < 0.0f ? 1.0f : 0.0f), nZ = 0.6f * ke;
        if (rodReelBtn_ && rodFlickS_ > kFlick) {   // REELING: the line in, the rod ticking with each turn of the reel
            rodLineM_ = std::max(restLen, rodLineM_ - kRodReelMps * dt);
            nP += 0.04f * std::sin(float(simMs_) * 0.025f);
            rodCrank_ = std::fmod(rodCrank_ + kRodCrankFps * dt, 64.0f);   // (the crank turning -- rodPoleFrames_)
            rodCrankAtMs_ = simMs_, rodCrankDir_ = 1;
            // ...ALL THE WAY IN, whatever the float is doing (user 2026-10-24, a screenshot: "I cant reel in all the
            // way" -- over deep water the line was in to its last half metre and the float still sat on the water
            // below the tip): the line at its shortest kRodReelDoneS is in
            rodReelInS_ = rodLineM_ <= restLen + 1e-4f ? rodReelInS_ + dt : 0.0f;
            if (rodLineM_ <= restLen + 1e-4f &&
                (!r.on || length(r.p[r.n] - tip) <= restLen * 1.3f || rodReelInS_ >= kRodReelDoneS)) {
                rodReelInS_ = 0.0f;
                rodCast_ = 0, rodLanded_ = rodWet_ = false;
                r.on = false;   // (hangs again from the tip)
                rodReeledIn_ = true;   // (a fish on the hook is landed -- tickRodFish)
                std::printf("v2: fishing rod: reeled in%c", 10);
            }
        }
        // ...AND A FISH ON IT PULLS THE TIP DOWN toward it, jerking (rodPull_, tickRodFish's)
        // (a slow nod, not a twitch: a 3.7 Hz jerk moved the tip at 1-2 m/s and tore the long line apart behind it)
        nP += rodPullSm_ * (0.22f + 0.04f * std::sin(float(simMs_) * 0.007f));
    }
    if (rodCast_ != 0) {
        held_.nudgeTool = rodTool_;
        held_.nudgeX = 0.0f, held_.nudgeY = nY, held_.nudgeZ = nZ, held_.nudgePitch = nP;
    } else if (held_.nudgeTool == rodTool_) {
        held_.nudgeTool = -1;
    }
    const bool out = rodCast_ == 2;

    // -- THE ROPE: how many points, and how far apart ----------------------------------------------------------------
    const int want = out ? std::max(nS, std::min(maxString, int(std::ceil(rodLineM_ / L)))) : nS;
    // (a teleport, a respawn, a hop: hung again where the tip now is rather than flung across the map)
    if (!r.on || lengthSq(tip - r.tipWas) > 9.0f || (!out && r.n != nS)) {
        r.n = nS, r.on = true;
        for (int k = 0; k <= nS; ++k) r.p[k] = r.q[k] = tip + Vec3(0.0f, -L * float(k), 0.0f);
        r.tipWas = tip;
        if (out && !launched) rodCast_ = 0;   // (a cast line does not survive a jump across the map)
    }
    while (r.n < want) {   // PAYING OUT: a new point off the reel, just below the tip
        for (int k = r.n + 1; k >= 2; --k) r.p[k] = r.p[k - 1], r.q[k] = r.q[k - 1];
        r.p[1] = (r.p[0] + r.p[2]) * 0.5f, r.q[1] = (r.q[0] + r.q[2]) * 0.5f;
        ++r.n;
    }
    while (r.n > want) {   // REELED: the point nearest the tip goes onto the reel
        for (int k = 1; k < r.n; ++k) r.p[k] = r.p[k + 1], r.q[k] = r.q[k + 1];
        --r.n;
    }
    const int N = r.n;
    float seg = out ? std::max(L * 0.25f, rodLineM_ / float(N)) : L;

    // THE WIND, the grass's: the prevailing wind by the gust where you stand ([L]'s wind box off: still air)
    Vec3 wind(0.0f, 0.0f, 0.0f);
    if (opt_.swayOn && trees_.ok) {
        const Vec3 pw = windField().prevailing();
        const float gust = trees_.gustAt(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z));
        wind = Vec3(pw.x, 0.0f, pw.z) * (0.35f + 1.3f * gust);
        const float s = length(wind);
        if (s > 12.0f) wind = wind * (12.0f / s);
    }
    const Vec3 across = normalize(cross(Vec3(0.0f, 1.0f, 0.0f), lengthSq(wind) > 1e-6f ? wind : Vec3(1, 0, 0)));
    const float t = float(simMs_ * 0.001);
    const float wspeed = length(wind);
    static constexpr float kDrag = 1.2f;    // 1/s against the AIR: a 4 m/s wind (or a 4 m/s walk) leans it ~26 degrees
    static constexpr float kCalm = 4.0f;    // 1/s against the TIP: a swing a turn starts settles in about a third of a second
    static constexpr float kTailW = 0.25f;  // the bobber and the hook: four times a row of string, so the end hangs heavy
    // ...and thrown, a free body: the line follows it, not it the line. 0.03 let 170 points of line (each weighing one)
    // drag a full cast back from 17 m to 14 -- a line off a reel weighs next to nothing and runs out freely
    static constexpr float kFlyW = 0.0005f;
    static constexpr float kFlyLineDrag = 0.08f;   // (the line's own drag in the air while it pays out, of kDrag)
    // ...AND NEVER OVER THE TOP: each stretch of string within kMaxBend of hanging straight -- a step up or a hop
    // threw it over the tip (149 degrees measured on the scripted walk); a string swings out, it does not flip
    static constexpr float kMaxBend = 70.0f * 3.14159265f / 180.0f;
    const float idt = dt > 1e-4f ? 1.0f / dt : 0.0f;
    const Vec3 tipV = (tip - r.tipWas) * idt;
    const bool flying = out && !rodLanded_;
    // THE LINE PULLS (user 2026-10-24: "instead of the text ... have the string line pull"): a fish biting or on the
    // hook holds the end (it does not give to the line) and runs with it, taking line off the reel up to the cast's
    // length -- the line always as long as the straight way to it, so it goes TAUT from the tip; reeling, the end
    // comes in again (it gives as a weight does) and the reel wins
    // ...EASED IN, NOT SNAPPED (user 2026-10-24: "when a fish seems to make contact, the line completely glitches out"):
    // a cast line lies round the lake bed, metres longer than the straight way, and setting it to the straight way in
    // one frame threw every point at once (and the bed stopped it falling through: see below); the tip and the float
    // follow rodPullSm_ / rodDipSm_, the pull smoothed over ~1/8 s
    rodPullSm_ += (rodPull_ - rodPullSm_) * (1.0f - std::exp(-8.0f * dt));
    if (rodPull_ <= 0.0f && rodPullSm_ < 0.01f) rodPullSm_ = 0.0f;
    const bool pulled = out && rodLanded_ && rodPullSm_ > 0.0f;
    // ...AND REELING DRAWS IT TIGHT TOO (user 2026-10-24, a screenshot while reeling: the line dropped plumb from the
    // tip to the water, a white pillar): a reel takes up a slack line, so while the reel turns the line is straightened
    // as a pulling fish's is -- rodReelSm_ the reel, eased like the pull
    rodReelSm_ += ((out && rodLanded_ && rodReelBtn_ ? 1.0f : 0.0f) - rodReelSm_) * (1.0f - std::exp(-8.0f * dt));
    if (!(out && rodLanded_)) rodReelSm_ = 0.0f;
    const float tautW = out && rodLanded_ ? std::max(rodPullSm_, rodReelSm_) : 0.0f;
    const bool taut = tautW > 0.01f;
    const float endW = flying ? kFlyW : pulled && !rodReelBtn_ ? 0.0f : (nTail > 0 ? kTailW : 1.0f);
    // ...AND THE FISH DRAWS IT TIGHT, the line is never shortened under it: shortening a line that lay along the lake
    // bed (the bed holding it) stretched it to three times its stretches and dragged the float in. The fish swims off
    // with the float instead -- the slack lifts and straightens behind it -- and only a STRAIGHT line runs off the reel
    // ...AND IT GOES TIGHT (user 2026-10-24: "the string on the fishing rod still doesnt pull tight when a fish has
    // bitten"): the swim alone took seconds to lift metres of slack off the bed, so the slack is taken up at kRodTautMps
    // -- never shorter than the straight way to the float, so the float is not dragged in -- and while it pulls the bed
    // does not hold the line (no drag, no grip: see the water below) and the stretches get more passes to straighten
    if (pulled && dt > 0.0f) {
        if (!rodReelBtn_) {
            Vec3 away(r.p[N].x - tip.x, 0.0f, r.p[N].z - tip.z);
            const float al = length(away);
            if (al > 1e-3f) {
                const float run = rodPullSm_ * kRodFishRunMps * dt * (0.6f + 0.4f * std::sin(float(simMs_) * 0.0017f));
                const Vec3 step = away * (run / al);
                r.p[N] = r.p[N] + step, r.q[N] = r.q[N] + step;
            }
        }
        const float straight = std::max(restLen, length(r.p[N] - tip));
        if (rodLineM_ > straight) rodLineM_ = std::max(straight, rodLineM_ - kRodTautMps * rodPullSm_ * dt);   // the slack
        else if (!rodReelBtn_) rodLineM_ = std::min(rodCastMaxM_, straight);   // ...or, tight, line run off the reel
        seg = std::max(L * 0.25f, rodLineM_ / float(N));   // (this frame's stretches, not the length before)
    }
    if (launched) {   // THROWN: off the tip along the look, faster and higher by the draw
        const Vec3 f = forward();
        const Vec3 v = (f * (6.0f + 16.0f * rodCharge_) + Vec3(0.0f, 2.5f + 3.0f * rodCharge_, 0.0f)) * kRodThrowGain + tipV;
        const float h0 = 1.0f / 120.0f;
        r.q[N] = r.p[N] - v * h0;
        for (int k = 1; k < N; ++k) r.q[k] = r.p[k] - v * (h0 * float(k) / float(N));
    }
    // A FIXED STEP, kRodStepS (user 2026-10-24: after a reel-in "the hanging line keeps swinging in a slow circle even
    // with no wind"): the step was the frame's dt cut into 1..8 pieces -- 4 to 8 ms, a different length every frame --
    // and Verlet carries the last step's motion into this one as if it were as long, so an uneven frame rate pumped any
    // swing it was given: a line hung dead still until something moved it, then never settled. Whole steps of the one
    // length now, the frame's remainder carried to the next (r.acc); a frame with none still moves the tip
    r.acc += std::min(dt, 0.1f);
    int steps = int(r.acc / kRodStepS);
    if (steps > 12) steps = 12, r.acc = 0.0f;   // (a long stall: caught up, not replayed)
    else r.acc -= float(steps) * kRodStepS;
    if (steps == 0) r.p[0] = r.q[0] = tip;
    if (steps > 0) {
        const float h = kRodStepS;
        const Vec3 tip0 = r.tipWas;
        const int iters = taut ? 32 : out ? 12 : 6;
        for (int s = 0; s < steps; ++s) {
            r.p[0] = r.q[0] = tip0 + (tip - tip0) * (float(s + 1) / float(steps));
            for (int k = 1; k <= N; ++k) {
                const Vec3 v = (r.p[k] - r.q[k]) * (1.0f / h);
                Vec3 a = g;
                if (k == N && flying) {
                    a = a - v * 0.15f;   // the bobber through the air
                } else {
                    // its own flutter, along and across the wind, lower down the more (a blade's tip moves the most)
                    const float fk = float(k) / float(N);
                    const float fl = (0.22f * std::sin(t * 2.3f + 0.7f * float(k)) + 0.12f * std::sin(t * 5.1f + 1.9f * float(k))) * fk;
                    const Vec3 wk = wind * (1.0f + fl) + across * (wspeed * 0.25f * std::sin(t * 1.7f + 0.9f * float(k)) * fk);
                    const float heavy = k == N && nTail > 0 ? kTailW : 1.0f;   // (the weight feels the air less)
                    a = a + (wk - v) * (kDrag * heavy * (flying ? kFlyLineDrag : 1.0f));
                    if (!out) a = a - (v - tipV) * kCalm;
                }
                const Vec3 nxt = r.p[k] + (r.p[k] - r.q[k]) + a * (h * h);
                r.q[k] = r.p[k];
                r.p[k] = nxt;
            }
            // ...PAID OUT AS IT FLIES, every step: the line as long as the bobber is far, up to what the draw allowed
            // (the points follow next frame, a voxel every 10 cm)
            if (flying) {
                const float was = rodLineM_;
                rodLineM_ = std::min(rodCastMaxM_, std::max(rodLineM_, length(r.p[N] - r.p[0]) + 0.05f));
                if (rodLineM_ > was) {   // (line off the reel: the crank backward, a frame a metre -- rodCrankDir_)
                    rodCrank_ = std::fmod(rodCrank_ - (rodLineM_ - was) + 64.0f, 64.0f);
                    rodCrankAtMs_ = simMs_, rodCrankDir_ = -1;
                }
                seg = std::max(L * 0.25f, rodLineM_ / float(N));
            }
            for (int it = 0; it < iters; ++it)
                for (int k = 0; k < N; ++k) {
                    const Vec3 d = r.p[k + 1] - r.p[k];
                    const float len = length(d);
                    if (len < 1e-6f) continue;
                    const Vec3 c = d * ((len - seg) / len);
                    // by inverse mass: the tip holds, the end (the weight, or the thrown bobber) gives less
                    const float wa = k == 0 ? 0.0f : 1.0f, wb = k + 1 == N ? endW : 1.0f;
                    if (wa + wb <= 0.0f) continue;
                    r.p[k] = r.p[k] + c * (wa / (wa + wb)), r.p[k + 1] = r.p[k + 1] - c * (wb / (wa + wb));
                }
            // NO FURTHER FROM THE TIP THAN ITS LINE: point k within k stretches of it -- what makes a reel PULL
            for (int k = 1; k <= N; ++k) {
                const Vec3 d = r.p[k] - r.p[0];
                const float lim = seg * float(k), len = length(d);
                if (len > lim && len > 1e-6f) r.p[k] = r.p[0] + d * (lim / len);
            }
            if (!out)
                for (int k = 1; k <= N; ++k) {   // (the bend's limit, from the tip down)
                    const Vec3 d = r.p[k] - r.p[k - 1];
                    if (-d.y >= seg * std::cos(kMaxBend)) continue;
                    const float hl = std::sqrt(d.x * d.x + d.z * d.z);
                    const float ux = hl > 1e-6f ? d.x / hl : 0.0f, uz = hl > 1e-6f ? d.z / hl : 0.0f;
                    const float o = seg * std::sin(kMaxBend);
                    r.p[k] = r.p[k - 1] + Vec3(ux * o, -seg * std::cos(kMaxBend), uz * o);
                }
        }
        // ON THE GROUND OR ON THE WATER, once a frame: the line lies on what it meets, the bobber floats (its red top
        // out of the water, the white and the hook under) or lies where it came down
        if (out) {
            for (int k = 1; k <= N; ++k) {
                bool wet = false;
                float sy = surfaceL(r.p[k], &wet) + (k == N && wet ? 0.1f : 0.0f);
                // ...THE LINE SINKS (user 2026-10-24: "have the string from the pole sink into the water"): in the water every
                // point but the bobber goes on down -- the water slowing it (half its speed gone a frame) -- to the bed under
                // it (topAt: the solid top, the lake's bed); the bobber still floats and the line hangs from it into the depth
                if (wet && k < N) {
                    if (r.p[k].y < sy) {
                        if (!taut) r.q[k] = r.q[k] + (r.p[k] - r.q[k]) * 0.5f;   // (the water's drag: it sinks slowly)
                        sy = clip_.topAt(r.p[k].x + O.x, r.p[k].z + O.z) - O.y;
                    } else {
                        continue;   // (still in the air over the water)
                    }
                }
                if (r.p[k].y >= sy) continue;
                r.p[k].y = sy;
                if (!taut || !wet) {   // (it drags: the water and the ground hold it -- not a line a fish has tight in
                                         //  the water; on the bank it does, or a reeled fish whips over the tip)
                    r.q[k].x += (r.p[k].x - r.q[k].x) * 0.35f;
                    r.q[k].z += (r.p[k].z - r.q[k].z) * 0.35f;
                }
                r.q[k].y = sy;
                if (k == N && !rodLanded_) {
                    rodLanded_ = true, rodWet_ = wet;
                    std::printf("v2: fishing rod: the bobber %s %.1f m out%c", wet ? "is floating" : "came down",
                                length(Vec3(r.p[N].x - tip.x, 0.0f, r.p[N].z - tip.z)), 10);
                }
            }
            if (rodLanded_ && rodWet_) {   // a float bobs
                bool wet = false;
                const float sy = surfaceL(r.p[N], &wet);
                // (...and a fish at it pulls it down: rodDip_, tickRodFish's -- the bob stills while it does)
                rodDipSm_ += (rodDip_ - rodDipSm_) * (1.0f - std::exp(-10.0f * dt));
                // (q as well: set alone, the float's height was a fall speed to the next step -- it dropped every
                // frame, pulled the line's last stretch down to the bed with it, and was set back up: a flicker)
                // ...BUT A REEL LIFTS IT OFF (the screenshot above): reeling, the water holds the float UP, never down
                const float fy = sy + 0.1f - rodDipSm_ + 0.015f * std::sin(t * 2.6f) * (rodDip_ > 0.0f ? 0.0f : 1.0f);
                if (wet) r.p[N].y = r.q[N].y = rodReelBtn_ && rodFish_ != 3 ? std::max(r.p[N].y, fy) : fy;
            }
        }
    }
    // ...TIGHT, SAID OUTRIGHT: a line of two hundred stretches only has to be 5% long to sag two metres, and the solver
    // never gets 200 points under gravity that close -- so while a fish pulls, every point is eased onto the straight
    // way from the tip to the float (a shallow 1% belly), by the pull, its speed going with it (no whip on release)
    if (out && taut && dt > 0.0f) {
        const float w = (1.0f - std::exp(-12.0f * dt)) * std::min(1.0f, tautW);
        const Vec3 a = r.p[0], b = r.p[N];
        const float D = length(b - a);
        for (int k = 1; k < N; ++k) {
            const float u = float(k) / float(N);
            const Vec3 tgt = a + (b - a) * u + Vec3(0.0f, -0.04f * D * u * (1.0f - u), 0.0f);
            Vec3 np = r.p[k] + (tgt - r.p[k]) * w;
            np.y = std::max(np.y, clip_.topAt(np.x + O.x, np.z + O.z) - O.y);   // (over a rise, not through it)
            r.q[k] = np - (r.p[k] - r.q[k]) * (1.0f - w);
            r.p[k] = np;
        }
    }
    // V2_ROD_TRACE=1 (a MEASURING switch): every frame for 4 s after a reel-in -- dt, the steps, the end against the tip
    if (static const bool kTrace = std::getenv("V2_ROD_TRACE") != nullptr; kTrace) {
        static double reelAt = -1e18;
        if (rodReeledIn_) reelAt = simMs_;
        if (simMs_ - reelAt < 4000.0) {
            const Vec3 e = r.p[N] - r.p[0], eq = r.q[N] - r.p[0];
            std::printf("[trace] %.0f ms dt %.4f steps %d N %d out %d  end (%.4f %.4f %.4f) q (%.4f %.4f %.4f) tipV %.3f%c",
                        simMs_ - reelAt, dt, steps, N, int(out), e.x, e.y, e.z, eq.x, eq.y, eq.z, length(tipV), 10);
        }
    }
    r.tipWas = tip;
    tickRodFish(dt, r.p[N] + O);

    // -- DRAWN ---------------------------------------------------------------------------------------------------------
    int used = 0;
    const Vec3 endNow = r.p[N] + O;   // (in the world, as everything drawn)
    if (!out) {   // hanging: the rod's own transform, moved; the held trace in first person
        const Vec3 endRest = toW(rodLineX_, rodRowY_[size_t(nS - 1)], rodLineZ_);   // the last string row's foot, at rest
        for (int j = 0; j < nRows; ++j) {
            const Vec3 rest = toW(rodLineX_, rodRowY_[size_t(j)] + 0.5f, rodLineZ_);
            const Vec3 d = j < nS ? (r.p[j] + r.p[j + 1]) * 0.5f + O - rest : endNow - endRest;
            world_.setLinePieceInstance(used++, rodRows_[size_t(j)], x.m, x.tx + d.x, x.ty + d.y, x.tz + d.z, true,
                                        inWorld);
        }
    } else {   // cast: upright voxels in the world, the string's five creams over and over down the line
        const float V = VOXEL_M;
        const float M[9] = {V, 0, 0, 0, V, 0, 0, 0, V};
        int vox = 0;   // (the creams in order down the whole line, not restarting at each point)
        for (int j = 0; j < N && used < kLinePieceInstances - nTail; ++j) {
            const Vec3 a = r.p[j] + O, b = r.p[j + 1] + O;
            const int cnt = std::max(1, int(std::lround(length(b - a) / L)));   // a voxel every row's length of it
            for (int i = 0; i < cnt && used < kLinePieceInstances - nTail; ++i, ++vox) {
                const int row = vox % nS;
                const Vec3 c = a + (b - a) * ((float(i) + 0.5f) / float(cnt));
                const Vec3 lc(rodLineX_, rodRowY_[size_t(row)] + 0.5f, rodLineZ_);
                world_.setLinePieceInstance(used++, rodRows_[size_t(row)], M, c.x - V * lc.x, c.y - V * lc.y,
                                            c.z - V * lc.z, true, true);
            }
        }
        // the bobber and the hook, one piece under the line's end: its top at the end
        const Vec3 foot(rodLineX_, rodRowY_[size_t(nS - 1)], rodLineZ_);
        for (int j = nS; j < nRows; ++j)
            world_.setLinePieceInstance(used++, rodRows_[size_t(j)], M, endNow.x - V * foot.x, endNow.y - V * foot.y,
                                        endNow.z - V * foot.z, true, true);
    }
    for (int i = used; i < rodPiecesWas_; ++i) world_.setLinePieceInstance(i, -1, nullptr, 0.0f, 0.0f, 0.0f, false, false);
    world_.flushLinePieces(std::max(used, rodPiecesWas_));
    rodPiecesWas_ = used;
    rodLineWas_ = true;
    // V2_ROD_PROBE=1: the line's end against the tip (m, world), the tip's speed, the wind, the bend, the cast, each second
    static const bool kProbe = std::getenv("V2_ROD_PROBE") != nullptr;
    static double lastProbe = -1e9;
    static float tipMaxV = 0.0f;   // (the tip's fastest over the second, not just the probe's own frame)
    tipMaxV = std::max(tipMaxV, length(tipV));
    if (kProbe && simMs_ - lastProbe >= 1000.0) {
        lastProbe = simMs_;
        std::printf("[rod] tip at (%.4f %.4f %.4f), its fastest this second %.3f m/s%c", tipW.x, tipW.y, tipW.z, tipMaxV, 10);
        tipMaxV = 0.0f;
        const Vec3 hk = r.p[N] - r.p[0];
        if (out) {   // ...and the line's shape: points under the ground (or the bed), its worst stretch, its lowest point
            int under = 0;
            float worst = 0.0f, low = 1e30f, sag = 0.0f;
            int worstK = 0;
            const Vec3 sAx = r.p[N] - r.p[0];
            const float sAl2 = std::max(1e-6f, lengthSq(sAx));
            for (int k = 1; k <= N; ++k) {
                if (r.p[k].y < clip_.topAt(r.p[k].x + O.x, r.p[k].z + O.z) - O.y - 0.05f) ++under;
                const float st = length(r.p[k] - r.p[k - 1]) / std::max(1e-4f, seg);
                const Vec3 rel = r.p[k] - r.p[0];
                sag = std::max(sag, length(rel - sAx * (dot(rel, sAx) / sAl2)));   // (off the tip-to-float line)
                if (st > worst) worst = st, worstK = k;
                low = std::min(low, r.p[k].y - r.p[0].y);
            }
            const Vec3 wa = r.p[worstK - 1] - r.p[0], wb = r.p[worstK] - r.p[0];
            std::printf("[rod] line: %d of %d points under the ground, worst stretch x%.2f at %d (%.2f %.2f %.2f)-(%.2f %.2f %.2f),"
                        " lowest %.2f m under the tip, sag %.2f m, pull %.2f dip %.2f fish %d%c", under, N, worst, worstK, wa.x,
                        wa.y, wa.z, wb.x, wb.y, wb.z, -low, sag, rodPullSm_, rodDipSm_, rodFish_, 10);
        }
        std::printf("[rod] %s end-tip (%.3f %.3f %.3f) tip speed %.2f m/s wind %.2f m/s, bend %.1f deg | cast %d line %.1f m"
                    " (%d pts) %s%s\n",
                    inWorld ? "fist" : "eye", hk.x, hk.y, hk.z, length(tipV), wspeed,
                    std::acos(clampf(dot(normalize(hk), normalize(g)), -1.0f, 1.0f)) * 57.2958f, rodCast_, rodLineM_, N,
                    rodLanded_ ? "landed" : "", rodWet_ ? " wet" : "");
    }
}

// the ground's top under a local point, or a lake's surface over it when there is one -- whichever is higher
float ForestApp::surfaceAt(float x, float z, bool *wet) const {
    if (wet) *wet = false;
    if (!clip_.ok) return -1e30f;
    float y = clip_.topAt(x, z);
    const int lt = clip_.lakeTopVox(int(std::floor(x / ClipGround::kCell0)), int(std::floor(z / ClipGround::kCell0)));
    if (lt != ClipGround::kNoLake && clip_.showWater) {
        const float wy = clip_.datumY + float(lt + 1) * ClipGround::kCell0;
        if (wy > y) {
            y = wy;
            if (wet) *wet = true;
        }
    }
    return y;
}

// CATCHING (see rodFish_), once a frame after the rope has moved: `bobber` is the line's end, where the float is
void ForestApp::tickRodFish(float dt, const Vec3 &bobber) {
    auto rnd = [&]() {
        rodRng_ = rodRng_ * 1664525u + 1013904223u;
        return float(rodRng_ >> 8) * (1.0f / 16777216.0f);
    };
    const bool floating = rodCast_ == 2 && rodLanded_ && rodWet_ && lakeShown_;
    if (rodCast_ != 2 || rodFish_ == 5) {   // the line is in: a hooked fish LANDED if reeled all the way, else lost
        const bool reeled = rodReeledIn_;
        rodReeledIn_ = false;
        if (rodFish_ == 4 && reeled) {
            // ON THE LINE, WHOLE (user 2026-10-24: "keep the fish in tact when reeling it" + "3 seconds after it has
            // been completely reeled in, have the player absorb it"): it hangs from the hook kRodLandedS, then is taken
            rodFish_ = 5, rodFishS_ = kRodLandedS;
            std::printf("v2: fishing rod: landed -- the fish hangs on the line%c", 10);
            std::fflush(stdout);
            // THE "FISHING" DISCOVERY (user 2026-10-25: "create a discovery called fishing. when the player catches a
            // fish, play the discovery") -- the banner and jingle as stone age's, once a session like every discovery
            unlockAch("fishing", "fishing");
        }
        if (rodFish_ == 5) {
            lake_.setLure(bobber + Vec3(0.0f, -0.1f, 0.0f), true);   // (under the hook, as the line hangs)
            if ((rodFishS_ -= dt) <= 0.0f || rodCast_ != 0) rodLandFish();   // (a new cast takes it at once)
            return;
        }
        if (rodFish_ != 0) rodFishLost("the line came in");
        rodFishS_ = 0.0f;
        return;
    }
    rodReeledIn_ = false;
    if (!floating) {   // (in the air, or on the ground: nothing to bite -- but a hooked fish rides the line to the bank)
        if (rodFish_ == 4) lake_.setLure(bobber + Vec3(0.0f, 0.3f, 0.0f), true);
        else if (rodFish_ != 0) rodFishLost("the float left the water");
        if (rodFish_ == 0) rodFishS_ = 3.0f + 7.0f * rnd();   // (the wait starts again on the water)
        return;
    }
    const float t = float(simMs_ * 0.001);
    rodDip_ = rodPull_ = 0.0f;
    switch (rodFish_) {
        case 0:   // WAITING for one to notice it
            if ((rodFishS_ -= dt) > 0.0f) break;
            rodFishIdx_ = lake_.lureFish(bobber, kRodLureM);
            if (rodFishIdx_ < 0) {
                rodFishS_ = 4.0f;   // (none near: look again in a while)
                static const bool kSay = std::getenv("V2_FISH_TEST") != nullptr;
                if (kSay) {
                    Vec3 at{0, 0, 0};
                    float d = -1.0f;
                    lake_.nearestFish(bobber, -1, &at, &d);
                    std::printf("[fish] none within %.0f m of the float -- the nearest %.0f m off%c", kRodLureM, d, 10);
                    std::fflush(stdout);
                }
                break;
            }
            rodFish_ = 1, rodFishS_ = 25.0f;   // ...and it has this long to get there
            std::printf("v2: fishing rod: a fish is coming to the float%c", 10);
            std::fflush(stdout);
            break;
        case 1:   // COMING: it swims to the float; reeling scares it
            lake_.setLure(bobber, false);
            if (rodReelBtn_) { rodFishLost("reeled before it bit"); break; }
            if (lake_.lureDist() < 0.0f || (rodFishS_ -= dt) <= 0.0f) { rodFishLost("it never came"); break; }
            if (lake_.lureDist() < 0.5f) rodFish_ = 2, rodFishS_ = 1.0f + 2.5f * rnd();
            break;
        case 2:   // NIBBLING: the float twitches, then the bite
            lake_.setLure(bobber, false);
            if (rodReelBtn_) { rodFishLost("reeled before it bit"); break; }
            rodDip_ = 0.05f * std::pow(std::max(0.0f, std::sin(t * 7.0f)), 6.0f);
            if ((rodFishS_ -= dt) <= 0.0f) {
                rodFish_ = 3, rodFishS_ = kRodBiteS;
                particles_.splash(bobber, simMs_);
                std::printf("v2: fishing rod: a bite%c", 10);
                std::fflush(stdout);
            }
            break;
        case 3:   // THE BITE: the float under -- hook it now or it is gone
            lake_.setLure(bobber, false);
            rodDip_ = 0.3f, rodPull_ = 1.0f;   // (the line goes taut and the tip dips: the bite, seen)
            if (rodReelBtn_) {
                rodFish_ = 4;
                particles_.splash(bobber, simMs_);
                std::printf("v2: fishing rod: hooked%c", 10);
                std::fflush(stdout);
            } else if ((rodFishS_ -= dt) <= 0.0f) {
                rodFishLost("too slow -- it got away");
            }
            break;
        case 4:   // HOOKED: under the float, thrashing, wherever the line takes it
            rodDip_ = 0.15f + 0.08f * std::sin(t * 13.0f);
            rodPull_ = 0.6f + 0.4f * std::max(0.0f, std::sin(t * 2.1f));   // (it fights in runs)
            lake_.setLure(bobber, true);
            if (lake_.lureDist() < 0.0f) rodFishLost("it is gone");
            break;
    }
}

// THE CATCH TAKEN (see rodFish_ 5): the fish comes off the hook WHOLE (user 2026-10-24: "dont break it up into meat
// peices, keep it in its fish form") -- one body in its own colours, absorbed at once (Debris::absorbNow), as the meat is
void ForestApp::rodLandFish() {
    const int slot = kButterflySlots + kBirdSlots + rodFishIdx_;
    const int species = lake_.lureSpecies();
    const LifeKind kind = lifeKindAt(slot);
    static const char *const kFirstSix[6] = {"salmon", "bass", "koi", "minnow", "catfish", "bluegill"};
    const char *name = kind.name && std::strcmp(kind.name, "fish") == 0 && species >= 0 && species < 6
                           ? kFirstSix[species]
                           : kind.name ? kind.name : "fish";
    v2::crumbAction("landing the %s on the rod", name);
    const int pieces = kind.alive() && rodFishIdx_ >= 0 ? world_.shatterFlyer(physics_, slot, pos_, simMs_, kDebrisSoft, /*whole=*/true) : 0;
    if (rodFishIdx_ >= 0) killLifeAt(slot), lifeHits_.clear(slot);
    toolSfx_.pickedUp();
    std::printf("v2: fishing rod: CAUGHT a %s -- whole, absorbed (%d body)%c", name, pieces, 10);
    std::fflush(stdout);
    rodFish_ = 0, rodFishIdx_ = -1, rodDip_ = rodPull_ = 0.0f, rodFishS_ = 0.0f;
}

void ForestApp::rodFishLost(const char *why) {
    lake_.freeLure();
    std::printf("v2: fishing rod: no fish -- %s%c", why, 10);
    std::fflush(stdout);
    rodFish_ = 0, rodFishIdx_ = -1, rodDip_ = rodPull_ = 0.0f;
    rodFishS_ = 4.0f + 6.0f * float((rodRng_ >> 8) & 1023u) / 1023.0f;
}

// THE SPEAR THROWN (see spearCockS_): from the hand's own place carried out along the view, aimed at the crosshair far
// off (loose's rule), at the web game's SPEAR_V -- 0.62 of the arrow -- by the wind-up; it leaves the hand
bool ForestApp::throwSpear(float windup) {
    if (spearTool_ < 0 || !held_.carrying() || held_.selected() != spearTool_ || !arrows_.ready()) return false;
    const Tool &t = held_.tool(spearTool_);
    if (t.models.empty()) return false;
    const float wk = clampf(windup, 0.0f, 1.0f);
    const Vec3 dir = forward();
    const Vec3 ho = lastHeld_.cam;
    const float carry = kArrowLaunchM / maxf(0.02f, ho.z);
    const Vec3 from = pos_ + camRight() * (ho.x * carry) + camUp() * (ho.y * carry) + dir * kArrowLaunchM;
    Vec3 v = (pos_ + dir * kArrowAimM) - from;
    const float speed = kArrowSpeed * 0.62f * (0.55f + 0.45f * wk);
    v = v * (speed / sqrtf(maxf(1e-8f, lengthSq(v))));
    v.y += kArrowUp * wk;
    // point blank: what stands between the eye and the launch point takes it (loose's rule) -- and the spear stays
    if (const int hit = arrowKill(pos_, from, false, 1); hit != -1) {
        std::printf("v2: spear -- point blank, %s%c", hit == -2 ? "a kill" : "a hit", 10);
        return true;
    }
    arrows_.launchSpear(from, v, t.models[0], t.sx, t.sy, t.sz);
    spearThrowAtMs_ = simMs_;   // (the body's throw, in F5 -- app_frame's PlayerBody::State::spearThrow)
    held_.consumeSelected();   // ...out of the hand: it is picked up where it lands
    toolSfx_.loosed();   // (the bow's whoosh: something left the hand)
    std::printf("v2: spear thrown -- wind-up %.0f%%, %.1f m/s%c", wk * 100.0f, speed, 10);
    std::fflush(stdout);
    return true;
}

// THE STONE TOOLS FROM DISK AGAIN (see stoneVoxStamp_): once a second, every kit tool read from a stone_tools .vox
// (the axe, pick, shovel, hoe, rod, spear -- not the bow's strip) whose file time moved is read again and its model
// rebuilt in place (World::replaceHeldVox, as the pencil's swap does) -- the rod's pole and line rows with it. The
// first look records the times and reads nothing.
void ForestApp::reloadStoneTools() {
    // (THE FLINT'S WHITE PIECE ON ITS OWN, once -- see gFlintSmoothBase)
    // (...made once more in a game that made it before world_held kept each held model's voxels, 2026-12-03 -- the hand
    //  mask reads the drawn base's; a zero-initialised flag, so a live reload takes it)
    static bool sFlintVolRedone;
    if (!sFlintVolRedone) sFlintVolRedone = true, gFlintSmoothTried = false;
    if (!gFlintSmoothTried &&flintTool_ >= 0 && flintFrames_.size() >= 3 && held_.ready()) {
        gFlintSmoothTried = true;
        std::vector<VoxModel> ff;
        const auto isWhite = [](const VoxModel &m, uint8_t v) {
            const auto &c = m.pal[size_t(v) - 1];
            return c[0] > 240 && c[1] > 240 && c[2] > 240;
        };
        bool ok = flintSteelFrames(&ff, true, nullptr) && ff.size() == flintFrames_.size() && ff.size() <= 16;
        VoxModel base, white;
        int nw = 0;
        if (ok) {
            base = ff[0], white = ff[0];
            for (size_t i = 0; i < base.m.size(); ++i) {
                const uint8_t v = base.m[i];
                if (!v) continue;
                if (isWhite(base, v)) base.m[i] = 0, ++nw;
                else white.m[i] = 0;
            }
            ok = nw > 0;
        }
        for (size_t f = 0; ok && f < ff.size(); ++f) {   // (its middle on every frame -- whole on each, or no slide)
            const VoxModel &m = ff[f];
            double ax = 0.0, ay = 0.0, az = 0.0;
            int n = 0;
            for (int z = 0; z < m.sz; ++z)
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x) {
                        const uint8_t v = m.at(x, y, z);
                        if (v && isWhite(m, v)) ax += x + 0.5, ay += z + 0.5, az += y + 0.5, ++n;
                    }
            if (n != nw) ok = false;
            else gFlintWhiteAt[f][0] = float(ax / n), gFlintWhiteAt[f][1] = float(ay / n), gFlintWhiteAt[f][2] = float(az / n);
        }
        const Tool &ft = held_.tool(flintTool_);
        int sx = 0, sy = 0, sz = 0;
        ok = ok && world_.replaceHeldVox(flintFrames_[1], base, "flint and steel (still)", &sx, &sy, &sz) && sx == ft.sx &&
             sy == ft.sy && sz == ft.sz;
        ok = ok && world_.replaceHeldVox(flintFrames_[2], white, "flint and steel (white piece)", &sx, &sy, &sz) &&
             sx == ft.sx && sy == ft.sy && sz == ft.sz;
        if (ok) {
            gFlintSmoothBase = flintFrames_[1], gFlintSmoothWhite = flintFrames_[2], gFlintWhiteN = int(ff.size());
            flintParts_.clear();   // (the white piece moves as its own instance now -- no stepped part for the motion vectors)
            std::printf("v2: flint and steel -- the white piece slides (%d voxels, %d keys)%c", nw, gFlintWhiteN, 10);
        } else {
            gFlintSmoothBase = gFlintSmoothWhite = -1;
            std::printf("v2: flint and steel -- the white piece stays stepped (not whole on every frame)%c", 10);
        }
        std::fflush(stdout);
    }
    if (simMs_ - stoneVoxCheckMs_ < 1000.0) return;
    stoneVoxCheckMs_ = simMs_;
    if (stoneVoxStamp_.size() < size_t(held_.count())) stoneVoxStamp_.resize(size_t(held_.count()), -1);
    for (int i = 0; i < held_.count(); ++i) {
        const Tool &t = held_.tool(i);
        // ...AND THE DECORATION'S HELD THINGS TOO (user 2026-12-03: "ok I updated stick_1. upload it or reload it in the
        // game"): the stick, the seeds, the sapling -- read again the first time they are looked at (they were never
        // watched, so the edit already made has no older stamp to differ from), then on every save as the stone tools
        const bool decor = t.path.find("decoration/") != std::string::npos;
        if (t.models.empty() || t.bow || t.food || (t.path.find("stone_tools/") == std::string::npos && !decor) ||
            t.path.size() < 4 || t.path.compare(t.path.size() - 4, 4, ".vox") != 0)
            continue;
        std::error_code ec;
        const auto ft = std::filesystem::last_write_time(std::filesystem::path(t.path), ec);
        if (ec) continue;
        const long long stamp = (long long)ft.time_since_epoch().count();
        long long &was = stoneVoxStamp_[size_t(i)];
        if (was == stamp) continue;
        const bool first = was == -1;
        was = stamp;
        if (first && !decor) continue;
        VoxModel vm;
        std::string err;
        int sx = 0, sy = 0, sz = 0;
        const bool read = voxLoadRef(t.path, &vm, &err);
        if (read && i == rodTool_) mirrorRodY(vm);   // (the reel on the left -- see mirrorRodY)
        if (!read || !world_.replaceHeldVox(t.models[0], vm, t.path, &sx, &sy, &sz)) {
            std::printf("v2: %s: %s changed but did not read again (%s)\n", t.name, t.path.c_str(), err.c_str());
            continue;
        }
        const char *name = t.name;
        held_.reshape(i, name, sx, sy, sz);
        if (i == rodTool_) {
            RodSplit rs;
            bool ok = splitRod(vm, &rs) && rodPole_ >= 0 && rs.rows.size() == rodRows_.size();
            ok = ok && world_.replaceHeldVox(rodPole_, rs.pole, "fishing rod pole", &sx, &sy, &sz);
            for (size_t j = 0; ok && j < rs.rows.size(); ++j)
                ok = world_.replaceHeldVox(rodRows_[j], rs.rows[j], "fishing rod line", &sx, &sy, &sz);
            if (ok) {
                rodRowY_ = rs.rowY;
                rodLineX_ = rs.lineX, rodLineZ_ = rs.lineZ;
                rodStringN_ = rs.stringN;
                rodRope_.on = false;   // (hung again)
                held_.setGrip(rodTool_, float(vm.sx) - 1.5f, float(rs.poleZ) + 0.5f, float(rs.poleY) + 0.5f);
                // ...and the crank's frames again (see rodPoleFrames_)
                std::vector<VoxModel> frames;
                if (voxLoadShapeFrames(t.path, &frames, &err))
                    for (size_t f = 1; f < frames.size() && f < rodPoleFrames_.size(); ++f) {
                        RodSplit fs;
                        mirrorRodY(frames[f]);
                        if (splitRod(frames[f], &fs))
                            world_.replaceHeldVox(rodPoleFrames_[f], fs.pole, "fishing rod pole", &sx, &sy, &sz);
                    }
            } else {
                std::printf("v2: fishing rod: its line's rows changed in number -- relaunch for the new line%c", 10);
            }
        } else {
            Tool g;
            HeldItem::measureGrip(g, vm);
            held_.setGrip(i, g.gripX, -1.0f, g.gripZ);
        }
        std::printf("v2: %s read again from %s (%d x %d x %d)\n", name, t.path.c_str(), sx, sy, sz);
        std::fflush(stdout);
    }
}

// THE BIT COUNT AS IT READS (user 2026-10-12: "each voxel will be represented as a bit. once a 1000 bits have been
// collected, it now displays as 1 kilobit or 1 kb. then keep progressing to mb, gb, tb, etc."): 1000 a step
static std::string bitsLabel(uint64_t n) {
    static const char *kUnit[7] = {"b", "kb", "mb", "gb", "tb", "pb", "eb"};
    if (n < 1000u) return std::to_string(n) + " b";
    double v = double(n);
    int u = 0;
    while (v >= 1000.0 && u < 6) v /= 1000.0, ++u;
    char buf[24];
    if (v < 10.0) std::snprintf(buf, sizeof buf, "%.2f %s", v, kUnit[u]);
    else if (v < 100.0) std::snprintf(buf, sizeof buf, "%.1f %s", v, kUnit[u]);
    else std::snprintf(buf, sizeof buf, "%.0f %s", v, kUnit[u]);
    return buf;
}

// THE SHOWCASE'S ITEMS (see craftShow_): which held tool each makes, and what it costs in the voxel memory's bits --
// a kb is 1000, an mb a million (craftBitsLabel). The guns, with no metal in the memory, are stone and wood.
// `label` is what the showcase writes over it: a 3D word holds twelve letters (kHoloMaxGlyphs), so the two rifles
// go by shorter names there
// THE CAMPFIRE as one model (game/assets/decoration/campfire.vox, the user's fire.vox): ten flame frames share one
// shape node over a still log base, and composed whole (voxLoad) they would all lie on top of one another -- so the base
// and the FIRST frame, as the torch's loader composes its frames (loadTorch). Also the held item's (app_load.cpp).
bool campfireFrames(std::vector<VoxModel> *out);
// ITS ORANGE IS THE SPARKS' OWN VOXEL (user 2026-10-15: "make sure that the orange voxels on the campfire are emmissive
// like the spark voxels"): every orange the model wears -- the torch's test, hue 20-45, saturated, bright; the flame's
// (255, 201, 95), not the logs' browns -- forced to the spark material for the models added next. It held only by luck
// before (the owl's eyes force that colour, and only when the birds load). Returns the list's old size: the caller
// puts it back once its models are in, so no later model of the same colour catches it.
static bool campfireOrange(const std::array<uint8_t, 4> &c) {
    const int r = c[0], g = c[1], b = c[2];
    const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
    if (mx != r || mx - mn < 1) return false;
    const float hue = 60.0f * float(g - b) / float(mx - mn), sat = float(mx - mn) / float(mx);
    return hue >= 20.0f && hue <= 45.0f && sat >= 0.5f && mx >= 180;
}
size_t campfireFlameIsSpark(World &world, const VoxModel &mo) {
    const size_t was = world.forcedColour_.size();
    const uint8_t spark = world.behaviourMtl(0);
    if (!spark) return was;
    bool used[256] = {};
    for (uint8_t v : mo.m) used[v] = true;
    for (int e = 1; e <= 255; ++e) {
        if (!used[e] || size_t(e) > mo.pal.size()) continue;
        const auto &c = mo.pal[size_t(e) - 1];
        if (campfireOrange(c)) world.forceModelColour(c[0], c[1], c[2], spark);
    }
    return was;
}

// ONE CAMPFIRE FRAME WITH A RAW STEAK ON IT (user 2026-10-15: "when the steak is on the campfire, the flames stay
// underneath, but show up on the edges of the raw steak, so it comes up slightly around the steak"). The steak lies
// flat (its .vox is 1 deep) TWO voxels over the logs, centred; the flame above that is taken out (it would come
// through the meat), a sheet of flame fills the row under the steak, and round the steak's rim -- the cells next to
// it -- the tips lick up 0-2 voxels past it, a different few each frame (`seed`). The steak's colours go in palette
// entries the campfire does not use (its 97 is the flame's; the steak's 97 a pink).
static int gCampCookTopVox = -1;   // the highest voxel row of any steak frame (its light sits just over it)
static bool campfireCookFrame(const VoxModel &fire, const VoxModel &steak, uint32_t seed, VoxModel *out, int dy = 0) {
    VoxModel c = fire;
    const int sx = c.sx, sy = c.sy, sz = c.sz;
    auto at = [&](int x, int y, int z) -> uint8_t & { return c.m[size_t(x + y * sx + z * sx * sy)]; };
    bool used[256] = {}, flame[256] = {};
    for (uint8_t v : c.m) used[v] = true;
    uint8_t flameId = 0;
    for (int e = 1; e <= 255; ++e)
        if (used[e] && size_t(e) <= c.pal.size() && campfireOrange(c.pal[size_t(e) - 1])) {
            flame[e] = true;
            if (!flameId) flameId = uint8_t(e);
        }
    int zLog = -1;   // the top of the logs
    for (int z = 0; z < sz; ++z)
        for (int y = 0; y < sy; ++y)
            for (int x = 0; x < sx; ++x) {
                const uint8_t v = at(x, y, z);
                if (v && !flame[v]) zLog = std::max(zLog, z);
            }
    // (NO FLAME IN THE FILE -- user 2026-12-03, campfire.vox's orange taken out, the flame Flow's: the steak rests a voxel
    //  over the logs, the box made tall enough by loadCampfires, and no drawn flame round it -- Flow's goes round it)
    const int zS = flameId ? std::min(zLog + 2, sz - 3) : zLog + 2;
    if (zS < 1 || steak.sx > sx || steak.sy > sy || (!flameId && zS + steak.sz > sz)) return false;
    // the steak's colours into free entries
    uint8_t map[256] = {};
    int freeE = 1;
    for (uint8_t v : steak.m) {
        if (!v || map[v]) continue;
        while (freeE <= 255 && used[freeE]) ++freeE;
        if (freeE > 255 || size_t(v) > steak.pal.size()) return false;
        map[v] = uint8_t(freeE);
        c.pal[size_t(freeE) - 1] = steak.pal[size_t(v) - 1];
        used[freeE] = true;
    }
    const int x0 = (sx - steak.sx) / 2, y0 = (sy - steak.sy) / 2 + dy;
    if (y0 < 0 || y0 + steak.sy > sy) return false;   // (shifted off the box -- gCampSteakShift)
    std::vector<uint8_t> meat(size_t(sx * sy), 0);   // the steak's footprint, flattened
    for (int y = 0; y < steak.sy; ++y)
        for (int x = 0; x < steak.sx; ++x)
            for (int z = 0; z < steak.sz; ++z) {
                const uint8_t v = steak.m[size_t(x + y * steak.sx + z * steak.sx * steak.sy)];
                if (v) meat[size_t(x0 + x + (y0 + y) * sx)] = map[v];
            }
    // the flame from the steak up, out
    for (int z = zS; z < sz; ++z)
        for (int i = 0; i < sx * sy; ++i)
            if (flame[c.m[size_t(i + z * sx * sy)]]) c.m[size_t(i + z * sx * sy)] = 0;
    uint32_t h = seed * 2654435761u + 0x9E3779B9u;
    auto rnd = [&]() {
        h ^= h << 13, h ^= h >> 17, h ^= h << 5;
        return h;
    };
    for (int y = 0; y < sy; ++y)
        for (int x = 0; x < sx; ++x) {
            const size_t i = size_t(x + y * sx);
            if (meat[i]) {
                at(x, y, zS) = meat[i];
                if (flameId && !at(x, y, zS - 1)) at(x, y, zS - 1) = flameId;   // the sheet under it
                continue;
            }
            if (!flameId) continue;
            bool rim = false;   // next to the meat, side on
            const int nx[4] = {x - 1, x + 1, x, x}, ny[4] = {y, y, y - 1, y + 1};
            for (int k = 0; k < 4; ++k)
                if (nx[k] >= 0 && nx[k] < sx && ny[k] >= 0 && ny[k] < sy && meat[size_t(nx[k] + ny[k] * sx)]) rim = true;
            if (!rim) continue;
            const uint32_t r = rnd() % 100u;   // none 25, under 25, beside 35, over it 15
            const int top = r < 25u ? -1 : r < 50u ? zS - 1 : r < 85u ? zS : zS + 1;
            for (int z = zS - 1; z <= top && z < sz; ++z)
                if (!at(x, y, z)) at(x, y, z) = flameId;
        }
    *out = std::move(c);
    return true;
}
bool campfireVox(VoxModel *out) {
    std::vector<VoxModel> f;
    if (!campfireFrames(&f) || f.empty()) return false;
    *out = std::move(f[0]);
    return true;
}
// ...THE LOGS ALONE, NO FLAME (user 2026-12-07: "remove the fire from the log in the crafting recipes"): campfire.vox's
// still pieces only, in their own box -- the bench's campfire
bool campfireLogsVox(VoxModel *out) {
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(v2::asset("game/assets/decoration/campfire.vox"), &raw, &sc, &err) || sc.pieces.empty()) return false;
    int animShape = -1;
    for (size_t i = 0; i < sc.pieces.size(); ++i)
        for (size_t j = i + 1; j < sc.pieces.size(); ++j)
            if (sc.pieces[i].shape == sc.pieces[j].shape) animShape = sc.pieces[i].shape;
    long long lo[3] = {1LL << 40, 1LL << 40, 1LL << 40}, hi[3] = {-(1LL << 40), -(1LL << 40), -(1LL << 40)};
    for (const VoxScene::Piece &pc : sc.pieces) {
        if (pc.shape == animShape) continue;
        for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
            const long long p[3] = {pc.ox + pc.voxels[q], pc.oy + pc.voxels[q + 1], pc.oz + pc.voxels[q + 2]};
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        }
    }
    if (hi[0] < lo[0]) return false;
    VoxModel mo;
    mo.sx = int(hi[0] - lo[0] + 1), mo.sy = int(hi[1] - lo[1] + 1), mo.sz = int(hi[2] - lo[2] + 1);
    mo.pal = sc.pal;
    mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
    for (const VoxScene::Piece &pc : sc.pieces) {
        if (pc.shape == animShape) continue;
        for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
            const long long x = pc.ox + pc.voxels[q] - lo[0], y = pc.oy + pc.voxels[q + 1] - lo[1], z = pc.oz + pc.voxels[q + 2] - lo[2];
            mo.m[size_t(x + y * mo.sx + z * mo.sx * mo.sy)] = pc.voxels[q + 3];
        }
    }
    *out = std::move(mo);
    return true;
}
// ...AND EVERY FRAME, the still base under each flame frame in turn (a placed campfire burns through them)
bool campfireFrames(std::vector<VoxModel> *out) {
    out->clear();
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(v2::asset("game/assets/decoration/campfire.vox"), &raw, &sc, &err) || sc.pieces.empty()) return false;
    int animShape = -1;
    for (size_t i = 0; i < sc.pieces.size(); ++i)
        for (size_t j = i + 1; j < sc.pieces.size(); ++j)
            if (sc.pieces[i].shape == sc.pieces[j].shape) animShape = sc.pieces[i].shape;
    long long lo[3] = {1LL << 40, 1LL << 40, 1LL << 40}, hi[3] = {-(1LL << 40), -(1LL << 40), -(1LL << 40)};
    std::vector<const VoxScene::Piece *> still, frames;
    for (const VoxScene::Piece &pc : sc.pieces) {
        (pc.shape == animShape ? frames : still).push_back(&pc);
        for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
            const long long p[3] = {pc.ox + pc.voxels[q], pc.oy + pc.voxels[q + 1], pc.oz + pc.voxels[q + 2]};
            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
        }
    }
    if (hi[0] < lo[0]) return false;
    if (frames.empty()) frames.push_back(nullptr);
    for (const VoxScene::Piece *fr : frames) {
        VoxModel mo;
        mo.sx = int(hi[0] - lo[0] + 1), mo.sy = int(hi[1] - lo[1] + 1), mo.sz = int(hi[2] - lo[2] + 1);
        mo.pal = sc.pal;
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        auto put = [&](const VoxScene::Piece *pc) {
            if (!pc) return;
            for (size_t q = 0; q + 4 <= pc->voxelBytes; q += 4) {
                const long long x = pc->ox + pc->voxels[q] - lo[0], y = pc->oy + pc->voxels[q + 1] - lo[1], z = pc->oz + pc->voxels[q + 2] - lo[2];
                mo.m[size_t(x + y * mo.sx + z * mo.sx * mo.sy)] = pc->voxels[q + 3];
            }
        };
        for (const VoxScene::Piece *pc : still) put(pc);
        put(fr);
        out->push_back(std::move(mo));
    }
    return true;
}

// THE FLINT AND STEEL'S STRIKE (user 2026-10-26: "load in flint and steel into the game along with the animations"):
// game/assets/technology/flint_steel.vox is keyframed -- the striker swept across over frames 0-5, the spark's shape an
// empty model at 0 and the orange voxel from 1, flying off -- so each frame is composed at its own keys (voxWantFrame,
// and voxShapeByFrame for the spark's swap), every one in ONE box (the union of all frames: the hand's pose holds still)
// ...AND WHERE ITS MOVING PIECES ARE, frame by frame (`parts`, the hand's motion vectors -- V6Params::heldPartLo): per
// frame, up to two pieces whose place changes (the striker, the spark) as 7 floats each -- the box they fill in the HELD
// MODEL'S OBJECT SPACE (voxels: the model's x, its height, its depth -- toWorldWhole), lo then hi, and 1 if it is there
bool flintSteelFrames(std::vector<VoxModel> *out, bool turned = true, std::vector<std::array<float, 14>> *parts = nullptr) {
    out->clear();
    const std::string path = v2::asset("game/assets/technology/flint_steel.vox");
    struct Vx { long long x, y, z; uint8_t c; };
    std::vector<std::vector<Vx>> frames;
    struct Box { long long lo[3], hi[3]; };
    std::vector<std::map<int, Box>> shapeBox;   // per frame: each shape's voxels' box (file space)
    std::array<std::array<uint8_t, 4>, 255> pal{};
    long long lo[3] = {1LL << 40, 1LL << 40, 1LL << 40}, hi[3] = {-(1LL << 40), -(1LL << 40), -(1LL << 40)};
    const int wasFrame = voxWantFrame();
    const bool wasByFrame = voxShapeByFrame();
    voxShapeByFrame() = true;
    voxMaxFrame() = 0;
    int last = 0;
    for (int f = 0; f <= last && f < 64; ++f) {
        voxWantFrame() = f;
        std::vector<uint8_t> raw;
        VoxScene sc;
        std::string err;
        if (!voxLoadScene(path, &raw, &sc, &err) || sc.pieces.empty()) break;
        if (f == 0) last = voxMaxFrame(), pal = sc.pal;
        std::vector<Vx> vs;
        std::map<int, Box> boxes;
        for (const VoxScene::Piece &pc : sc.pieces)
            for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
                const Vx v{pc.ox + pc.voxels[q], pc.oy + pc.voxels[q + 1], pc.oz + pc.voxels[q + 2], pc.voxels[q + 3]};
                // THE FILE'S OWN SPARK OUT (user 2026-10-26: "remove the spark that comes with the flint and steel vox file.
                // just time the sparks correctly to the timing of the white piece"): its orange voxel is left out of every
                // frame; the game's sparks fly from the white piece where it strikes (ForestApp::flintSparkAt_)
                if (v.c) {
                    const auto &c = sc.pal[size_t(v.c) - 1];
                    if (c[0] > 200 && c[1] > 110 && c[1] < 220 && c[2] < 130) continue;
                }
                vs.push_back(v);
                auto it = boxes.find(pc.shape);
                if (it == boxes.end()) boxes[pc.shape] = Box{{v.x, v.y, v.z}, {v.x, v.y, v.z}};
                else {
                    Box &b = it->second;
                    b.lo[0] = std::min(b.lo[0], v.x), b.lo[1] = std::min(b.lo[1], v.y), b.lo[2] = std::min(b.lo[2], v.z);
                    b.hi[0] = std::max(b.hi[0], v.x), b.hi[1] = std::max(b.hi[1], v.y), b.hi[2] = std::max(b.hi[2], v.z);
                }
                lo[0] = std::min(lo[0], v.x), lo[1] = std::min(lo[1], v.y), lo[2] = std::min(lo[2], v.z);
                hi[0] = std::max(hi[0], v.x), hi[1] = std::max(hi[1], v.y), hi[2] = std::max(hi[2], v.z);
            }
        frames.push_back(std::move(vs));
        shapeBox.push_back(std::move(boxes));
    }
    voxWantFrame() = wasFrame;
    voxShapeByFrame() = wasByFrame;
    if (frames.empty() || hi[0] < lo[0]) return false;
    for (const std::vector<Vx> &vs : frames) {
        VoxModel mo;
        mo.sx = int(hi[0] - lo[0] + 1), mo.sy = int(hi[1] - lo[1] + 1), mo.sz = int(hi[2] - lo[2] + 1);
        mo.pal = pal;
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        // TURNED HALF ROUND, FOR THE HAND (user 2026-10-26: "flip the flint steel so that the iron peice is on the other
        // side facing the player"): x and z reversed, nothing mirrored -- the file's z is its UP, so this is also upside
        // down, which the hand's pose (the user's bake on this model) answers; the showcase reads it unturned
        for (const Vx &v : vs)
            mo.m[size_t((turned ? hi[0] - v.x : v.x - lo[0]) + (v.y - lo[1]) * mo.sx +
                        (turned ? hi[2] - v.z : v.z - lo[2]) * mo.sx * mo.sy)] = v.c;
        out->push_back(std::move(mo));
    }
    if (parts) {
        // the shapes that move: any whose box is not the same on every frame (or that is missing from one)
        std::vector<int> moving;
        std::map<int, int> seen;
        for (const auto &fb : shapeBox)
            for (const auto &kv : fb) seen[kv.first]++;
        for (const auto &kv : seen) {
            bool moves = kv.second != int(shapeBox.size());
            const Box *first = nullptr;
            for (const auto &fb : shapeBox) {
                const auto it = fb.find(kv.first);
                if (it == fb.end()) continue;
                if (!first) first = &it->second;
                else
                    for (int a = 0; a < 3; ++a) moves = moves || it->second.lo[a] != first->lo[a] || it->second.hi[a] != first->hi[a];
            }
            if (moves && moving.size() < 2) moving.push_back(kv.first);
        }
        parts->assign(shapeBox.size(), std::array<float, 14>{});
        for (size_t f = 0; f < shapeBox.size(); ++f)
            for (size_t k = 0; k < moving.size(); ++k) {
                const auto it = shapeBox[f].find(moving[k]);
                if (it == shapeBox[f].end()) continue;
                const Box &b = it->second;
                // the model's own cells (turned as above), then object space: x, height (file z), depth (file y)
                const long long mx0 = turned ? hi[0] - b.hi[0] : b.lo[0] - lo[0], mx1 = turned ? hi[0] - b.lo[0] : b.hi[0] - lo[0];
                const long long my0 = b.lo[1] - lo[1], my1 = b.hi[1] - lo[1];
                const long long mz0 = turned ? hi[2] - b.hi[2] : b.lo[2] - lo[2], mz1 = turned ? hi[2] - b.lo[2] : b.hi[2] - lo[2];
                float *o = (*parts)[f].data() + k * 7;
                o[0] = float(mx0), o[1] = float(mz0), o[2] = float(my0);
                o[3] = float(mx1 + 1), o[4] = float(mz1 + 1), o[5] = float(my1 + 1);
                o[6] = 1.0f;
            }
    }
    return true;
}

// THE NIGHT EYES' TWO CUBES: one voxel each, its colour sent straight to its glowing material (forceModelColour) --
// green to the reserved night-eye id, red to the ember's -- and the green made a light (the ember is one already)
void ForestApp::loadNightEyes() {
    const uint8_t green = world_.behaviourMtl(4), red = world_.behaviourMtl(1);
    if (!green) {
        std::printf("  eyes     OFF: no night-eye material reserved%c", 10);
        return;
    }
    const size_t forcedWas = world_.forcedColour_.size();
    world_.forceModelColour(kNightEyeGreenRgb[0], kNightEyeGreenRgb[1], kNightEyeGreenRgb[2], green);
    world_.forceModelColour(kSparkRedCand[4][0], kSparkRedCand[4][1], kSparkRedCand[4][2], red);
    for (int k = 0; k < 2; ++k) {
        VoxModel vm;
        vm.sx = vm.sy = vm.sz = 1;
        vm.m.assign(1, 1);
        vm.pal[0] = k == 0 ? std::array<uint8_t, 4>{kNightEyeGreenRgb[0], kNightEyeGreenRgb[1], kNightEyeGreenRgb[2], 255}
                           : std::array<uint8_t, 4>{kSparkRedCand[4][0], kSparkRedCand[4][1], kSparkRedCand[4][2], 255};
        int sx = 0, sy = 0, sz = 0;
        nightEyeModel_[k] = world_.addFlyerModel(vm, k == 0 ? "night eye (green)" : "night eye (red)", &sx, &sy, &sz, false, 0, false);
    }
    world_.forcedColour_.resize(forcedWas);
    // AN EMISSIVE GREEN AS BRIGHT AS THE FIRE'S SPARKS ("like the torch fire voxels"): kSparkEmit's 5, in green
    tracer_.addEmitter(green, Vec3(0.6f, kSparkEmit[0], 1.2f));
    std::printf("  eyes     night eyes: green material %u (an emitter), the wolves' red the ember's %u%c", unsigned(green), unsigned(red), 10);
}

void ForestApp::tickNightEyes() {
    if (nightEyeModel_[0] < 0) return;
    // ...AND BY DAY A HUNTING PACK'S (user 2026-11-21: "have the wolf pack attack the player.. make sure they have red
    // eyes"): the wolves coming for you show their red eyes in the sun too -- theirs alone
    const bool night = isNight();
    const bool on = (night || bunnies_.anyWolfAngry()) && !world_.levelOn();
    if (!on) {
        if (!nightEyesShown_) return;
        for (int s = 0; s < kNightEyeSlots; ++s)
            world_.publishProp(kNightEyeSlot0 + s, false, nightEyeModel_[0], 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        world_.flushFlyerInstances();
        nightEyesShown_ = false;
        return;
    }
    // the land's life: every walker, and the rabbits (the owl, a bird, keeps its own orange -- its eyes are sparks)
    static std::vector<World::NightEye> eyes;
    eyes.clear();
    // (by day every walker is asked -- the nearest few would leave out a hunting wolf further off -- and the wolves
    //  hunting you alone kept, below; the rabbits are no wolves)
    world_.nightEyes(kMarchSlot0, kMarchSlots, pos_, night ? kNightEyeAnimals : kMarchSlots, &eyes);
    if (night) world_.nightEyes(kBunnySlot0, kBunnySlots, pos_, kNightEyeAnimals, &eyes);
    if (!night)
        eyes.erase(std::remove_if(eyes.begin(), eyes.end(),
                                  [&](const World::NightEye &e) {
                                      return !(e.slot >= kMarchSlot0 && e.slot < kMarchSlot0 + kMarchSlots &&
                                               bunnies_.wolfAngry(e.slot - kMarchSlot0));
                                  }),
                   eyes.end());
    // (NO EYES ON THE CRAB -- user 2026-11-22: "at night remove the glowing eyes from the crab": its glow sat on its shell,
    //  and a crab's eyes are stalks too small to shine; off the list before the nearest are picked, so its slots go to others)
    eyes.erase(std::remove_if(eyes.begin(), eyes.end(),
                              [&](const World::NightEye &e) {
                                  return e.slot >= kMarchSlot0 && e.slot < kMarchSlot0 + kMarchSlots &&
                                         bunnies_.marchKindAt(e.slot - kMarchSlot0) == kMarchCrab;
                              }),
               eyes.end());
    std::sort(eyes.begin(), eyes.end(), [](const World::NightEye &a, const World::NightEye &b) { return a.d2 < b.d2; });
    if (int(eyes.size()) > kNightEyeAnimals) eyes.resize(size_t(kNightEyeAnimals));
    for (int i = 0; i < kNightEyeAnimals; ++i)
        for (int k = 0; k < 2; ++k) {
            const int slot = kNightEyeSlot0 + 2 * i + k;
            if (i >= int(eyes.size())) {
                world_.publishProp(slot, false, nightEyeModel_[0], 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
                continue;
            }
            const World::NightEye &e = eyes[size_t(i)];
            static const bool kEyeProbe = std::getenv("V2_EYE_PROBE") != nullptr;
            if (kEyeProbe && k == 0 && e.slot >= kMarchSlot0 && e.slot < kMarchSlot0 + kMarchSlots) {
                static std::vector<int> said;
                const int mk = bunnies_.marchKindAt(e.slot - kMarchSlot0);
                if (mk < kMarchKinds && std::find(said.begin(), said.end(), mk) == said.end()) {
                    said.push_back(mk);
                    std::printf("  eyeprobe %s: eyes %.0f%% up its height, %.0f%% back from the nose%c", kMarchSpec[mk].name,
                                double(e.upFrac * 100.0f), double(e.fwdFrac * 100.0f), 10);
                }
            }
            // THE WOLVES' EYES RED ("make the coyotes eyes at night an emmisive red" -- there are no coyotes; the
            // wolves are the grey canids that read as one)
            bool redEye = false;
            if (e.slot >= kMarchSlot0 && e.slot < kMarchSlot0 + kMarchSlots) {
                // ...ONLY A HOSTILE ONE'S (user 2026-12-08: "when hostile, have the eyes of the wolf glow red"): a calm wolf
                // shines green at night as the rest do; one coming for you burns red, day or night
                redEye = bunnies_.wolfAngry(e.slot - kMarchSlot0);
            }
            const float sc = e.size / VOXEL_M;   // (a cube half a voxel across, by the instance's own scale)
            world_.publishProp(slot, true, nightEyeModel_[redEye ? 1 : 0], 1, 1, 1, e.eye[k], Vec3(sc, 0, 0), Vec3(0, sc, 0), Vec3(0, 0, sc),
                               false);
        }
    world_.flushFlyerInstances();
    nightEyesShown_ = true;
}

// -- THE FLAME, NVIDIA FLOW'S (user 2026-12-03: "now there is no orange voxels in the vox file. I want you to create your
// own flame within the middle of the campfire. Use nvidia's libraries like flow, blast, and physx") ---------------------
// world/world_campflame.h burns each placed fire in its own Flow grid; here each readback becomes voxels: every fire its
// OWN flyer model -- its logs (and the steak, when one is on) and the flame Flow holds over them, one mesh, made again at
// each readback (15 a second) and drawn in the campfire's own slot. The model is made from the cooking frame (logs +
// steak) so its colour table holds both; the flame wears the sparks' glowing materials: the hottest the white-hot spark,
// the body the campfire's old flame orange, the cooling tips the red ember. Plain globals (a live reload keeps them)
VoxModel gCampPlainVox, gCampCookVox;          // (loadCampfires: frame 0, plain and with a steak)
int gCampFlameModel[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
bool gCampFlameShown[8] = {};
uint64_t gCampFlameStep = 0;
// THE LOG'S FLIGHT (user 2026-12-07: "if I press left click to pick up a log, have the transition be smooth instead of
// instant" / "same thing for placing"): picked up, it lifts off the pile and flies into the hand, eased, on a little arc,
// turning to the hand's own frame and shrinking to its size -- the hand takes it as it lands; set down, the same flight the
// other way, out of the hand to its place. tickCampfires draws it (kLogFlyMs)
double gLogFlyT0 = -1e9;
int gLogFlyDir = 0;          // 0 none; 1 picked up (the pile -> the hand); 2 set down (the hand -> its place)
int gLogFlyIdx = -1;         // its slot: 1 the first free one (campfires_.size()), 2 the placed log's own
size_t gLogFlyN = 0;         // campfires_.size() as it left -- any change on the way lands it at once
int gLogFlyTool = -1;        // the "campfire" tool (its pose in the hand; 1: given as it lands)
float gLogFlyPile[12] = {};  // 1: where it lay -- centre, right, up, into
int gCampSweep = 1;          // (the unused slots hidden once -- a flight cut short by the next left its copy in mid-air,
                             //  user 2026-12-07: "it also froze in place"; 1 at a reload, for the one stuck then)
int gCampRepubN = 2;                            // (tickCampfires: frames left to publish the logs again after a change)
uint64_t gCampMeshStep[8] = {};               // (the Flow step each fire's flame was last meshed at -- tickCampfires' throttle)
int gCampFlameBox[8][3] = {};                  // (each fire's mesh box, voxels: across, up, along)
float gCampFlameMid[8][4] = {};                // (its burning cells' middle over the box's bottom, m: x, y, z across/up/along; [3] cells)
long long gCampFlameVoxStamp = -1;             // (the frames the models were made from -- remade when campfire.vox is)
// ...AND THE EMBERS IT SPITS, PHYSX'S: a pocket of sap pops and throws a coal out -- a small box in the physics scene, thrown
// up and out, falling, bouncing and rolling on whatever PhysX knows there (held above the ground the player walks); drawn on
// the fire's own 10 cm lattice in its model (a voxel where the body is, while it is in the fire's box), white-hot, then
// orange, then the red of a cooling coal, then out. A few a fire, now and then
struct CampEmber { bool live = false; int h = -1; int fire = 0; double bornMs = 0.0; double lifeMs = 0.0; float p[3] = {}; };
CampEmber gCampEmber[32];
double gCampEmberNextMs[8] = {};
uint32_t gCampEmberRng = 0x2545F491u;
// (each fire's model PER FRAME IT WAS MADE FROM -- [0] the plain logs, [1] with the steak: the voxels' colour entries are
//  that frame's, so the logs drawn from the plain frame into the steak's model came out in the wrong colours -- user
//  2026-12-03, purple, yellow and green logs)
int gCampFlameModelBy[8][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
// THE STEAK OVER THE PILE'S MIDDLE (user 2026-12-07: "center the steak correctly on the 2 logs"): it lies on one of the two
// top logs, so it is drawn shifted half a step (gCampSteakShift voxels, a log's depth and a voxel, halved) toward the other --
// [0] +shift along the log's depth (its model y, the draw's `in`), [1] -shift; the frames, Flow's models and their voxels
int gCampSteakShift = 0;
std::vector<int> gCampCookShift[2];
VoxModel gCampCookVoxS[2];
int gCampFlameModelBy2[8][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};
long long gCampFlameByStamp = -1;
bool gCampTablesSet = false;
double gCampHurtAtMs = -1e9;
double gCampFlameLogMs[8] = {};   // (the last heart the fire took -- see tickCampfires' burn)
// THE BENCH'S CAMPFIRE BURNS TOO (user 2026-12-03: "put the fire into the campfire in the crafting bench"): while the bench
// shows a campfire it asks for its flame each frame (benchCampFlame); tickCampfires adds one more fire to Flow's -- no
// wind, no steak, no embers -- and meshes its logs and flame into a model of its own, which the bench draws in the plain
// one's place
double gBenchCampAskMs = -1e9;
int gBenchCampModel = -1;
int gBenchCampBox[3] = {};
bool gBenchCampShown = false;
long long gBenchCampStamp = -1;
int benchCampFlame(double nowMs, int *sx, int *sy, int *sz) {
    gBenchCampAskMs = nowMs;
    if (!gBenchCampShown || gBenchCampModel < 0) return -1;
    *sx = gBenchCampBox[0], *sy = gBenchCampBox[1], *sz = gBenchCampBox[2];
    return gBenchCampModel;
}

// A FRAME WIDENED TO (nx, ny) across (vox x, y), its voxels centred -- the steak's footprint must fit (campfireCookFrame)
static void campPadXY(VoxModel &f, int nx, int ny) {
    if (nx <= f.sx && ny <= f.sy) return;
    nx = std::max(nx, f.sx), ny = std::max(ny, f.sy);
    std::vector<uint8_t> m(size_t(nx) * size_t(ny) * size_t(f.sz), 0);
    const int ox = (nx - f.sx) / 2, oy = (ny - f.sy) / 2;
    for (int z = 0; z < f.sz; ++z)
        for (int y = 0; y < f.sy; ++y)
            for (int x = 0; x < f.sx; ++x) m[size_t(x + ox + (y + oy) * nx + z * nx * ny)] = f.m[size_t(x + y * f.sx + z * f.sx * f.sy)];
    f.m.swap(m), f.sx = nx, f.sy = ny;
}
int gCampLoadVer = 0;   // (kCampLoadVer: a live reload with a new one reads the campfires' models again -- tickCampfires)

void ForestApp::loadCampfires() {
    std::vector<VoxModel> fr;
    if (!campfireFrames(&fr)) return;
    // THE BOX AS WIDE AS THE STEAK (user 2026-12-07, the steak on the pile "doesnt work": the logs-only log is 9 x 3, the steak
    // wider -- campfireCookFrame refused every frame, so no steak frames and placeSteakOnFire said nothing): every frame padded
    // across to the steak's footprint, centred; the logs' own footprint is read from their voxels (campLogBox / campLogSize)
    {
        VoxModel stk;
        std::string err;
        if (voxLoadRef(opt_.steak + "#raw", &stk, &err) && !fr.empty()) {
            int lo = 1 << 20, hi = -1;   // (the logs' depth, model y)
            const VoxModel &f0 = fr[0];
            for (int z = 0; z < f0.sz; ++z)
                for (int y = 0; y < f0.sy; ++y)
                    for (int x = 0; x < f0.sx; ++x)
                        if (f0.m[size_t(x + y * f0.sx + z * f0.sx * f0.sy)]) lo = std::min(lo, y), hi = std::max(hi, y);
            gCampSteakShift = hi >= lo ? (hi - lo + 2) / 2 : 0;   // (half of a log's depth and a voxel -- 3 deep: 2)
            for (VoxModel &f : fr) campPadXY(f, stk.sx + 2 * gCampSteakShift, stk.sy + 2 * gCampSteakShift);
        }
    }
    // A FIRE WITH NO FLAME DRAWN (Flow's flame since 2026-12-03): every frame made tall enough for a steak laid a voxel over
    // the logs -- the plain fire and the one cooking are one box, so they swap in place
    {
        bool orange = false;
        for (const VoxModel &f : fr)
            for (uint8_t v : f.m)
                if (v && size_t(v) <= f.pal.size() && campfireOrange(f.pal[size_t(v) - 1])) orange = true;
        VoxModel steak;
        std::string err;
        if (!orange && !fr.empty() && voxLoadRef(opt_.steak + "#raw", &steak, &err)) {
            int zLog = -1;
            const VoxModel &f0 = fr[0];
            for (int z = 0; z < f0.sz; ++z)
                for (int i = 0; i < f0.sx * f0.sy; ++i)
                    if (f0.m[size_t(i + z * f0.sx * f0.sy)]) zLog = std::max(zLog, z);
            const int want = zLog + 2 + steak.sz;
            for (VoxModel &f : fr)
                if (f.sz < want) f.m.resize(size_t(f.sx) * size_t(f.sy) * size_t(want), 0), f.sz = want;
        }
    }
    const size_t forcedWas = world_.forcedColour_.size();
    for (size_t f = 0; f < fr.size(); ++f) {
        campfireFlameIsSpark(world_, fr[f]);   // (each frame's flame: one may wear an orange another does not)
        const int m = world_.addFlyerModel(fr[f], "campfire frame " + std::to_string(f), &campSx_, &campSy_, &campSz_, false, 0);
        if (m >= 0) campfireModels_.push_back(m);
        if (f == 0) gCampPlainVox = fr[f];   // (the flame's logs -- see gCampFlameModel)
    }
    // ...and each frame again with a raw steak on it (the same box, so it swaps in place)
    {
        VoxModel steak;
        std::string err;
        if (voxLoadRef(opt_.steak + "#raw", &steak, &err))
            for (size_t f = 0; f < fr.size(); ++f) {
                VoxModel ck;
                int csx = 0, csy = 0, csz = 0;
                if (!campfireCookFrame(fr[f], steak, uint32_t(f) + 1u, &ck)) break;
                for (int z = 0; z < ck.sz; ++z)
                    for (int i = 0; i < ck.sx * ck.sy; ++i)
                        if (ck.m[size_t(i + z * ck.sx * ck.sy)]) gCampCookTopVox = std::max(gCampCookTopVox, z);
                campfireFlameIsSpark(world_, ck);
                const int m = world_.addFlyerModel(ck, "campfire + steak " + std::to_string(f), &csx, &csy, &csz, false, 0);
                if (m < 0 || csx != campSx_ || csy != campSy_ || csz != campSz_) break;
                campfireCookModels_.push_back(m);
                if (f == 0) gCampCookVox = ck;   // (...and with a steak on)
            }
        if (campfireCookModels_.size() != campfireModels_.size()) campfireCookModels_.clear();
        // ...and shifted each way, for the steak on a pile's top (gCampSteakShift)
        for (int sgn = 0; sgn < 2; ++sgn) {
            gCampCookShift[sgn].clear();
            gCampCookVoxS[sgn] = VoxModel{};
            if (gCampSteakShift <= 0 || steak.sx == 0) continue;
            for (size_t f = 0; f < fr.size(); ++f) {
                VoxModel ck;
                int csx = 0, csy = 0, csz = 0;
                if (!campfireCookFrame(fr[f], steak, uint32_t(f) + 1u, &ck, sgn == 0 ? gCampSteakShift : -gCampSteakShift)) break;
                campfireFlameIsSpark(world_, ck);
                const int m = world_.addFlyerModel(ck, "campfire + steak shifted " + std::to_string(f), &csx, &csy, &csz, false, 0);
                if (m < 0 || csx != campSx_ || csy != campSy_ || csz != campSz_) break;
                gCampCookShift[sgn].push_back(m);
                if (f == 0) gCampCookVoxS[sgn] = ck;
            }
            if (gCampCookShift[sgn].size() != campfireModels_.size()) gCampCookShift[sgn].clear(), gCampCookVoxS[sgn] = VoxModel{};
        }
    }
    const size_t sparkN = world_.forcedColour_.size() - forcedWas;
    world_.forcedColour_.resize(forcedWas);
    // THEIR OWN COLOUR TABLES (user 2026-12-07: "when placing a log it turns green now: fix the pallete"): models made in PLAY
    // (campfire.vox read again, kCampLoadVer) have none until this -- their private browns read in another's table, green.
    // As Flow's models and the bridges' tiles do
    if (world_.flyersLoaded()) world_.assignModelTables();
    std::printf("  campfire %zu (+%zu with a steak) flame frames at 24 fps, %d x %d x %d, %zu orange(s) = spark material %u%c",
                campfireModels_.size(), campfireCookModels_.size(), campSx_, campSy_, campSz_, sparkN, unsigned(world_.behaviourMtl(0)), 10);
}

// THE LOG RESTS ON THE HIGHEST GROUND UNDER IT (user 2026-12-07: "when placing down the log, it clips through the ground"):
// it was set at the ground under its middle only, so on stepped ground its ends went into the higher steps. Now the ground
// under the logs' whole footprint (gCampPlainVox's voxels, turned as it is drawn), every half voxel; on flat ground still
// one voxel in (tickCampfires' draw sinks it: no daylight under it), on uneven ground on top of the highest step.
// `g` with the models in it (wideWalkWorld): the rocks are floors too
static float campLogRestY(const WalkWorld &g, const ClipGround &cg, float cx, float cz, int turn) {
    const VoxAsset A = toWorldWhole(gCampPlainVox);
    int lo[2] = {1 << 20, 1 << 20}, hi[2] = {-1, -1};
    for (int y = 0; y < A.sy; ++y)
        for (int z = 0; z < A.sz; ++z)
            for (int x = 0; x < A.sx; ++x)
                if (A.at(x, y, z)) lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x), lo[1] = std::min(lo[1], z), hi[1] = std::max(hi[1], z);
    if (hi[0] < 0) return walkGroundM(g, cx, cz);
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const float c0 = kC[turn & 3], s0 = kS[turn & 3];
    float top = -1e9f, low = 1e9f;
    for (float lx = float(lo[0]) * VOXEL_M; lx <= float(hi[0] + 1) * VOXEL_M + 1e-4f; lx += 0.5f * VOXEL_M)
        for (float lz = float(lo[1]) * VOXEL_M; lz <= float(hi[1] + 1) * VOXEL_M + 1e-4f; lz += 0.5f * VOXEL_M) {
            const float ux = std::min(lx, float(hi[0] + 1) * VOXEL_M - 0.01f) - 0.5f * float(A.sx) * VOXEL_M;
            const float uz = std::min(lz, float(hi[1] + 1) * VOXEL_M - 0.01f) - 0.5f * float(A.sz) * VOXEL_M;
            const float px = cx + ux * c0 - uz * s0, pz = cz + ux * s0 + uz * c0;   // (x r + z in, as drawn)
            float gy = walkGroundM(g, px, pz);
            // ...AND THE ROCKS ON IT (user 2026-12-07, again: "the log is stil clipping in the ground" -- the grey blocks are
            // rock models, not the terrain walkGroundM reads): a ray straight down from 2 m over the terrain, as the
            // swing's -- the top of a rock or a loose stone it meets is the floor there (a tree's wood is not)
            const Swing sw = swingRay(g, Vec3(px, gy + 2.0f, pz), Vec3(0.0f, -1.0f, 0.0f));
            if (sw.hit && sw.kind != Swing::Trunk) gy = std::max(gy, sw.point.y);
            // ...AND THE GROUND AS IT IS DRAWN (2026-12-07, found with a probe: the grey blocks were the drawn ground's own
            // bumps -- level 0's texels up to 2 voxels over the walk's smoother top there): the texel's height, its surface
            if (cg.ok) {
                uint32_t tv = 0;
                if (cg.texel0(std::llround(cg.originX / VOXEL_M) + int64_t(std::floor(px / VOXEL_M)),
                              std::llround(cg.originZ / VOXEL_M) + int64_t(std::floor(pz / VOXEL_M)), &tv) &&
                    ClipGround::texelWater(tv) == 0)
                    gy = std::max(gy, cg.datumY + float(tv & 0xFFFFu) * VOXEL_M);
            }
            top = std::max(top, gy), low = std::min(low, gy);
        }
    return top - low > 0.5f * VOXEL_M ? top + VOXEL_M : top;   // (uneven: lifted out of the draw's one-voxel sink)
}

// THE LOGS' VOXELS' BOX in the model (world-turned: x across, y up, z deep): lo, hi and the model's size, voxels
static bool campLogBox(int lo[3], int hi[3], int sz[3]) {
    const VoxAsset A = toWorldWhole(gCampPlainVox);
    lo[0] = lo[1] = lo[2] = 1 << 20, hi[0] = hi[1] = hi[2] = -1;
    sz[0] = A.sx, sz[1] = A.sy, sz[2] = A.sz;
    for (int y = 0; y < A.sy; ++y)
        for (int z = 0; z < A.sz; ++z)
            for (int x = 0; x < A.sx; ++x)
                if (A.at(x, y, z))
                    lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x), lo[1] = std::min(lo[1], y), hi[1] = std::max(hi[1], y),
                    lo[2] = std::min(lo[2], z), hi[2] = std::max(hi[2], z);
    return hi[0] >= 0;
}

// THE LOGS' FOOTPRINT, across (the model's x) and deep (its z), metres -- gCampPlainVox's voxels, not its padded box
static void campLogSize(float *wLx, float *wLz) {
    const VoxAsset A = toWorldWhole(gCampPlainVox);
    int lo[2] = {1 << 20, 1 << 20}, hi[2] = {-1, -1};
    for (int y = 0; y < A.sy; ++y)
        for (int z = 0; z < A.sz; ++z)
            for (int x = 0; x < A.sx; ++x)
                if (A.at(x, y, z)) lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x), lo[1] = std::min(lo[1], z), hi[1] = std::max(hi[1], z);
    *wLx = hi[0] >= 0 ? float(hi[0] - lo[0] + 1) * VOXEL_M : 0.9f;
    *wLz = hi[0] >= 0 ? float(hi[1] - lo[1] + 1) * VOXEL_M : 0.3f;
}

bool ForestApp::placeCampfire() {
    const int t = held_.selected();
    if (t < 0 || t >= held_.count() || std::string(held_.tool(t).name) != "campfire" || !held_.tool(t).carried) return false;
    if (campfireModels_.empty()) return false;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    Campfire c;
    bool beside = false;
    // ON A LOG ALREADY DOWN: THE NEW ONE BESIDE IT, ONE VOXEL APART (user 2026-12-07: "if I right click on the existing log in
    // the ground, it put the log in hand next to it one voxel apart") -- on the side the crosshair meets its box, turned as it
    // is; the logs' own footprint (gCampPlainVox's voxels, not its padded box) plus one voxel between centres
    if (const int on = campfireUnderCrosshair(8.0f); on >= 0) {
        const Campfire &b = campfires_[size_t(on)];
        const VoxAsset A = toWorldWhole(gCampPlainVox);
        int lo[2] = {1 << 20, 1 << 20}, hi[2] = {-1, -1};
        for (int y = 0; y < A.sy; ++y)
            for (int z = 0; z < A.sz; ++z)
                for (int x = 0; x < A.sx; ++x)
                    if (A.at(x, y, z)) lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x), lo[1] = std::min(lo[1], z), hi[1] = std::max(hi[1], z);
        // THE THIRD LOG ON TOP, A QUARTER TURNED (user 2026-12-07: "then when I place a third log in the pile, have it be placed
        // on top rotated 90 degress"): the log under the crosshair has a partner beside it -- turned the same, on the same
        // ground, a log's width and one voxel over -- so the new one lies across the two, its logs' middle over theirs, on
        // their tops. One on top already: refused
        int L[3], H[3], S[3];
        if (hi[0] >= 0 && campLogBox(L, H, S)) {
            static const float kC2[4] = {1, 0, -1, 0}, kS2[4] = {0, 1, 0, -1};
            const float ux = (0.5f * float(L[0] + H[0] + 1) - 0.5f * float(S[0])) * VOXEL_M;   // (the logs' middle off the box's, local)
            const float uz = (0.5f * float(L[2] + H[2] + 1) - 0.5f * float(S[2])) * VOXEL_M;
            // (CLICKED ON A TOP LOG WITH NO PARTNER BESIDE IT -- user 2026-12-07, "the recentering doesnt work": the fourth was
            //  laid by clicking the THIRD, which the beside rule took -- the pile is asked from the log under it instead)
            int base = on;
            for (int pass = 0; pass < 2; ++pass) {
            const Campfire &bb = campfires_[size_t(base)];
            const bool odd = (bb.turn & 1) != 0;
            const double side = double(float(H[2] - L[2] + 1) * VOXEL_M + VOXEL_M);   // (beside: a log's depth and a voxel)
            int partner = -1;
            for (size_t j = 0; j < campfires_.size() && partner < 0; ++j) {
                if (int(j) == base) continue;
                const Campfire &e = campfires_[j];
                if ((e.turn & 1) != (bb.turn & 1) || std::fabs(e.y - bb.y) > 0.15f) continue;
                const double dl = odd ? e.wz - bb.wz : e.wx - bb.wx, ds = odd ? e.wx - bb.wx : e.wz - bb.wz;
                if (std::fabs(dl) < 0.05 && std::fabs(std::fabs(ds) - side) < 0.05) partner = int(j);
            }
            if (partner < 0 && pass == 0) {   // (no partner: is it up on others? then the pile under it)
                int under = -1;
                for (size_t j = 0; j < campfires_.size() && under < 0; ++j) {
                    const Campfire &e = campfires_[j];
                    if (int(j) != on && e.y < bb.y - 0.1f && std::fabs(e.wx - bb.wx) < 0.6 && std::fabs(e.wz - bb.wz) < 0.6) under = int(j);
                }
                if (under >= 0) {
                    base = under;
                    continue;
                }
            }
            if (partner >= 0) {
                const Campfire &pt = campfires_[size_t(partner)];
                const int nt = (bb.turn + 1) & 3;
                const double pcx = 0.5 * (bb.wx + pt.wx) + double(ux * kC2[bb.turn] - uz * kS2[bb.turn]);
                const double pcz = 0.5 * (bb.wz + pt.wz) + double(ux * kS2[bb.turn] + uz * kC2[bb.turn]);
                c.wx = pcx - double(ux * kC2[nt] - uz * kS2[nt]);
                c.wz = pcz - double(ux * kS2[nt] + uz * kC2[nt]);
                c.turn = nt;
                c.y = std::max(bb.y, pt.y) + float(H[1] + 1 - L[1]) * VOXEL_M;   // (its logs' bottom on their logs' top)
                int topIx = -1;
                for (size_t j = 0; j < campfires_.size() && topIx < 0; ++j) {
                    const Campfire &e = campfires_[j];
                    if (e.y > c.y - 0.05f && std::fabs(e.wx - c.wx) < 0.3 && std::fabs(e.wz - c.wz) < 0.3) topIx = int(j);
                }
                if (topIx < 0) {
                    beside = true;   // (placed: the beside rule below is skipped)
                    std::printf("v2: log laid across the two at world (%.1f, %.1f), on top%c", c.wx, c.wz, 10);
                } else {
                    // THE FOURTH BESIDE THE THIRD (user 2026-12-07: "when I place a fourth, put the 4th log next to it"): on the
                    // same two, turned as the third is, a log's depth and a voxel over -- on the side the crosshair is (the
                    // ray's nearest point to the third's middle), else the other; both taken: the top is full
                    // ...BOTH CENTRED ON THE PILE (user 2026-12-07: "when you put the fourth log on, recenter the 2 logs on top,
                    // move the existing 3rd log over"): the third slides half a step one way, the fourth goes half a step the
                    // other -- the side the crosshair is (the ray's nearest point to the pile's middle). Two up already: full
                    const Campfire tp = campfires_[size_t(topIx)];
                    const double pcx2 = c.wx, pcz2 = c.wz;   // (the top's middle slot -- where the third was laid)
                    int onTop = 0;
                    for (const Campfire &e : campfires_)
                        if (std::fabs(e.y - tp.y) < 0.15f && std::fabs(e.wx - pcx2) < 0.35 && std::fabs(e.wz - pcz2) < 0.35) ++onTop;
                    if (onTop >= 2) {
                        parrotNote_ = "the top of the pile is full";
                        parrotNoteAtMs_ = simMs_;
                        return true;
                    }
                    const bool tOdd = (tp.turn & 1) != 0;   // (its depth along x when a quarter turned, else along z)
                    const Vec3 mc(float(pcx2 - ox), tp.y, float(pcz2 - oz));
                    const Vec3 toC = mc - eye;
                    const float tt = toC.x * dir.x + toC.y * dir.y + toC.z * dir.z;
                    const float dAx = tOdd ? eye.x + dir.x * tt - mc.x : eye.z + dir.z * tt - mc.z;
                    const double sg = dAx >= 0.0f ? 1.0 : -1.0, h = 0.5 * side;
                    // the third over: its place (and its fire, kept by place) moved
                    Campfire &th = campfires_[size_t(topIx)];
                    const bool thLit = campfireLit(th.wx, th.wz);
                    campfireSetLit(th.wx, th.wz, false);
                    th.wx = pcx2 - (tOdd ? sg * h : 0.0), th.wz = pcz2 - (tOdd ? 0.0 : sg * h);
                    if (thLit) campfireSetLit(th.wx, th.wz, true);
                    campFrame_ = -1;
                    c.wx = pcx2 + (tOdd ? sg * h : 0.0), c.wz = pcz2 + (tOdd ? 0.0 : sg * h), c.turn = tp.turn, c.y = tp.y;
                    beside = true;
                    std::printf("v2: log laid beside the top one at world (%.1f, %.1f)%c", c.wx, c.wz, 10);
                }
            }
            break;
            }
        }
        if (!beside && hi[0] >= 0) {
            const float wLx = float(hi[0] - lo[0] + 1) * VOXEL_M, wLz = float(hi[1] - lo[1] + 1) * VOXEL_M;
            const bool odd = (b.turn & 1) != 0;   // (a quarter turned: its across lies along z)
            const float wX = odd ? wLz : wLx, wZ = odd ? wLx : wLz;
            // where the crosshair meets its box (campfireUnderCrosshair's box)
            const float hx = 0.5f * float(std::max(campSx_, campSz_)) * VOXEL_M, hy = 0.5f * float(campSy_) * VOXEL_M;
            const Vec3 mid(float(b.wx - ox), b.y + hy - VOXEL_M, float(b.wz - oz));
            const float blo[3] = {mid.x - hx, mid.y - hy, mid.z - hx}, bhi[3] = {mid.x + hx, mid.y + hy, mid.z + hx};
            const float o[3] = {eye.x, eye.y, eye.z}, d[3] = {dir.x, dir.y, dir.z};
            float t0 = 0.0f;
            for (int a = 0; a < 3; ++a) {
                if (fabsf(d[a]) < 1e-6f) continue;
                float ta = (blo[a] - o[a]) / d[a], tb = (bhi[a] - o[a]) / d[a];
                if (ta > tb) std::swap(ta, tb);
                t0 = std::max(t0, ta);
            }
            const float px = eye.x + dir.x * t0 - mid.x, pz = eye.z + dir.z * t0 - mid.z;
            const bool alongX = fabsf(px) / wX >= fabsf(pz) / wZ;
            c.wx = b.wx + (alongX ? (px >= 0.0f ? 1.0 : -1.0) * double(wX + VOXEL_M) : 0.0);
            c.wz = b.wz + (alongX ? 0.0 : (pz >= 0.0f ? 1.0 : -1.0) * double(wZ + VOXEL_M));
            c.turn = b.turn;
            c.y = campLogRestY(wideWalkWorld(8.0f), clip_, float(c.wx - ox), float(c.wz - oz), c.turn);   // ON the ground there: nothing floats, nothing in
            // (the log clicked lies up on others, and logs under the new spot hold it too: on the same layer, beside it)
            if (b.y > campLogRestY(wideWalkWorld(8.0f), clip_, float(b.wx - ox), float(b.wz - oz), b.turn) + 0.15f)
                for (const Campfire &f : campfires_)
                    if (f.y < b.y - 0.1f && std::fabs(f.wx - c.wx) < 0.6 && std::fabs(f.wz - c.wz) < 0.6) c.y = std::max(c.y, b.y);
            for (const Campfire &e : campfires_)
                if (std::fabs(e.wx - c.wx) < 0.5 * double(wX) && std::fabs(e.wz - c.wz) < 0.5 * double(wZ)) {
                    parrotNote_ = "there is already a log there";
                    parrotNoteAtMs_ = simMs_;
                    return true;
                }
            beside = true;
        }
    }
    if (!beside) {
        const Swing sw = swingRay(wideWalkWorld(8.0f), eye, dir);
        // (ON A ROCK TOO, or a loose stone -- campLogRestY sets it on their tops; not on a tree)
        if (!sw.hit || (sw.kind != Swing::Ground && sw.kind != Swing::Rock && sw.kind != Swing::Loose)) {
            parrotNote_ = "aim at the ground to set the log down";
            parrotNoteAtMs_ = simMs_;
            return true;   // (the click was the campfire's, even refused)
        }
        c.wx = ox + double(sw.point.x);
        c.wz = oz + double(sw.point.z);
        c.turn = int(std::lround(yaw_ / 90.0f)) & 3;              // squared to the way you face
        c.y = campLogRestY(wideWalkWorld(8.0f), clip_, sw.point.x, sw.point.z, c.turn);   // ON the ground: nothing floats, nothing in
    }
    if (int(campfires_.size()) >= kCampfireSlots)
        campfireSetLit(campfires_.front().wx, campfires_.front().wz, false), campfires_.erase(campfires_.begin());   // (the oldest goes out)
    campfires_.push_back(c);
    campfireSetLit(c.wx, c.wz, false);   // (UNLIT -- the flint lights it: kLogCatchOneIn)
    // NO GHOST (user 2026-12-07: "when I placed logs sometimes, the log ghosts/is noisy"): the denoiser's history held the
    // ground where the log now stands and smeared it over the new log for a few frames -- a cut, as the asset deck's new tree
    // (publishDeckTree) and a teleport do
    tracer_.resetHistory();
    // ONE OFF THE PILE (logs stack since 2026-12-07 -- HeldItem::stacks); the last one leaves the hand empty, as before
    const bool last = held_.tool(t).stack <= 1;
    held_.consumeSelected();
    if (last)
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).bare >= 0) held_.select(i);
    campFrame_ = -1;   // (drawn this frame)
    // (...OUT OF THE HAND TO ITS PLACE -- gLogFlyDir 2; one picked up still on its way lands first)
    if (gLogFlyDir == 1 && gLogFlyTool >= 0 && gLogFlyTool < held_.count()) held_.give(gLogFlyTool);
    if (gLogFlyDir) gCampSweep = 1;
    gLogFlyDir = 2, gLogFlyTool = t, gLogFlyT0 = simMs_, gLogFlyIdx = int(campfires_.size()) - 1, gLogFlyN = campfires_.size();
    std::printf("v2: log set down at world (%.1f, %.1f, %.1f), unlit -- strike the flint over it; %zu placed%c", c.wx, double(c.y), c.wz, campfires_.size(), 10);
    std::fflush(stdout);
    return true;
}

// A TORCH SET DOWN (see torches_): where the crosshair meets anything in reach -- the ground's march and the models'
// (swingRay), a cave's rock and a cabin's wood (caveSwing / houseSwing, the tools' own order). A FLOOR there (the walk's
// floor under the point, within 15 cm of it): it stands up on it. Otherwise A WALL: its foot in the face, leaned 30
// degrees back out toward you -- nothing floats.
bool ForestApp::placeTorch() {
    const int t = held_.selected();
    if (t < 0 || t != torchTool_ || !held_.tool(t).carried) return false;
    if (torchPropModels_.empty()) return false;
    const Vec3 dir = forward();
    Swing sw = swingRay(wideWalkWorld(8.0f), pos_, dir);
    {   // (asked as a blow would, with the blow's own record of what it struck put back after)
        const CaveHit ch = caveHit_;
        const HouseHit hh = houseHit_;
        caveSwing(&sw);
        houseSwing(&sw);
        caveHit_ = ch, houseHit_ = hh;
    }
    if (!sw.hit) {
        parrotNote_ = "aim at something closer to set the torch down";
        parrotNoteAtMs_ = simMs_;
        return true;   // (the click was the torch's, even refused)
    }
    PlacedTorch pt;
    Vec3 foot = sw.point;
    const float floorY = player_.groundHeight(walkWorld(), sw.point.x, sw.point.z, sw.point.y + 0.15f);
    if (floorY > -1e8f && std::fabs(floorY - sw.point.y) <= 0.15f) {
        foot.y = floorY;   // ON the floor
    } else {
        float hx = dir.x, hz = dir.z;
        const float hl = std::sqrt(hx * hx + hz * hz);
        if (hl < 1e-3f) {   // (straight up at a ceiling: nothing to lean from -- refused)
            parrotNote_ = "the torch needs a floor or a wall";
            parrotNoteAtMs_ = simMs_;
            return true;
        }
        hx /= hl, hz /= hl;
        constexpr float kLean = 0.5236f;   // 30 degrees off upright, away from the face
        pt.up = Vec3(-hx * std::sin(kLean), std::cos(kLean), -hz * std::sin(kLean));
        foot = sw.point + Vec3(hx, 0.0f, hz) * VOXEL_M;   // (a voxel into the face: held by it)
    }
    pt.wx = (clip_.ok ? clip_.originX : 0.0) + double(foot.x);
    pt.wz = (clip_.ok ? clip_.originZ : 0.0) + double(foot.z);
    pt.y = foot.y;
    // (what holds it: a floor its own height; a wall torch, the walk's ground under its foot now -- a tree, a cave's rock
    //  or a cabin wall is no floor there, so only that ground dug lower lets it go -- settlePlacedTorches)
    {
        const float terrain = walkGroundM(walkWorld(), foot.x, foot.z);
        const bool wall = pt.up.y < 0.99f;
        pt.onGround = wall ? terrain >= foot.y - 0.15f : std::fabs(terrain - foot.y) <= 0.15f;
        pt.held = pt.onGround ? (wall ? terrain : foot.y) : wall ? player_.groundHeight(walkWorld(), foot.x, foot.z) : foot.y;
    }
    if (int(torches_.size()) >= kTorchSlots) torches_.erase(torches_.begin());   // (the oldest goes out)
    torches_.push_back(pt);
    torchPropFrame_ = -1;   // (drawn this frame)
    toolSfx_.uiHover();
    std::printf("v2: torch set down at world (%.1f, %.1f, %.1f)%s -- %zu placed%c", pt.wx, double(pt.y), pt.wz,
                pt.up.y < 0.99f ? " on a wall" : "", torches_.size(), 10);
    std::fflush(stdout);
    return true;
}

// (the placed torch's frame: its stick up its own axis, the bottom row a voxel into what holds it)
static void torchPropAxes(const Vec3 &up, Vec3 *r, Vec3 *in) {
    Vec3 x(1.0f, 0.0f, 0.0f);
    x = x - up * (x.x * up.x + x.y * up.y + x.z * up.z);
    const float l = std::sqrt(x.x * x.x + x.y * x.y + x.z * x.z);
    *r = l > 1e-4f ? x * (1.0f / l) : Vec3(0.0f, 0.0f, 1.0f);
    *in = Vec3(r->y * up.z - r->z * up.y, r->z * up.x - r->x * up.z, r->x * up.y - r->y * up.x);   // r x up
}

// A PLACED TORCH DUG OUT FROM UNDER FALLS (see PlacedTorch): the walk's ground under its foot, asked as it was when the
// torch went down -- a floor torch's floor (the surface at or under its foot), a wall torch's ground (the whole column);
// gone more than 12 cm lower, the torch comes off: upright, falling under kGravity until it meets the surface under it,
// where it stands again. Only round the player (the walk's ground is there; the digging is too).
void ForestApp::settlePlacedTorches() {
    static double lastMs = simMs_;
    const float dt = std::clamp(float((simMs_ - lastMs) / 1000.0), 0.0f, 0.1f);
    lastMs = simMs_;
    if (torches_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    constexpr float kNear = 64.0f, kLet = 0.12f;
    const WalkWorld &w = walkWorld();
    bool moved = false;
    for (size_t i = 0; i < torches_.size();) {
        PlacedTorch &pt = torches_[i];
        const float x = float(pt.wx - ox), z = float(pt.wz - oz);
        if ((x - pos_.x) * (x - pos_.x) + (z - pos_.z) * (z - pos_.z) > kNear * kNear) {
            ++i;
            continue;
        }
        if (!pt.falling) {
            const bool wall = pt.up.y < 0.99f;
            const float s = pt.onGround ? walkGroundM(w, x, z)
                                        : wall ? player_.groundHeight(w, x, z) : player_.groundHeight(w, x, z, pt.y + 0.15f);
            static const bool kLog = std::getenv("V2_TORCH_LOG") != nullptr;   // (a TEST: its footing, every 30th frame)
            static int logN = 0;
            if (kLog && ++logN % 30 == 0)
                std::printf("torch: foot %.2f, held %.2f, under it now %.2f%s%c", double(pt.y), double(pt.held), double(s),
                            pt.onGround ? " (the terrain)" : "", 10);
            if (s > -1e8f && s < (wall ? pt.held : pt.y) - kLet) {
                pt.falling = true, pt.vy = 0.0f, pt.up = Vec3(0.0f, 1.0f, 0.0f);
                std::printf("v2: a placed torch lost its footing at world (%.1f, %.1f, %.1f) -- it falls%c", pt.wx, double(pt.y),
                            pt.wz, 10);
                std::fflush(stdout);
            }
        }
        if (pt.falling) {
            pt.vy -= kGravity * dt;
            pt.y += pt.vy * dt;
            const float f = walkGroundM(w, x, z);   // (the terrain at its own point -- see onGround)
            if (f > -1e8f && pt.y <= f) pt.y = f, pt.vy = 0.0f, pt.falling = false, pt.held = f, pt.onGround = true;
            moved = true;
            if (pt.y < -2000.0f) {   // (nothing under it at all: gone)
                torches_.erase(torches_.begin() + ptrdiff_t(i));
                continue;
            }
        }
        ++i;
    }
    if (moved) torchPropFrame_ = -1;   // (drawn where it is now)
}

// WHICH PLACED TORCH THE CROSSHAIR IS ON (pickUpTorch): the ray against each one's own box -- its frame as
// tickPlacedTorches draws it (torchPropAxes: leaned with it on a wall), a few cm of slack round the thin stick
int ForestApp::torchUnderCrosshair(float reachM) const {
    if (torches_.empty() || torchPropModels_.empty()) return -1;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const float half[3] = {0.5f * float(torchPropSx_) * VOXEL_M + 0.06f, 0.5f * float(torchPropSy_) * VOXEL_M + 0.03f,
                           0.5f * float(torchPropSz_) * VOXEL_M + 0.06f};
    int best = -1;
    float bestT = reachM;
    for (size_t i = 0; i < torches_.size(); ++i) {
        const PlacedTorch &pt = torches_[i];
        Vec3 ax[3];
        torchPropAxes(pt.up, &ax[0], &ax[2]);
        ax[1] = pt.up;
        const Vec3 mid = Vec3(float(pt.wx - ox), pt.y, float(pt.wz - oz)) + pt.up * (0.5f * float(torchPropSy_) * VOXEL_M - VOXEL_M);
        const Vec3 rel = eye - mid;
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            const float o = rel.x * ax[a].x + rel.y * ax[a].y + rel.z * ax[a].z;
            const float d = dir.x * ax[a].x + dir.y * ax[a].y + dir.z * ax[a].z;
            if (fabsf(d) < 1e-6f) {
                if (o < -half[a] || o > half[a]) hit = false;
                continue;
            }
            float ta = (-half[a] - o) / d, tb = (half[a] - o) / d;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT) bestT = t0, best = int(i);
    }
    return best;
}

// LEFT CLICK ON A PLACED TORCH TAKES IT BACK UP (user 2026-10-31: "let me left click on a torch to pick it back up from
// the terrain"): gone from where it stood, and the torch back in the kit if the hand had none
bool ForestApp::pickUpTorch() {
    const int i = torchUnderCrosshair(8.0f);   // (as far as one is set down -- placeTorch's reach)
    if (i < 0) return false;
    torches_.erase(torches_.begin() + i);
    if (torchTool_ >= 0 && torchTool_ < held_.count() && !held_.tool(torchTool_).carried) held_.give(torchTool_);
    torchPropFrame_ = -1;   // (tickPlacedTorches hides the slot it leaves)
    toolSfx_.uiHover();
    std::printf("v2: torch picked up -- %zu placed%c", torches_.size(), 10);
    std::fflush(stdout);
    return true;
}

void ForestApp::tickPlacedTorches() {
    settlePlacedTorches();
    if (torchPropModels_.empty() || (torches_.empty() && torchShown_ == 0)) return;
    const int n = int(torches_.size());
    const int f = int(std::fmod(simMs_ / kTorchFrameMs, double(torchPropModels_.size())));
    if (f == torchPropFrame_ && n == torchShown_) return;   // (nothing new to draw)
    torchPropFrame_ = f;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (int i = 0; i < kTorchSlots; ++i) {
        if (i < n) {
            const PlacedTorch &pt = torches_[size_t(i)];
            Vec3 r, in;
            torchPropAxes(pt.up, &r, &in);
            const Vec3 mid = Vec3(float(pt.wx - ox), pt.y, float(pt.wz - oz)) +
                             pt.up * (0.5f * float(torchPropSy_) * VOXEL_M - VOXEL_M);
            world_.publishProp(kTorchSlot0 + i, true, torchPropModels_[size_t(f)], torchPropSx_, torchPropSy_, torchPropSz_, mid,
                               r, pt.up, in, false);
        } else if (i < torchShown_) {
            world_.publishProp(kTorchSlot0 + i, false, torchPropModels_[0], torchPropSx_, torchPropSy_, torchPropSz_, pos_,
                               Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
    }
    world_.flushFlyerInstances();
    torchShown_ = n;
}

// ...AND EACH A LIGHT, as the placed campfires are (publishCampfireLights): the flame's middle, three voxels down its tip
void ForestApp::publishPlacedTorchLights() {
    // THE STICKS ON FIRE (see EmberLand): the embers that have come down asked after a stick, then each burning one's light,
    // its jumping embers and its smoke -- here, every frame, after the embers' own lights
    {
        float rf = 0.0f;
        for (EmberLand &el : gEmberLand) {
            if (!el.live || simMs_ < el.atMs) continue;
            el.live = false;
            {   // ...ON AN UNLIT LOG (see kLogCatchOneIn): over its square, the logs' half width and a hand more
                const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
                const float half = 0.5f * float(std::max(campSx_, campSz_)) * VOXEL_M + 0.1f;
                int hit = -1;
                for (size_t ci = 0; ci < campfires_.size() && ci < 8 && hit < 0; ++ci) {
                    const Campfire &c = campfires_[ci];
                    if (std::fabs(el.p[0] - float(c.wx - ox)) < half && std::fabs(el.p[2] - float(c.wz - oz)) < half &&
                        std::fabs(el.p[1] - c.y) < 1.0f)
                        hit = int(ci);
                }
                if (hit >= 0) {
                    const Campfire &c = campfires_[size_t(hit)];
                    if (campfireLit(c.wx, c.wz) || simMs_ - gCampRollMs < 250.0) continue;
                    gCampRollMs = simMs_;
                    const bool caught = std::rand() % kLogCatchOneIn == 0;
                    std::printf("v2: a spark came down on the log -- %s%c", caught ? "IT CAUGHT, the fire is lit" : "no catch (1 in 10)", 10);
                    std::fflush(stdout);
                    if (!caught) continue;
                    campfireSetLit(c.wx, c.wz, true);
                    campFrame_ = -1;
                    if (gCatchCue == -2) gCatchCue = toolSfx_.loadCue(opt_.soundDir + "/stick_catch.wav", kCatchCueBase, 2);
                    if (gCatchCue >= 0) toolSfx_.playCue(gCatchCue);
                    unlockAch("fire", "fire");
                    continue;
                }
            }
            Vec3 mid{0, 0, 0};
            float wx = 0.0f, wz = 0.0f;
            if (!trees_.stickNear(Vec3(el.p[0], el.p[1], el.p[2]), 0.12f, &mid, &wx, &wz)) continue;
            bool burning = false;
            for (const StickFire &sf : gStickFire) burning = burning || (sf.live && sf.wx == wx && sf.wz == wz);
            if (burning) continue;
            const bool caught = std::rand() % kStickCatchOneIn == 0;
            std::printf("v2: a spark came down on a stick -- %s%c", caught ? "IT CAUGHT" : "no catch (1 in 10)", 10);
            std::fflush(stdout);
            if (!caught) continue;
            StickFire *slot = &gStickFire[0];
            for (StickFire &sf : gStickFire)
                if (!sf.live) { slot = &sf; break; }
                else if (sf.startMs < slot->startMs) slot = &sf;   // (all four burning: the oldest goes out)
            *slot = StickFire{true, simMs_, simMs_, simMs_ + 400.0, {mid.x, mid.y, mid.z}, wx, wz};
            if (gCatchCue == -2) gCatchCue = toolSfx_.loadCue(opt_.soundDir + "/stick_catch.wav", kCatchCueBase, 2);
            if (gCatchCue >= 0) toolSfx_.playCue(gCatchCue);
        }
        const WalkWorld g = groundWorld();
        const auto rnd = [] { return float(std::rand()) / float(RAND_MAX); };
        for (StickFire &sf : gStickFire) {
            if (!sf.live) continue;
            const double age = simMs_ - sf.startMs;
            if (age >= kStickBurnMs) {   // (burned away)
                sf.live = false;
                const bool gone = trees_.burnStick(world_, sf.wx, sf.wz);
                std::printf("v2: the stick burned out%s%c", gone ? " -- gone" : "", 10);
                std::fflush(stdout);
                continue;
            }
            // up over ~1 s, steady, then dying over the last third
            const float u = float(age / kStickBurnMs);
            const float lv = std::min(1.0f, float(age) / 1000.0f) * (u < 0.66f ? 1.0f : std::max(0.0f, (1.0f - u) / 0.34f));
            const Vec3 at(sf.p[0], sf.p[1] + 0.08f, sf.p[2]);
            if (simMs_ >= sf.nextEmberMs && lv > 0.15f) {   // (an ember jumps off it -- up, and back down beside it)
                sf.nextEmberMs = simMs_ + 90.0 + 160.0 * double(rnd()) / double(std::max(0.3f, lv));
                const Vec3 o(0.12f * (rnd() - 0.5f), 0.0f, 0.12f * (rnd() - 0.5f));
                const Vec3 v(0.5f * (rnd() - 0.5f), 0.5f + 1.1f * rnd() * lv, 0.5f * (rnd() - 0.5f));
                particles_.fallingEmber(at + o, v, [&](float x, float z) { return walkGroundM(g, x, z); }, simMs_);
            }
            if (simMs_ >= sf.nextSmokeMs) {   // (a thread of smoke)
                sf.nextSmokeMs = simMs_ + 220.0 + 200.0 * double(rnd());
                const Vec3 s0 = at + Vec3(0.0f, 0.15f, 0.0f);
                particles_.trail(s0, s0 + Vec3(0.0f, 0.05f, 0.0f), 1, simMs_, 0.25f);
            }
            // its light, flickering
            rf += 1.0f;
            const float fl = 0.80f + 0.12f * std::sin(float(simMs_) * 0.013f + rf) + 0.08f * std::sin(float(simMs_) * 0.031f + 2.0f * rf);
            if (tracer_.bulbs.size() >= size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - 1);
            tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
            tracer_.bulbs.push_back(at + Vec3(0.0f, 0.12f, 0.0f));
            tracer_.bulbGain.push_back(kTorchLightGain * lv * fl);
            if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // (all fire: the ember's colour, as the torches')
                tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
                tracer_.bulbRadius = 0.05f;
                tracer_.bulbPos = tracer_.bulbs.front();
            }
        }
    }
    if (torches_.empty() || torchPropModels_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    struct Near { float d2; Vec3 p; };
    std::vector<Near> lit;
    for (const PlacedTorch &pt : torches_) {
        const Vec3 p = Vec3(float(pt.wx - ox), pt.y, float(pt.wz - oz)) + pt.up * (float(torchPropSy_ - 3) * VOXEL_M);
        const float dx = p.x - pos_.x, dy = p.y - pos_.y, dz = p.z - pos_.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= kCampLightReachM * kCampLightReachM) lit.push_back(Near{d2, p});
    }
    if (lit.empty()) return;
    std::sort(lit.begin(), lit.end(), [](const Near &a, const Near &b) { return a.d2 < b.d2; });
    const size_t want = std::min(lit.size(), size_t(kBulbSlots));
    if (tracer_.bulbs.size() + want > size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - want);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    for (size_t i = 0; i < want; ++i) {
        tracer_.bulbs.push_back(lit[i].p);
        tracer_.bulbGain.push_back(kTorchLightGain);
    }
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // (all fire: the ember's colour -- publishCampfireLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// THE BARRELS (see barrels_): the Desktop barrel.vox's "1" and "2", each its own file
// THE BARREL'S SHADES ON SOLID ENTRIES ONLY (user 2026-12-02, after its texture: "the barrel was very glitchy and noisy"
// + "the barrel still has alot of ghosting when I start and load in the game"): nearestModelColor skips the foliage and
// the lights, not an entry that is SEE-THROUGH (Palette::setAlpha -- a STOCHASTIC pass-through, noise the denoiser
// smears into ghosts), a dielectric (setDielectric) or a translucent one -- and the texture's dark iron and inside shades
// were new colours to snap. Those are moved to the nearest solid entry: grey to a grey, a hue within twice
// kModelHueDeg, else the nearest solid at all
static int gBarrelShadesMoved = 0;
static uint8_t barrelSolidColour(const Palette &pal, const std::array<uint8_t, 4> &c) {
    const auto solid = [&](int e) {
        const MaterialLook &m = pal[uint8_t(e)];
        return m.alpha >= 1.0f && m.ior == 0.0f && m.translucency <= 0.0f && !pal.isFoliage(uint8_t(e)) && !pal.noShare(uint8_t(e));
    };
    const uint8_t id = pal.nearestModelColor(c, 64, /*avoidFoliage=*/true);
    if (!id || solid(id)) return id;
    ++gBarrelShadesMoved;
    const auto toByte = [](float lin) {
        const float s = lin <= 0.0031308f ? lin * 12.92f : 1.055f * powf(lin, 1.0f / 2.4f) - 0.055f;
        return std::clamp(int(s * 255.0f + 0.5f), 0, 255);
    };
    const auto hue = [](int r, int g, int b) {
        const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        if (mx == mn) return 0.0f;
        const float d = float(mx - mn);
        float h = mx == r ? 60.0f * std::fmod(float(g - b) / d, 6.0f) : mx == g ? 60.0f * (float(b - r) / d + 2.0f)
                                                                                  : 60.0f * (float(r - g) / d + 4.0f);
        return h < 0.0f ? h + 360.0f : h;
    };
    const int cr = c[0], cg = c[1], cb = c[2];
    const bool cGrey = std::max(cr, std::max(cg, cb)) - std::min(cr, std::min(cg, cb)) < kModelGreyDelta;
    const float cH = hue(cr, cg, cb);
    int best = INT_MAX, bestAny = INT_MAX;
    uint8_t hit = 0, hitAny = 0;
    for (int e = mat::TREE_BASE; e < pal.used(); ++e) {
        if (!solid(e)) continue;
        const Vec3 a = pal[uint8_t(e)].albedo;
        const int r = toByte(a.x), g = toByte(a.y), b = toByte(a.z);
        const int d = (r - cr) * (r - cr) + (g - cg) * (g - cg) + (b - cb) * (b - cb);
        if (d < bestAny) bestAny = d, hitAny = uint8_t(e);
        const bool grey = std::max(r, std::max(g, b)) - std::min(r, std::min(g, b)) < kModelGreyDelta;
        if (grey != cGrey) continue;
        if (!cGrey) {
            float dh = std::fabs(hue(r, g, b) - cH);
            if (dh > 180.0f) dh = 360.0f - dh;
            if (dh > 2.0f * kModelHueDeg) continue;
        }
        if (d < best) best = d, hit = uint8_t(e);
    }
    return hit ? hit : hitAny;
}

void ForestApp::loadBarrels() {
    // (THE PLAYERS' BUILD TOO since 2026-11-02 -- user: "update player.bat to have all the newest changes": [B] places them,
    //  left click stores, right click opens the storage; only the [1] / [2] quick keys stay the developer's)
    for (int k = 0; k < 2; ++k) {
        const std::string file = "game/assets/decoration/barrel_" + std::to_string(k + 1) + ".vox";
        VoxModel mo;
        std::string err;
        if (!voxLoad(v2::asset(file), &mo, &err)) {
            std::printf("  barrels: %s did not load (%s) -- [%d] places nothing%c", file.c_str(), err.c_str(), k + 1, 10);
            continue;
        }
        // ITS SHADES MERGED (user 2026-11-02: "theres a pink voxel on the barrel. fix it"): barrel 1 is 371 voxels in 173
        // colours a point or two apart, and with the world's palette FULL the ones its own table could not take were
        // drawn as the nearest entry the wood owns -- a pink. Each channel to the nearest 6 (no shade moves more than
        // 3 of 255): 36 colours for barrel 1, 14 for barrel 2
        for (auto &c : mo.pal)
            for (int ch = 0; ch < 3; ++ch) c[size_t(ch)] = uint8_t(std::min(255, (int(c[size_t(ch)]) + 3) / 6 * 6));
        // (its voxels KEPT: [B]'s hologram is drawn from them -- updateBarrelHolo)
        // ...ITS SHADES ON THE WORLD'S OWN WOOD (user 2026-11-02, "there still a pink voxel on the barrel"): every colour
        // was refused by the full palette and minted into the barrel's PRIVATE table (--pal-probe barrel: ids 251 down),
        // and a voxel drawn off the world's table at one of those ids wore that entry -- (233,110,173) at 251,
        // (244,242,250) at 224: the pink. (A tolerance does nothing here: World::exactModels.) So each colour is FORCED
        // onto the nearest brown or grey the world already holds -- foliage and lights skipped (nearestModelColor) -- for
        // this model only: no private id is left to be misread
        const size_t forcedWas = world_.forcedColour_.size();
        {
            bool used[256] = {};
            for (uint8_t v : mo.m) used[v] = true;
            for (int e = 1; e <= 255; ++e) {
                if (!used[e]) continue;
                const auto &c = mo.pal[size_t(e) - 1];
                if (const uint8_t id = barrelSolidColour(world_.palette, c))   // (solid entries only -- barrelSolidColour)
                    world_.forceModelColour(c[0], c[1], c[2], id);
            }
        }
        barrelModel_[k] = world_.addFlyerModel(mo, "barrel " + std::to_string(k + 1), &barrelSx_[k], &barrelSy_[k],
                                               &barrelSz_[k], /*keepVoxels=*/true, 0);
        world_.forcedColour_.resize(forcedWas);
        std::printf("  barrels: barrel %d on [%d], %d x %d x %d%c", k + 1, k + 1, barrelSx_[k], barrelSy_[k], barrelSz_[k], 10);
    }
    std::printf("  barrels: %d shade(s) kept off see-through entries (barrelSolidColour)%c", gBarrelShadesMoved, 10);
    loadPlacedBarrels();   // (and the ones you set down last time -- saveBarrels)
}

// (a stored item by its NAME in the file -- kCraftables, below; spaces as '_' -- so a reordered list loses nothing)
static std::string craftableKey(int c);
static int craftableFromKey(const std::string &key);

// THE BARRELS' FILE (see saveBarrels): the developer's, and the players' build's its own (since 2026-11-02) -- the two never
// meet, as lastPosFile's
static std::string barrelsFile(bool player) {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + (player ? "\\voxelbit-barrels.txt" : "\\voxelbit-barrels-dev.txt") : std::string();
}

void ForestApp::saveBarrels() const {
    const std::string path = barrelsFile(opt_.playerSaves);
    if (path.empty()) return;
    std::string keep;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {   // every other map's barrels
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            char name[128] = {};
            if (std::sscanf(line, "%127s", name) == 1 && place().name != name) keep += line;
        }
        std::fclose(f);
    }
    for (const PlacedBarrel &b : barrels_) {
        char line[200];
        // (name, world x z, foot y, the datum it is over, its turn, which barrel, on the terrain)
        std::snprintf(line, sizeof line, "%s %.2f %.2f %.2f %.3f %.4f %d %d", place().name.c_str(), b.wx, b.wz, double(b.y),
                      clip_.ok ? double(clip_.demTiles().datum) : kLegacyTahoeDatumAsl, double(b.yaw), b.kind, b.onGround ? 1 : 0);
        keep += line;
        for (const auto &it : b.items)   // (then what it holds: name=count)
            if (it.second > 0) keep += " " + craftableKey(it.first) + "=" + std::to_string(it.second);
        keep += "\n";
    }
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs(keep.c_str(), f);
        std::fclose(f);
    }
}

void ForestApp::loadPlacedBarrels() {
    const std::string path = barrelsFile(opt_.playerSaves);
    FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        char name[128] = {};
        PlacedBarrel b;
        double datum = kLegacyTahoeDatumAsl;
        int on = 1, used = 0;
        if (std::sscanf(line, "%127s %lf %lf %f %lf %f %d %d%n", name, &b.wx, &b.wz, &b.y, &datum, &b.yaw, &b.kind, &on, &used) < 7)
            continue;
        if (used > 0) {   // (what it holds: name=count, after the eight)
            char tok[96];
            int n = 0;
            for (const char *p = line + used; std::sscanf(p, "%95s%n", tok, &n) == 1; p += n) {
                const char *eq = std::strrchr(tok, '=');
                if (!eq) continue;
                const int c = craftableFromKey(std::string(tok, size_t(eq - tok)));
                const int k = std::atoi(eq + 1);
                if (c >= 0 && k > 0) b.items.push_back({c, k});
            }
        }
        if (place().name != name || b.kind < 0 || b.kind > 1 || barrelModel_[b.kind] < 0) continue;
        b.onGround = on != 0;
        if (clip_.ok) b.y += float(datum - double(clip_.demTiles().datum));   // (a map rebuilt on another datum: the same place)
        if (int(barrels_.size()) < kBarrelSlots - 1) barrels_.push_back(b);
    }
    std::fclose(f);
    if (!barrels_.empty()) {
        barrelDirty_ = true;
        std::printf("  barrels: %zu standing where you left them (%s)%c", barrels_.size(), path.c_str(), 10);
    }
}

// (its footing: the walk's terrain at its middle and round the rim of its footprint, the lowest -- no side hangs)
float ForestApp::barrelFootY(const WalkWorld &w, int kind, float x, float z) const {
    const float r = 0.4f * float(std::max(barrelSx_[kind], barrelSz_[kind])) * VOXEL_M;
    float y = walkGroundM(w, x, z);
    for (int a = 0; a < 8; ++a) {
        const float t = float(a) * 0.7853982f;
        y = std::min(y, walkGroundM(w, x + r * std::cos(t), z + r * std::sin(t)));
    }
    return y;
}

// WHERE A BARREL WOULD GO where the crosshair meets something in reach (placeTorch's ray) -- [1] / [2] set it there,
// [B]'s hologram stands there. A floor there: on it. A wall: on the floor at its foot, pulled back out of the face by
// the barrel's own half-width. False (and `why`) when there is no spot.
bool ForestApp::barrelSpot(int kind, PlacedBarrel *b, const char **why) {
    const Vec3 dir = forward();
    Swing sw = swingRay(wideWalkWorld(8.0f), pos_, dir);
    {
        const CaveHit ch = caveHit_;
        const HouseHit hh = houseHit_;
        caveSwing(&sw);
        houseSwing(&sw);
        caveHit_ = ch, houseHit_ = hh;
    }
    if (!sw.hit) {
        *why = "nothing in reach";
        return false;
    }
    const WalkWorld w = walkWorld();
    Vec3 foot = sw.point;
    float hx = dir.x, hz = dir.z;
    const float hl = std::sqrt(hx * hx + hz * hz);
    if (hl > 1e-3f) hx /= hl, hz /= hl;
    else hx = 0.0f, hz = 1.0f;
    float floorY = player_.groundHeight(w, foot.x, foot.z, foot.y + 0.15f);
    if (!(floorY > -1e8f && std::fabs(floorY - foot.y) <= 0.15f)) {   // a wall: back out of it, onto its floor
        const float back = 0.5f * float(std::max(barrelSx_[kind], barrelSz_[kind])) * VOXEL_M + 0.05f;
        foot.x -= hx * back, foot.z -= hz * back;
        floorY = player_.groundHeight(w, foot.x, foot.z, foot.y + 0.15f);
        if (floorY < -1e8f) {
            *why = "no floor";
            return false;
        }
    }
    *b = PlacedBarrel{};
    b->kind = kind;
    b->onGround = std::fabs(walkGroundM(w, foot.x, foot.z) - floorY) <= 0.15f;
    // ON THE GRID (user 2026-11-02: "make sure that the barrel, when placed, aligned with the grid. the voxels need to line
    // up"): a quarter turn, never between -- its +x side the one nearest to facing you -- and its corner on a 10 cm line,
    // as houseCornerAt puts a house's (the local origin is on the grid), its foot on a whole voxel
    const int q = int(std::lround(std::atan2(-hx, -hz) / 1.5707963f)) & 3;
    b->yaw = float(q) * 1.5707963f;
    const float ex = float(q & 1 ? barrelSx_[kind] : barrelSz_[kind]) * VOXEL_M,   // (barrelAxes: yaw 0 lays +x along +z)
                ez = float(q & 1 ? barrelSz_[kind] : barrelSx_[kind]) * VOXEL_M;
    foot.x = std::floor((foot.x - 0.5f * ex) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ex;
    foot.z = std::floor((foot.z - 0.5f * ez) / VOXEL_M + 0.5f) * VOXEL_M + 0.5f * ez;
    b->y = std::round((b->onGround ? barrelFootY(w, kind, foot.x, foot.z) : floorY) / VOXEL_M) * VOXEL_M;
    b->wx = (clip_.ok ? clip_.originX : 0.0) + double(foot.x);
    b->wz = (clip_.ok ? clip_.originZ : 0.0) + double(foot.z);
    return true;
}

// [1] / [2] / [B]'s Enter: A BARREL SET DOWN at barrelSpot
bool ForestApp::placeBarrel(int kind) {
    if (kind < 0 || kind > 1 || barrelModel_[kind] < 0) return false;
    PlacedBarrel b;
    const char *why = "";
    if (!barrelSpot(kind, &b, &why)) {
        parrotNote_ = std::strcmp(why, "no floor") == 0 ? "the barrel needs a floor" : "aim at the ground closer to set the barrel down";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: barrel %d refused -- %s%c", kind + 1, why, 10);
        return true;
    }
    if (int(barrels_.size()) >= kBarrelSlots - 1) closeBarrel(), barrels_.erase(barrels_.begin());   // (the oldest goes)
    // (a new barrel holds a flint and steel and an apple -- user 2026-12-08, see tickBarrels)
    for (const char *key : {"flint_and_steel", "apple"})
        if (const int c = craftableFromKey(key); c >= 0) b.items.push_back({c, 1});
    barrels_.push_back(b);
    barrelDirty_ = true;
    saveBarrels();
    toolSfx_.uiHover();
    std::printf("v2: barrel %d set down at world (%.1f, %.1f, %.1f)%s -- %zu placed%c", kind + 1, b.wx, double(b.y), b.wz,
                b.onGround ? "" : " (not on the terrain)", barrels_.size(), 10);
    std::fflush(stdout);
    return true;
}

// (a placed barrel's frame: its +x along `r`, upright, `in` = r x up -- torchPropAxes' order)
static void barrelAxes(float yaw, Vec3 *r, Vec3 *in) {
    *r = Vec3(std::sin(yaw), 0.0f, std::cos(yaw));
    *in = Vec3(-r->z, 0.0f, r->x);   // r x (0, 1, 0)
}

// [B]'S HOLOGRAM IS THE BARREL (see buildBarrel_): its voxels, standing at barrelSpot -- the very spot, turn and foot
// Enter will set it down at. Hidden while there is no spot (nothing in reach, no floor).
void ForestApp::updateBarrelHolo() {
    const int k = std::clamp(buildBarrel_, 0, 1);
    PlacedBarrel b;
    const char *why = "";
    if (barrelModel_[k] < 0 || !barrelSpot(k, &b, &why)) {
        tracer_.setBuildHolo(false, nullptr);
        return;
    }
    if (buildBarrelSent_ != k) {
        // (the kept voxels are the file's palette entries -- mapped to the ids the model is drawn with, as the house's)
        std::vector<uint8_t> ids = world_.flyerVoxels(barrelModel_[k]);
        uint8_t map[256];
        for (int e = 0; e < 256; ++e) map[e] = e ? world_.flyerId(barrelModel_[k], e) : uint8_t(0);
        for (uint8_t &m : ids) m = map[m];
        tracer_.setBuildModel(barrelSx_[k], barrelSy_[k], barrelSz_[k], ids, world_.flyerMatBase(barrelModel_[k]));
        buildBarrelSent_ = k;
        buildModelSent_ = false;   // (a house's, should one be shown again, is sent again)
    }
    // world -> its voxels: the frame tickBarrels draws it in (its middle a voxel sunk), turned a quarter at a time
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    Vec3 r, in;
    barrelAxes(b.yaw, &r, &in);
    const Vec3 mid(float(b.wx - ox), b.y + 0.5f * float(barrelSy_[k]) * VOXEL_M - VOXEL_M, float(b.wz - oz));
    const Vec3 c(mid.x - 0.5f * VOXEL_M * (float(barrelSx_[k]) * r.x + float(barrelSz_[k]) * in.x),
                 mid.y - 0.5f * VOXEL_M * float(barrelSy_[k]),
                 mid.z - 0.5f * VOXEL_M * (float(barrelSx_[k]) * r.z + float(barrelSz_[k]) * in.z));
    const float s = 1.0f / VOXEL_M;
    const float rows[12] = {r.x * s, 0.0f, r.z * s, -(c.x * r.x + c.z * r.z) * s,
                            0.0f, s, 0.0f, -c.y * s,
                            in.x * s, 0.0f, in.z * s, -(c.x * in.x + c.z * in.z) * s};
    tracer_.setBuildHolo(true, rows);
}

int ForestApp::barrelUnderCrosshair(float reachM) const {
    if (barrels_.empty()) return -1;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    int best = -1;
    float bestT = reachM;
    for (size_t i = 0; i < barrels_.size(); ++i) {
        const PlacedBarrel &b = barrels_[i];
        const int k = b.kind;
        const float half[3] = {0.5f * float(barrelSx_[k]) * VOXEL_M + 0.04f, 0.5f * float(barrelSy_[k]) * VOXEL_M + 0.04f,
                               0.5f * float(barrelSz_[k]) * VOXEL_M + 0.04f};
        Vec3 ax[3];
        barrelAxes(b.yaw, &ax[0], &ax[2]);
        ax[1] = Vec3(0.0f, 1.0f, 0.0f);
        const Vec3 mid(float(b.wx - ox), b.y + 0.5f * float(barrelSy_[k]) * VOXEL_M - VOXEL_M, float(b.wz - oz));
        const Vec3 rel = eye - mid;
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            const float o = rel.x * ax[a].x + rel.y * ax[a].y + rel.z * ax[a].z;
            const float d = dir.x * ax[a].x + dir.y * ax[a].y + dir.z * ax[a].z;
            if (fabsf(d) < 1e-6f) {
                if (o < -half[a] || o > half[a]) hit = false;
                continue;
            }
            float ta = (-half[a] - o) / d, tb = (half[a] - o) / d;
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT) bestT = t0, best = int(i);
    }
    return best;
}

// LEFT CLICK ON A PLACED BARREL STORES WHAT THE HAND HOLDS, and only that (user 2026-11-02: "left click is only for
// storing items" -- its storage is the right click's, openBarrel). True: the click was the barrel's (no swing goes
// through it into whatever stands behind), an empty hand too
// (the barrel a thing from the hand is going into, its lid off for it -- tickBarrels' lid; held off till gBarrelStoreLidMs
//  after it lands)
static int gBarrelStoreTo = -1;
static double gBarrelStoreLidMs = -1e9;
bool ForestApp::clickBarrel() {
    const int i = barrelUnderCrosshair(8.0f);   // (placeBarrel's reach)
    if (i < 0) return false;
    if (barrelFlyItem_ >= 0) return true;   // (one already on its way in)
    // WHAT THE HAND HOLDS GOES IN (see PlacedBarrel::items) -- a showcase item (craftShow_: the inventory's own things),
    // the whole pile; it flies there from the hand and the barrel shakes as it lands -- the storage does NOT open (user
    // 2026-11-02: "if an item is being transported dont open up the storage window")
    // (...WITH ITS STORAGE UP TOO -- user 2026-12-02: "left click the barrel to put an item in it": the hand shows the
    //  menu's hand then, so what it held before is craftPrevTool_ -- setCraftOpen gives that back as the storage goes)
    const bool storageUp = craftOpen_ && barrelOpen_ >= 0;
    const int t = storageUp ? craftPrevTool_ : held_.ready() ? held_.selected() : -1;
    int c = -1;
    if (t >= 0 && held_.tool(t).carried && held_.tool(t).bare < 0 && !menuHandTool(t))
        for (int k = 0; k < int(craftShow_.size()); ++k)
            if (craftShow_[size_t(k)].tool == t && craftShow_[size_t(k)].model >= 0) c = k;
    if (c < 0) return true;   // (nothing to store: the click is spent on the barrel all the same)
    // TEN AT MOST IN A BARREL (user 2026-12-02: "have the barrel max count be 10"): everything in it together; a pile that
    // will not all fit puts in what does and the rest stays in the hand; a full one refuses
    constexpr int kBarrelMax = 10;
    int inIt = 0;
    for (const auto &it : barrels_[size_t(i)].items) inIt += std::max(0, it.second);
    const int room = kBarrelMax - inIt;
    if (room <= 0) {
        toolSfx_.craftDenied();
        std::printf("v2: barrel %d is full (%d)%c", barrels_[size_t(i)].kind + 1, kBarrelMax, 10);
        std::fflush(stdout);
        return true;
    }
    // ONE OF A KIND STAYS ONE (user 2026-12-03: "dont let flint and steel be able to be stackable"): a barrel's items merge
    // by kind (the landing adds the count), so a second flint and steel -- made again after the first went in -- became
    // "2" there, and taking them out gave one back (give() holds a tool to one) and lost the other. A tool that does not
    // stack (HeldItem::stacks: everything but food, wheat, seeds, sticks and saplings) is refused by a barrel that has one
    if (!held_.stacks(t))
        for (const auto &it : barrels_[size_t(i)].items)
            if (it.first == c && it.second > 0) {
                toolSfx_.craftDenied();
                std::printf("v2: barrel %d already holds a %s -- one of a kind%c", barrels_[size_t(i)].kind + 1, held_.tool(t).name, 10);
                std::fflush(stdout);
                return true;
            }
    const int pile = held_.stacks(t) ? std::max(1, held_.tool(t).stack) : 1;
    barrelFlyItem_ = c, barrelFlyTo_ = i, barrelFlyT0_ = simMs_;
    barrelFlyCount_ = std::min(pile, room);
    barrelFlyFrom_ = player_.eyePosition() + forward() * 0.9f + camRight() * 0.45f - camUp() * 0.5f;   // (the hand)
    // (THE BARREL OPENS FOR IT -- its lid off and its squash, as the storage's opening: see tickBarrels' lid)
    gBarrelStoreTo = i, gBarrelStoreLidMs = -1e9;
    if (!(storageUp && barrelOpen_ == i)) barrels_[size_t(i)].shakeMs = simMs_, barrelDirty_ = true;
    if (barrelFlyCount_ < pile) {
        for (int q = 0; q < barrelFlyCount_; ++q) held_.consume(t);   // (part of the pile: the rest stays in the hand)
    } else {
        held_.stow(t);
        for (int b = 0; b < held_.count(); ++b)   // (the bare hand in its place)
            if (held_.tool(b).bare >= 0) {
                held_.give(b);
                if (storageUp) craftPrevTool_ = b;   // (the menu's hand stays up; the bare one comes back as it goes)
                else held_.select(b);
                break;
            }
    }
    toolSfx_.uiHover();
    std::printf("v2: %d x %s into barrel %d%c", barrelFlyCount_, held_.tool(t).name, barrels_[size_t(i)].kind + 1, 10);
    std::fflush(stdout);
    return true;
}

// (the barrel's storage let the mouse go -- tickBarrels; plain, not guarded: a live reload starts it over at false)
static bool gBarrelFreedCursor = false;

// THE BARREL'S MOTION, 2026-12-02 (user: "when right clicking to close the barrel, have the voxel do the animation downwards"
// + "create a barel opening animation at the top of the barrel" + "change the animation of the barrel. have it do a squash
// and stretch animation... when opening and clsoing"). File statics, not members: the game takes them live.
//   - THE CLOSE: app_input's right click over the storage asks for it by setting barrelOpenAtMs_ to -2e9 (kBarrelCloseAsk:
//     below -1.5e9, where "up" is -1e9 -- a sentinel in the member there is, no new one); tickCraft then runs the things back
//     down into the barrel over kBarrelCloseMs (gBarrelCloseT0) and only then closes it, the barrel squashing as they land
//   - THE LID: the barrel's top layer of voxels lifts off its far edge (from the player) and swings open while the storage is
//     up, and shuts as the things go back in (gLid*; the barrel drawn without its top meanwhile -- gLidBodyModel)
//   - THE SQUASH AND STRETCH: in place of the shake, on opening and on closing (and as a stored thing lands in it):
//     squashed flat and wide, then stretched up, a sprung wobble dying away over kBarrelSquashMs, its foot on the ground
constexpr double kBarrelCloseAsk = -2e9;
constexpr double kBarrelCloseMs = 320.0;
constexpr double kBarrelSquashMs = 460.0;
static double gBarrelCloseT0 = -1.0;   // (the things going back down since; -1: not closing)
// THE BLUEPRINT'S BUILD OVER A BARREL (user 2026-12-02: "when the player open and closess the barrel, instead of the current
// animation, play the blue print animations for the items, one voxel at a time building it"): the bench's build
// (app_mapedit.cpp, gToolVoxX / kPickStep / kPickFly) -- each voxel of the item a 1-voxel model of its colour, flown one
// after another up out of the barrel's mouth to its place, the bottom first, eased, on a little arc; all home, the whole
// item takes over. The close is the same played backwards, a little quicker, and the barrel shuts once the last is in.
// gBarrelBuildTau: seconds into the build. The flying voxels borrow the bench's 400 flight slots from their BOTTOM end
// (the bench counts down from the top, and no bench tool has more than 29 voxels)
struct BarrelVox {
    int x = 0, y = 0, z = 0;   // (FILE axes: z up)
    int model = -1;
};
static std::vector<std::vector<BarrelVox>> gBarrelVox;   // (each craftable's, made the first time it shows over a barrel)
static std::vector<char> gBarrelVoxTried;
static float gBarrelBuildTau = 1e3f;
static int gBarrelVoxShown = 0;
static double gBarrelCloseMs = kBarrelCloseMs;   // (this close's length: as long as the taking apart takes)
constexpr int kBarrelVoxSlot0 = kEditSlot0 + kEditSlots - 3 * 8 - 400;   // (app_mapedit's 3 x kBenchMax, kPickVoxSlots)
constexpr int kBarrelVoxMax = 360;
constexpr float kBarrelVoxFly = 0.38f, kBarrelTakeK = 1.5f;
static float barrelVoxStep(size_t n) { return std::min(0.06f, n > 1 ? 1.1f / float(n - 1) : 0.06f); }   // (the bench's, or quicker: ~1.5 s at most)
static float barrelBuildLen(size_t n) { return float(n > 0 ? n - 1 : 0) * barrelVoxStep(n) + kBarrelVoxFly; }
// AN ITEM BUILDING ITSELF OUT OF A BARREL POPS LIKE A BUBBLE (user 2026-12-08: "add the bubble sounds to earth.bat when
// something gets built from the barrel or the crafting table"): each voxel home (voxel k lands kBarrelVoxFly after it leaves
// at k x barrelVoxStep) counts as a chunk taken -- chunkBubble (platform/app_frame.cpp) plays them, one each 45 ms at most.
// Only while it builds (not the taking apart as it closes), never a jump. Called once from tickCraft (blink: no new local types)
extern int gChunksTaken;
static void barrelBuildPops(bool building, float tau, size_t n) {
    static int landedWas = 0;
    // (as each voxel LEAVES the mouth, not as it lands -- user 2026-12-08: "can you play the bubble sound earlier, right when it
    //  starts building": the first pop at once; landing was kBarrelVoxFly = 0.38 s later)
    const int landed = !building || n == 0 || tau <= 0.0f ? 0 : std::min(int(n), int(tau / barrelVoxStep(n)) + 1);
    if (building && landed > landedWas && landed - landedWas <= 12) gChunksTaken += landed - landedWas;
    landedWas = landed;
}
static int gLidBarrel = -1;            // (the barrel whose lid is off, or on its way)
static float gLidT = 0.0f;             // (0 shut .. 1 open)
static int gLidShownSlot = -1;         // (the prop slot the lid was drawn in last)
static int gLidModel[2] = {-2, -2}, gLidBodyModel[2] = {-2, -2};   // (-2: not built yet, -1: could not be)
static int gLidDim[2][3] = {}, gLidBodyDim[2][3] = {};             // (flyer x, up, z)
// THE HINGE TURNS ROUND SMOOTHLY (user 2026-12-02: "when the barrel lid swivels when the player moves, have it do it smoothly,
// not instantly"): the side it hinges on is still the one furthest from you, but its direction (an angle about up) eases to
// that side -- ~0.15 s -- instead of jumping a quarter turn as you walk past a corner. From that side when a lid comes off
static float gLidHingeAng = 0.0f;
static int gLidHingeFor = -1;   // (the barrel the angle is for; -1: take the side as it is)
// THE BARREL HOPS WHEN YOU LOOK AT IT (user 2026-12-02: "instead of the wire outline, have the object "bounce" in place"):
// the crosshair coming onto a barrel (the right click's 8 m) starts one hop -- up kBarrelHopM and back over kBarrelHopMs,
// stretched a little on the way up, squashed a little as it lands; looking off and on again hops it again
constexpr double kBarrelHopMs = 320.0;
constexpr float kBarrelHopM = 0.08f;
static int gBarrelHover = -1;          // (the barrel under the crosshair last frame)
static int gBarrelHop = -1;            // (the barrel hopping)
static double gBarrelHopT0 = -1e9;
// ...ONCE PER LOOK (user 2026-12-02: "when I first loaded in the world, the barrel was very glitchy and noisy"): the breath's
// sway and the 3 m edge flicked the crosshair off and on it frame to frame, every flick a new hop -- the barrel jittering and
// redrawn every frame (the noise). Now it hops again only after the crosshair has been off it kBarrelRehopMs, and its reach
// lets go a little further out than it takes hold (kBarrelReachOn / Off)
// (450 -> 120 ms -- user 2026-12-02: "theres seems to be a time delay, where if I hover on the barrel too soon, it wont play the
//  bounce animation": a frame or two of flicker is still ignored, a look away and back hops it; one still in the air is not
//  started over -- tickBarrels)
constexpr double kBarrelRehopMs = 120.0;
constexpr float kBarrelReachOn = 3.0f, kBarrelReachOff = 3.4f;
static int gBarrelLatch = -1;          // (the barrel last under the crosshair...)
static double gBarrelLatchMs = -1e9;   // (...and when it last was)

void yPanelSound(ToolSounds &t, const std::string &dir, int k);   // (ui/app_gui.cpp: the panels' 8-bit cues)

// RIGHT CLICK ON A PLACED BARREL: IT SHAKES, AND ITS STORAGE COMES UP (see barrelOpen_) -- not while something is on its
// way into it
bool ForestApp::openBarrel() {
    const int i = barrelUnderCrosshair(8.0f);
    if (i < 0) return false;
    if (barrelFlyItem_ >= 0) return true;
    // (WHATEVER THE HAND HOLDS -- user 2026-12-02: "when I left click on the barrel, the item goes in, this is correct. when I
    //  right click on the barrel, it opens up, no matter if I have an item in hand or not": the right click with a storable
    //  thing in hand stored it, from earlier the same day; storing is the left click's alone now -- clickBarrel)
    barrels_[size_t(i)].shakeMs = simMs_;
    barrelOpen_ = i;
    barrelOpenAtMs_ = simMs_ + kBarrelShakeMs;
    barrelDirty_ = true;
    // (THE ESC MENU'S OPEN CUE -- user 2026-12-05: "using the same sound when opening up the esc menu in voxelbit, use that
    //  same sound when opening up the barrel": ui_open.wav, yPanelSound 0, as setCapPanelOpen plays it -- in place of the knock)
    yPanelSound(toolSfx_, opt_.soundDir, 0);
    std::printf("v2: barrel %d opened%c", barrels_[size_t(i)].kind + 1, 10);
    std::fflush(stdout);
    return true;
}

void ForestApp::closeBarrel() {
    const bool was = barrelOpen_ >= 0;
    barrelOpen_ = -1;
    barrelOpenAtMs_ = -1e9;
    gBarrelCloseT0 = -1.0;   // (no close under way -- tickCraft's)
    if (was && craftOpen_) setCraftOpen(false);
}

// SHIFT + RIGHT CLICK ON A PLACED BARREL TAKES IT BACK UP (user 2026-11-02; the plain right click opens it since)
bool ForestApp::pickUpBarrel() {
    const int i = barrelUnderCrosshair(8.0f);   // (placeBarrel's reach)
    if (i < 0) return false;
    closeBarrel();   // (its screen, or another's -- the list's places move)
    if (barrelFlyItem_ >= 0) return true;   // (not while something is on its way into one)
    // WHAT IT HELD COMES BACK WITH IT (the hand's piles, each as many as went in)
    for (const auto &it : barrels_[size_t(i)].items) {
        const int t = it.first >= 0 && it.first < int(craftShow_.size()) ? craftShow_[size_t(it.first)].tool : -1;
        if (t < 0 || it.second <= 0) continue;
        if (held_.pendingStack_.size() < size_t(held_.count())) held_.pendingStack_.resize(size_t(held_.count()), 0);
        held_.pendingStack_[size_t(t)] = it.second;
        held_.give(t);
    }
    const int kind = barrels_[size_t(i)].kind;
    barrels_.erase(barrels_.begin() + i);
    barrelDirty_ = true;
    saveBarrels();
    toolSfx_.uiHover();
    std::printf("v2: barrel %d picked up -- %zu placed%c", kind + 1, barrels_.size(), 10);
    std::fflush(stdout);
    return true;
}

// Drawn (kBarrelSlot0 on) when one is set down, taken up or falls, when the origin re-bases, and once more the frame
// after any of those (World::place takes a slot's motion from its last publish). Dug out from under, a barrel on the
// terrain falls under kGravity to its new footing, as a placed torch does.
void ForestApp::tickBarrels() {
    static double lastMs = simMs_;
    const float dt = std::clamp(float((simMs_ - lastMs) / 1000.0), 0.0f, 0.1f);
    lastMs = simMs_;
    // THE SHIPPED CABIN'S BARREL (user 2026-12-09, asked "should the shipped cabin come with a barrel for new players, say
    // with the apple and flint and steel?" -- "yes"): a game with no barrels file yet -- a new player's (the developer's
    // has one) -- gets the lookout's floor barrel (addTowerBarrel: the developer's own Diablo barrel's spot) in each fire
    // lookout standing, holding a flint and steel and an apple, and saved: so once -- what is taken out stays out. Looked
    // at once the cabins are up (loadBuildHouse comes after loadBarrels). A block here, no new member (blink)
    {
        static bool cabinSeedChecked = false;
        if (!cabinSeedChecked && !houses_.empty()) {
            cabinSeedChecked = true;
            const std::string bf = barrelsFile(opt_.playerSaves);
            FILE *bfp = bf.empty() ? nullptr : std::fopen(bf.c_str(), "rb");
            if (bfp) {
                std::fclose(bfp);
            } else if (!bf.empty() && barrelModel_[0] >= 0) {
                const int flint = craftableFromKey("flint_and_steel"), apple = craftableFromKey("apple");
                int seeded = 0;
                for (const House &h : houses_) {
                    if (h.kind != 0) continue;
                    const size_t before = barrels_.size();
                    addTowerBarrel(h);
                    if (barrels_.size() > before) {
                        for (const int c : {flint, apple})
                            if (c >= 0) barrels_.back().items.push_back({c, 1});
                        ++seeded;
                    }
                }
                saveBarrels();
                std::printf("v2: barrels -- the cabin's barrel, a flint and steel and an apple in it (%d cabin(s), %s)%c", seeded,
                            bf.c_str(), 10);
            }
        }
    }
    const int n = int(barrels_.size());
    if (n == 0 && barrelShown_ == 0) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    if (ox != barrelOx_ || oz != barrelOz_) barrelOx_ = ox, barrelOz_ = oz, barrelDirty_ = true;
    // FLINT AND STEEL AND AN APPLE IN THE BARRELS (user 2026-12-08: "I want you to put flint and steel in the barrel by
    // default. also an apple too"): a new barrel holds them (placeBarrel); the barrels already standing get them ONCE --
    // each that holds none of the one, one of it -- and a mark file says it is done, so what you take out stays out
    // (%LOCALAPPDATA%\voxelbit-barrels-stocked[-dev].txt). A block here, no new member (blink)
    if (n > 0) {
        static bool stockChecked = false;
        if (!stockChecked) {
            stockChecked = true;
            const char *base = std::getenv("LOCALAPPDATA");
            const std::string mark = base && *base ? std::string(base) + (opt_.playerSaves ? "\\voxelbit-barrels-stocked.txt"
                                                                                            : "\\voxelbit-barrels-stocked-dev.txt")
                                                   : std::string();
            FILE *mf = mark.empty() ? nullptr : std::fopen(mark.c_str(), "rb");
            if (mf) {
                std::fclose(mf);
            } else if (!mark.empty()) {
                const int flint = craftableFromKey("flint_and_steel"), apple = craftableFromKey("apple");
                int added = 0;
                for (PlacedBarrel &b : barrels_)
                    for (const int c : {flint, apple}) {
                        if (c < 0) continue;
                        bool has = false;
                        for (const auto &it : b.items) has = has || (it.first == c && it.second > 0);
                        if (!has) b.items.push_back({c, 1}), ++added;
                    }
                saveBarrels();
                if (FILE *w = std::fopen(mark.c_str(), "wb")) std::fputs("flint and steel + apple put in the barrels\n", w), std::fclose(w);
                std::printf("v2: barrels -- flint and steel and an apple put in (%d added over %d barrel(s))%c", added, n, 10);
            }
        }
    }
    if (n > 0) {
        static int every = 0;
        const bool look = ++every % 10 == 0 || std::any_of(barrels_.begin(), barrels_.end(), [](const PlacedBarrel &b) { return b.falling; });
        if (look) {
            gBarrelColsOff = true;   // (the barrels' own hitboxes left out: a barrel must not stand on itself -- app_mapedit barrelCols)
            const WalkWorld w = walkWorld();
            gBarrelColsOff = false;
            bool landed = false;
            for (PlacedBarrel &b : barrels_) {
                const float x = float(b.wx - ox), z = float(b.wz - oz);
                if (!b.onGround || (x - pos_.x) * (x - pos_.x) + (z - pos_.z) * (z - pos_.z) > 64.0f * 64.0f) continue;
                const float f = barrelFootY(w, b.kind, x, z);
                if (!b.falling && f > -1e8f && f < b.y - 0.12f) b.falling = true, b.vy = 0.0f;
                if (b.falling) {
                    b.vy -= kGravity * dt;
                    b.y += b.vy * dt;
                    if (f > -1e8f && b.y <= f) {   // (landed on a whole voxel -- and kept there, saveBarrels)
                        b.y = std::round(f / VOXEL_M) * VOXEL_M, b.vy = 0.0f, b.falling = false;
                        landed = true;
                    }
                    barrelDirty_ = true;
                }
            }
            if (landed) saveBarrels();
        }
    }
    // THE SHAKE, THEN ITS SCREEN (clickBarrel): drawn every frame it wobbles; the showcase up as it ends -- the
    // inventory's, over the barrel's contents (refreshInv)
    bool shaking = false;
    for (const PlacedBarrel &b : barrels_) shaking |= simMs_ - b.shakeMs < kBarrelSquashMs + 40.0;   // (its squash -- below)
    if (shaking) barrelDirty_ = true;
    // (THE HOP -- see gBarrelHop: a new barrel under the crosshair, no menu up, it hops)
    {
        // (WITHIN 3 m -- user 2026-12-02: "only have the players reach only so far.... there should be a limit in the reach"; the
        //  bench's hammer and print the same, app_mapedit kHopReachM; the clicks keep their own reach)
        const int hov = craftOpen_ || menuOpen_ || consoleOpen_ ? -1 : barrelUnderCrosshair(gBarrelHover >= 0 ? kBarrelReachOff : kBarrelReachOn);
        if (hov >= 0 && hov != gBarrelHover && (hov != gBarrelLatch || simMs_ - gBarrelLatchMs > kBarrelRehopMs) &&
            !(hov == gBarrelHop && simMs_ - gBarrelHopT0 < kBarrelHopMs))   // (still in the air: it finishes this one)
            gBarrelHop = hov, gBarrelHopT0 = simMs_;
        if (hov >= 0) gBarrelLatch = hov, gBarrelLatchMs = simMs_;
        gBarrelHover = hov;
        if (gBarrelHop >= n) gBarrelHop = -1;
        if (gBarrelHop >= 0 && simMs_ - gBarrelHopT0 < kBarrelHopMs + 40.0) barrelDirty_ = true;
    }
    // THE HAND'S ITEM ON ITS WAY IN (clickBarrel): up out of the hand in an arc to over the barrel's top, then down into it
    // and smaller, gone -- and as it goes the barrel counts it in, shakes, and its storage comes up (barrelOpenAtMs_)
    static bool flyShown = false;
    bool flyOn = false;
    Vec3 flyAt, flyR, flyU, flyIn;
    if (barrelFlyItem_ >= 0) {
        barrelDirty_ = true;
        const float u = std::clamp(float((simMs_ - barrelFlyT0_) / kBarrelFlyMs), 0.0f, 1.0f);
        if (barrelFlyTo_ < 0 || barrelFlyTo_ >= n || barrelFlyItem_ >= int(craftShow_.size())) {
            barrelFlyItem_ = -1;   // (its barrel went mid-flight)
        } else if (u >= 1.0f) {
            PlacedBarrel &b = barrels_[size_t(barrelFlyTo_)];
            bool merged = false;
            for (auto &it : b.items)
                if (it.first == barrelFlyItem_) it.second += barrelFlyCount_, merged = true;
            if (!merged) b.items.push_back({barrelFlyItem_, barrelFlyCount_});
            b.shakeMs = simMs_;
            toolSfx_.knock();
            saveBarrels();
            barrelFlyItem_ = -1;
            gBarrelStoreLidMs = simMs_ + 180.0;   // (the lid shuts a moment after it lands -- see storeIn)
            if (craftOpen_ && barrelOpen_ == barrelFlyTo_) refreshInv();   // (its storage up: shown there now -- clickBarrel)
        } else {
            const PlacedBarrel &b = barrels_[size_t(barrelFlyTo_)];
            const int k = b.kind;
            const Vec3 base(float(b.wx - ox), b.y - VOXEL_M, float(b.wz - oz));
            const Vec3 top = base + Vec3(0.0f, float(barrelSy_[k]) * VOXEL_M + 0.25f, 0.0f);
            const CraftShow &fs = craftShow_[size_t(barrelFlyItem_)];
            // (AT ITS OWN SIZE ALL THE WAY -- user 2026-12-02: "when the hand held items go into the barrel, dont shrink it, keep
            //  it to size": the world's 10 cm voxels, as the storage shows it; was capped to ~45 cm and shrunk to nothing as it
            //  went in. It sinks to the barrel's floor instead, and is gone as it lands)
            const float size = 1.0f;
            const Vec3 inside = base + Vec3(0.0f, 0.5f * float(fs.sy) * VOXEL_M + VOXEL_M, 0.0f);
            if (u < 0.75f) {   // the arc to over the top
                const float a = u / 0.75f, e = a * a * (3.0f - 2.0f * a);
                flyAt = barrelFlyFrom_ + (top - barrelFlyFrom_) * e + Vec3(0.0f, 0.35f * std::sin(3.1415927f * e), 0.0f);
            } else {   // ...and down into it
                const float a = (u - 0.75f) / 0.25f;
                flyAt = top + (inside - top) * (a * a);   // (falling: quickening)
            }
            const float spin = 7.0f * u;
            flyR = Vec3(std::cos(spin), 0.0f, std::sin(spin)) * size;
            flyIn = Vec3(-std::sin(spin), 0.0f, std::cos(spin)) * size;
            flyU = Vec3(0.0f, size, 0.0f);
            flyOn = size > 1e-3f;
        }
    }
    if (barrelOpenAtMs_ > -1e8 && simMs_ >= barrelOpenAtMs_) {
        barrelOpenAtMs_ = -1e9;
        if (barrelOpen_ >= 0 && barrelOpen_ < n && !craftOpen_ && !menuOpen_) openShowcase(true);
        else barrelOpen_ = -1;
    }
    if (barrelOpen_ >= 0 && barrelOpenAtMs_ < -1e8 && !craftOpen_) barrelOpen_ = -1;   // (put away some other way: E, Esc)
    // (THE MOUSE STAYS THE GAME'S over a barrel's storage -- user 2026-12-02: "I should never lose the cursor that I have
    //  ingame" + "make the camera move with it": a freed Windows pointer was tried and taken out the same evening; if a
    //  live reload left one freed, it is taken back here)
    if (gBarrelFreedCursor) {
        gBarrelFreedCursor = false;
        if (!looking_ && !menuOpen_ && !consoleOpen_) setCapture(true);
    }
    // THE LID (see gLidT): off while the barrel is open or opening, shut again as its things go back in
    {
        const bool closingNow = barrelOpenAtMs_ < -1.5e9;
        // (...AND FOR A THING GOING IN -- user 2026-12-02: "when the item goes into the barrel, open the lid... play the whole
        //  barrel opening animation": off as it leaves the hand, the barrel squashing as it opens -- clickBarrel -- and shut
        //  again a moment after it lands in it, with no storage up)
        const bool storeIn = barrelOpen_ < 0 && gBarrelStoreTo >= 0 && gBarrelStoreTo < n &&
                             (barrelFlyItem_ >= 0 || simMs_ < gBarrelStoreLidMs);
        const int lidFor = storeIn ? gBarrelStoreTo : barrelOpen_;
        const bool want = storeIn || (barrelOpen_ >= 0 && barrelOpen_ < n &&
                                      (!closingNow || gBarrelCloseT0 < 0.0 ||
                                       simMs_ - gBarrelCloseT0 < std::max(0.55 * kBarrelCloseMs, gBarrelCloseMs - 200.0)));   // (shut as the last voxels go in)
        if (want && gLidBarrel != lidFor) gLidBarrel = lidFor, gLidT = 0.0f;
        if (gLidBarrel >= n) gLidBarrel = -1, gLidT = 0.0f;
        const float was = gLidT;
        if (gLidBarrel >= 0) gLidT = want ? std::min(1.0f, gLidT + dt / 0.28f) : std::max(0.0f, gLidT - dt / 0.20f);
        if (gLidT != was) barrelDirty_ = true;
        if (gLidBarrel >= 0 && gLidT <= 0.0f && !want) gLidBarrel = -1, barrelDirty_ = true;
        if (gLidBarrel < 0) gLidHingeFor = -1;   // (the next lid off starts from its own side -- gLidHingeAng)
        // ITS TWO PIECES, made the first time a lid comes off: the barrel without its top layer, and that layer alone --
        // loadBarrels' file, its shades merged and forced the same way (so the pieces wear the barrel's own colours)
        if (gLidBarrel >= 0 && gLidModel[0] == -2) {
            world_.beginFlyerBatch();
            for (int k = 0; k < 2; ++k) {
                gLidModel[k] = gLidBodyModel[k] = -1;
                VoxModel mo;
                std::string err;
                if (!voxLoad(v2::asset("game/assets/decoration/barrel_" + std::to_string(k + 1) + ".vox"), &mo, &err) || mo.sz < 2) continue;
                for (auto &c : mo.pal)
                    for (int ch = 0; ch < 3; ++ch) c[size_t(ch)] = uint8_t(std::min(255, (int(c[size_t(ch)]) + 3) / 6 * 6));
                VoxModel body = mo, lid;
                lid.sx = mo.sx, lid.sy = mo.sy, lid.sz = 1, lid.pal = mo.pal;
                lid.m.assign(size_t(mo.sx) * size_t(mo.sy), 0);
                const int zt = mo.sz - 1;   // (.vox z is up: the top layer)
                for (int y = 0; y < mo.sy; ++y)
                    for (int x = 0; x < mo.sx; ++x) {
                        const size_t at = size_t(x) + size_t(y) * size_t(mo.sx) + size_t(zt) * size_t(mo.sx) * size_t(mo.sy);
                        lid.m[size_t(x) + size_t(y) * size_t(mo.sx)] = mo.m[at];
                        body.m[at] = 0;
                    }
                const size_t forcedWas = world_.forcedColour_.size();
                {
                    bool used[256] = {};
                    for (uint8_t v : mo.m) used[v] = true;
                    for (int e = 1; e <= 255; ++e) {
                        if (!used[e]) continue;
                        const auto &c = mo.pal[size_t(e) - 1];
                        if (const uint8_t id = barrelSolidColour(world_.palette, c))   // (solid only, as loadBarrels)
                            world_.forceModelColour(c[0], c[1], c[2], id);
                    }
                }
                gLidBodyModel[k] = world_.addFlyerModel(body, "barrel body " + std::to_string(k + 1), &gLidBodyDim[k][0],
                                                        &gLidBodyDim[k][1], &gLidBodyDim[k][2], /*keepVoxels=*/false, 0);
                gLidModel[k] = world_.addFlyerModel(lid, "barrel lid " + std::to_string(k + 1), &gLidDim[k][0], &gLidDim[k][1],
                                                    &gLidDim[k][2], /*keepVoxels=*/false, 0);
                world_.forcedColour_.resize(forcedWas);
            }
            world_.endFlyerBatch();
            world_.assignModelTables();
            world_.uploadMaterials();
            std::printf("v2: barrel lids -- bodies %d %d, lids %d %d%c", gLidBodyModel[0], gLidBodyModel[1], gLidModel[0], gLidModel[1], 10);
            std::fflush(stdout);
            barrelDirty_ = true;
        }
        if (gLidBarrel >= 0 && gLidT > 0.0f) barrelDirty_ = true;
    }
    if (!barrelDirty_ && barrelSettle_ == 0 && n == barrelShown_) return;
    // TWO SETTLE FRAMES, NOT ONE (user 2026-12-02: "the barrel is STILL ghosting" on login -- a once-a-second log of its
    // motion vector read (0, -0.023, 0) for 20 s on a barrel standing still): the last dirty frame of a hop can come just
    // before it lands (login's slow frames: the hop's +40 ms tail is one frame or none), so ONE settle frame was the one
    // that moved it the last 2.3 cm down -- and, nothing publishing it again, World::place's prevOffset kept saying so
    // every frame after, Ray Reconstruction smearing it down its own height. The second, at rest on rest, says 0
    barrelSettle_ = barrelDirty_ ? 2 : std::max(0, barrelSettle_ - 1);
    barrelDirty_ = false;
    for (int i = 0; i < kBarrelSlots - 1; ++i) {   // (the last slot: the item on its way in)
        if (i < n) {
            const PlacedBarrel &b = barrels_[size_t(i)];
            const int k = b.kind;
            Vec3 r, in;
            // (THE SHAKE IS GONE -- user 2026-12-02: "have it do a squash and stretch animation... when opening and
            //  clsoing": see kBarrelSquashMs. It was a twist and a rock, 11-02)
            // SQUASH AND STRETCH: squashed first (k < 0, flat and wide), then stretched up, twice round, dying away; the
            // volume kept (the width 1 / sqrt of the height), the foot on the ground
            const float sq = float((simMs_ - b.shakeMs) / kBarrelSquashMs);
            float sy = 1.0f, sxz = 1.0f;
            if (sq >= 0.0f && sq < 1.0f) {
                const float kk = -0.26f * std::sin(sq * 12.566371f) * std::exp(-3.5f * sq);
                sy = 1.0f + kk;
                sxz = 1.0f / std::sqrt(sy);
            }
            barrelAxes(b.yaw, &r, &in);
            const Vec3 upU(0.0f, 1.0f, 0.0f);
            // (THE HOP -- gBarrelHop: up and down on a sine, a little taller going up, a little squat at each end)
            float hop = 0.0f;
            if (i == gBarrelHop) {
                const float u = float((simMs_ - gBarrelHopT0) / kBarrelHopMs);
                if (u >= 0.0f && u < 1.0f) {
                    const float s1 = std::sin(3.1415927f * u);
                    hop = kBarrelHopM * s1;
                    sy *= 1.0f + 0.07f * std::cos(3.1415927f * u) * (1.0f - u) - 0.05f * (1.0f - s1) * u;
                    sxz = 1.0f / std::sqrt(sy);
                }
            }
            const Vec3 base = Vec3(float(b.wx - ox), b.y - VOXEL_M, float(b.wz - oz)) + upU * hop;   // (its foot)
            const bool lidHere = i == gLidBarrel && gLidT > 0.0f && n < kBarrelSlots - 1 && gLidModel[k] >= 0 && gLidBodyModel[k] >= 0;
            if (!lidHere) {
                const Vec3 mid = base + upU * (0.5f * float(barrelSy_[k]) * VOXEL_M * sy);
                world_.publishProp(kBarrelSlot0 + i, true, barrelModel_[k], barrelSx_[k], barrelSy_[k], barrelSz_[k], mid,
                                   r * sxz, upU * sy, in * sxz, false);
            } else {
                // THE BODY without its top, and THE LID swung up off the far edge (from you) -- the squash's frame on both
                const int bh = gLidBodyDim[k][1];
                const Vec3 bmid = base + upU * (0.5f * float(bh) * VOXEL_M * sy);
                world_.publishProp(kBarrelSlot0 + i, true, gLidBodyModel[k], gLidBodyDim[k][0], gLidBodyDim[k][1], gLidBodyDim[k][2],
                                   bmid, r * sxz, upU * sy, in * sxz, false);
                const Vec3 lidC0 = base + upU * ((float(bh) + 0.5f) * VOXEL_M * sy);   // (where it sits, shut)
                Vec3 toYou = player_.eyePosition() - base;
                toYou.y = 0.0f;
                const float tl = std::sqrt(toYou.x * toYou.x + toYou.z * toYou.z);
                toYou = tl > 1e-4f ? toYou * (1.0f / tl) : Vec3(0.0f, 0.0f, 1.0f);
                // (its hinge: the side of it furthest from you, along one of its own axes)
                const Vec3 cand[4] = {r, r * -1.0f, in, in * -1.0f};
                int best = 0;
                for (int c = 1; c < 4; ++c)
                    if (dot(cand[c], toYou) < dot(cand[best], toYou)) best = c;
                // (...eased round to it -- see gLidHingeAng)
                // (NO SIDE TO SNAP TO -- user 2026-12-12: "when the barrel lid rotates, remove it from snapping to a side": the
                //  hinge straight away from you at any angle, not the nearest of its four sides; cand/best kept, unused, for
                //  blink -- the lambdas below keep their names)
                const float want = best >= 0 ? std::atan2(-toYou.z, -toYou.x) : std::atan2(cand[best].z, cand[best].x);
                if (gLidHingeFor != i) gLidHingeFor = i, gLidHingeAng = want;
                float dAng = want - gLidHingeAng;
                dAng -= 6.2831853f * std::floor((dAng + 3.1415927f) / 6.2831853f);   // (the short way round)
                gLidHingeAng += dAng * (1.0f - std::exp(-14.0f * dt));
                // NO ROLL AS IT SWINGS ROUND (user 2026-12-02: "when you are swiveling the barrel, your also rotating it on its
                // side, dont rotate it that way. it should still rotate AROUND the barrel though"): hinged about an axis that
                // turned with the angle while the lid kept the barrel's frame, it was tipped about a diagonal part way round.
                // Now it opens on ONE side of its own frame (+r) and the whole opened lid is turned about the barrel's
                // upright axis to the eased angle -- a yaw only, round the barrel
                const float e = gLidT * gLidT * (3.0f - 2.0f * gLidT);
                const float th = 1.9f * e;   // (open: ~110 degrees, back over the far side)
                const float halfA = 0.5f * float(gLidDim[k][0]) * VOXEL_M * sxz;
                const Vec3 hinge = lidC0 + r * halfA + upU * (0.5f * VOXEL_M * sy);
                const Vec3 ax = cross(upU, r);   // (turning about it lifts the near edge)
                const float c = std::cos(th), s = std::sin(th);
                const auto rot = [&](const Vec3 &v) { return v * c + cross(ax, v) * s + ax * (dot(ax, v) * (1.0f - c)); };
                const float yawD = gLidHingeAng - std::atan2(r.z, r.x);   // (+r to the eased side, about up)
                const float cy = std::cos(yawD), sy2 = std::sin(yawD);
                const auto yaw = [&](const Vec3 &v) { return Vec3(v.x * cy - v.z * sy2, v.y, v.x * sy2 + v.z * cy); };
                const Vec3 lmid = lidC0 + yaw(hinge + rot(lidC0 - hinge) - lidC0);
                const int slot = kBarrelSlot0 + n;   // (the first slot past the barrels -- see n < kBarrelSlots - 1 above)
                world_.publishProp(slot, true, gLidModel[k], gLidDim[k][0], gLidDim[k][1], gLidDim[k][2], lmid, yaw(rot(r * sxz)),
                                   yaw(rot(upU * sy)), yaw(rot(in * sxz)), false);
                gLidShownSlot = slot;
            }
        } else if (i < barrelShown_) {
            const int m = barrelModel_[0] >= 0 ? barrelModel_[0] : barrelModel_[1];
            world_.publishProp(kBarrelSlot0 + i, false, m, barrelSx_[0], barrelSy_[0], barrelSz_[0], pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
    }
    // (the lid put away: its slot hidden again, unless a barrel stands in it now)
    if (gLidShownSlot >= 0 && !(gLidBarrel >= 0 && gLidT > 0.0f && n < kBarrelSlots - 1 && gLidBarrel < n)) {
        if (gLidShownSlot - kBarrelSlot0 >= n) {
            const int m = barrelModel_[0] >= 0 ? barrelModel_[0] : barrelModel_[1];
            if (m >= 0)
                world_.publishProp(gLidShownSlot, false, m, barrelSx_[0], barrelSy_[0], barrelSz_[0], pos_, Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
        gLidShownSlot = -1;
    }
    if (flyOn || flyShown) {   // (the item on its way in -- the barrels' last slot)
        const int c = flyOn ? barrelFlyItem_ : -1;
        const CraftShow *fs = c >= 0 ? &craftShow_[size_t(c)] : nullptr;
        const int m = fs ? fs->model : barrelModel_[0] >= 0 ? barrelModel_[0] : barrelModel_[1];
        if (m >= 0)
            world_.publishProp(kBarrelSlot0 + kBarrelSlots - 1, flyOn, m, fs ? fs->sx : barrelSx_[0], fs ? fs->sy : barrelSy_[0],
                               fs ? fs->sz : barrelSz_[0], flyOn ? flyAt : pos_, flyOn ? flyR : Vec3(1, 0, 0),
                               flyOn ? flyU : Vec3(0, 1, 0), flyOn ? flyIn : Vec3(0, 0, 1), false);
        flyShown = flyOn;
    }
    world_.flushFlyerInstances();
    barrelShown_ = n;
}

// CAMPFIRE.VOX READ AGAIN WHEN IT IS SAVED (user 2026-12-03: "reload the campfire in, now there is no orange voxels in the
// vox file" / "reload the campfire in aGAIN, I edited the vox file slighly"): checked once a second -- the placed fires'
// models made again from it (and with a steak on), the held one's frames re-meshed in place. The bench reads it with its
// tools (player/app_mapedit.cpp). Plain globals: a live reload keeps them
long long gCampVoxStamp = 0;
// THE STEAK'S FLIGHT ONTO THE FIRE (user 2026-12-07: "when I put the steak over the fire, it should be smooth transition, not
// instant"): out of the hand to its place over the two top logs, as the log's own (gLogFlyDir) -- a model of the steak alone
// (the cooking frame less the plain logs, so it lands exactly where the cooking model then draws it); on it as it lands
bool gSteakFly = false;
double gSteakFlyT0 = -1e9;
double gSteakFlyWX = 0.0, gSteakFlyWZ = 0.0;   // (the log it goes on -- found again by its place each frame)
float gSteakFlyY = 0.0f;
int gSteakFlyModel[3] = {-1, -1, -1};          // (by campSteakSide: 0 the middle, 1 and 2 shifted; -2 none to be had)
long long gSteakFlyStamp = -1;
float gSteakFlyOff[3][3] = {};                 // (the steak's middle from its box's middle, m: across, up, along)
int gSteakFlyBox[3][3] = {};
double gCampVoxCheckMs = -1e9;

// WHICH WAY THE STEAK SHIFTS ON LOG i (gCampSteakShift): 0 none (no mate on its layer), 1 +shift, 2 -shift -- toward the
// mate beside it, along the log's depth (`in`, the model's y)
template <class F> static int campSteakSide(const std::vector<F> &fires, size_t i) {   // (F: ForestApp::Campfire, private -- deduced)
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const F &c = fires[i];
    for (size_t j = 0; j < fires.size(); ++j) {
        const F &e = fires[j];
        if (j == i || std::fabs(e.y - c.y) > 0.15f || (e.turn & 1) != (c.turn & 1) || std::fabs(e.wx - c.wx) > 0.6 || std::fabs(e.wz - c.wz) > 0.6)
            continue;
        const double d = (e.wx - c.wx) * double(-kS[c.turn]) + (e.wz - c.wz) * double(kC[c.turn]);
        if (std::fabs(d) > 0.05) return d > 0.0 ? 1 : 2;
    }
    return 0;
}

void ForestApp::tickCampfires() {
    // (in here, not a member: a new member is a restart -- this reloads live)
    [&]() {
        // (the flame's logs not held -- the fire was read by code from before the flame: read campfire.vox again now)
        if (gCampPlainVox.sx == 0 && !campfireModels_.empty() && gCampVoxStamp != 0) gCampVoxStamp = 0, gCampVoxCheckMs = -1e9;
        constexpr int kCampLoadVer = 3;   // (3: read again with their colour tables)   // (1: the box padded to the steak; 2: + room and frames for the steak shifted -- 2026-12-07)
        if (gCampLoadVer != kCampLoadVer) gCampLoadVer = kCampLoadVer, gCampVoxStamp = 0, gCampVoxCheckMs = -1e9;
        if (simMs_ - gCampVoxCheckMs < 1000.0) return;
        gCampVoxCheckMs = simMs_;
        std::error_code ec;
        const auto ft = std::filesystem::last_write_time(std::filesystem::path(v2::asset("game/assets/decoration/campfire.vox")), ec);
        if (ec) return;
        const long long st = (long long)ft.time_since_epoch().count();
        if (gCampVoxStamp == st) return;
        gCampVoxStamp = st;   // (the first look reads it too: the edit was made before this was watching)
        // THE PLACED FIRES: new models (the old ones are left unused -- a few hundred voxels each)
        const std::vector<int> oldModels = campfireModels_;
        campfireModels_.clear();
        campfireCookModels_.clear();
        gCampCookTopVox = -1;
        loadCampfires();
        if (campfireModels_.empty()) campfireModels_ = oldModels;   // (it did not read: keep what was there)
        campFrame_ = -1, campShown_ = 0;
        // THE HELD ONE: each of its loop's models re-meshed from the frame it shows (the first, when the file has fewer)
        std::vector<VoxModel> cf;
        if (campfireFrames(&cf) && !cf.empty())
            for (int i = 0; i < held_.count(); ++i) {
                const Tool &t = held_.tool(i);
                if (!t.name || std::string(t.name) != "campfire" || t.models.empty()) continue;
                int sx = 0, sy = 0, sz = 0;
                bool ok = true;
                for (size_t f = 0; f < t.models.size() && ok; ++f)
                    ok = world_.replaceHeldVox(t.models[f], cf[std::min(f, cf.size() - 1)], "campfire (decoration/campfire.vox)", &sx, &sy, &sz);
                if (ok) held_.reshape(i, t.name, sx, sy, sz);
            }
        std::printf("v2: campfire.vox read again -- %zu frame(s), %d x %d x %d%c", campfireModels_.size(), campSx_, campSy_, campSz_, 10);
        std::fflush(stdout);

    }();
    if (campfireModels_.empty()) return;
    // THE FIRE SPREADS TO THE LOGS BESIDE IT (user 2026-12-07: "have the fire spread to the other logs, when placed down.
    // currently it just plays the fire animation on 1 log"): an unlit log whose footprint comes within kSpreadGapM of a
    // burning one's catches 2-5 s later (gCampCatchAt -- its place and when; dropped if the fire beside it goes), so a row
    // set down one voxel apart burns along, and a log laid by a fire takes from it
    {
        constexpr float kSpreadGapM = 0.15f;
        float wLx = 0.0f, wLz = 0.0f;
        campLogSize(&wLx, &wLz);
        std::vector<char> lit(campfires_.size(), 0);
        for (size_t i = 0; i < campfires_.size(); ++i) lit[i] = campfireLit(campfires_[i].wx, campfires_[i].wz) ? 1 : 0;
        std::vector<std::array<double, 3>> keep;
        for (size_t i = 0; i < campfires_.size() && i < 8; ++i) {
            if (lit[i]) continue;
            const Campfire &a = campfires_[i];
            const float ahx = 0.5f * ((a.turn & 1) ? wLz : wLx), ahz = 0.5f * ((a.turn & 1) ? wLx : wLz);
            bool byFire = false;   // (not "near": windows.h makes that a macro)
            for (size_t j = 0; j < campfires_.size() && !byFire; ++j) {
                if (!lit[j]) continue;
                const Campfire &b = campfires_[j];
                const float bhx = 0.5f * ((b.turn & 1) ? wLz : wLx), bhz = 0.5f * ((b.turn & 1) ? wLx : wLz);
                byFire = std::fabs(float(a.wx - b.wx)) - (ahx + bhx) <= kSpreadGapM && std::fabs(float(a.wz - b.wz)) - (ahz + bhz) <= kSpreadGapM &&
                       std::fabs(a.y - b.y) < 1.0f;
            }
            if (!byFire) continue;
            double at = -1.0;
            for (const auto &k : gCampCatchAt)
                if (std::fabs(k[0] - a.wx) < 0.01 && std::fabs(k[1] - a.wz) < 0.01) at = k[2];
            if (at < 0.0) at = simMs_ + 2000.0 + 3000.0 * double(std::rand()) / double(RAND_MAX);
            if (simMs_ < at) {
                keep.push_back({a.wx, a.wz, at});
                continue;
            }
            campfireSetLit(a.wx, a.wz, true);   // (caught from the one beside it)
            campFrame_ = -1;
            if (gCatchCue == -2) gCatchCue = toolSfx_.loadCue(opt_.soundDir + "/stick_catch.wav", kCatchCueBase, 2);
            if (gCatchCue >= 0) toolSfx_.playCue(gCatchCue);
            std::printf("v2: the fire spread to the log at world (%.1f, %.1f)%c", a.wx, a.wz, 10);
            std::fflush(stdout);
        }
        gCampCatchAt.swap(keep);
    }
    // THE PILE SINKS (see gCampLitSince): a minute after a log caught, it goes one voxel down into the ground -- once
    {
        std::vector<std::array<double, 4>> keep;
        for (Campfire &c : campfires_) {
            if (!campfireLit(c.wx, c.wz)) continue;
            std::array<double, 4> rec{c.wx, c.wz, simMs_, 0.0};
            for (const auto &r : gCampLitSince)
                if (std::fabs(r[0] - c.wx) < 0.01 && std::fabs(r[1] - c.wz) < 0.01) rec = r;
            if (rec[3] == 0.0 && simMs_ - rec[2] >= 60000.0) {
                rec[3] = 1.0;
                c.y -= VOXEL_M;
                campFrame_ = -1;
                std::printf("v2: the burning log at world (%.1f, %.1f) sank a voxel%c", c.wx, c.wz, 10);
                std::fflush(stdout);
            }
            keep.push_back(rec);
        }
        gCampLitSince.swap(keep);
    }
    // A STEAK DONE (user 2026-10-15: "after the raw steak has been on the fire for 10 seconds, have it turn into the
    // cooked steak. have the cooked steak levitate over the fire just like a dropped item ... the player obsorbs it just
    // like when the player absorbes chunks"): off the fire, and a cooked steak pops up out of it as a DROP -- it hovers
    // and bobs over the flames, and comes to you on the drops' own absorb (kPickupM) when you are near
    for (size_t ci = 0; ci < campfires_.size(); ++ci) {
        Campfire &c = campfires_[ci];
        if (c.steak && !campfireLit(c.wx, c.wz)) c.steakAtMs = simMs_;   // (an unlit log cooks nothing)
        if (!c.steak || simMs_ - c.steakAtMs < kSteakCookMs) continue;
        c.steak = false;
        campFrame_ = -1;   // (the plain fire again, this frame)
        if (cookedSteakTool_ < 0) continue;
        const Tool &st = held_.tool(cookedSteakTool_);
        if (st.models.empty()) continue;
        const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
        const float top = c.y + float(campSy_) * VOXEL_M - VOXEL_M;   // the fire's top
        // (OVER THE RAW STEAK, NOT THE LOG'S MIDDLE -- user 2026-12-07: "when the cooked steak appears, center it above the raw
        //  steak, its off cenetered": the raw steak lies off the log's middle (and shifted toward a mate log -- campSteakSide),
        //  so it pops up from the raw steak's own middle across the ground: the cooking frame less the plain one, as the
        //  steak's flight finds its place)
        float offA = 0.0f, offL = 0.0f;   // (m: across the log, along it)
        {
            static const float kC4[4] = {1, 0, -1, 0}, kS4[4] = {0, 1, 0, -1};
            const int side = campSteakSide(campfires_, ci);
            const VoxModel &cv = side && gCampCookVoxS[side - 1].sx > 0 ? gCampCookVoxS[side - 1] : gCampCookVox;
            if (cv.sx > 0 && cv.sx == gCampPlainVox.sx && cv.sy == gCampPlainVox.sy && cv.sz == gCampPlainVox.sz &&
                cv.m.size() == gCampPlainVox.m.size()) {
                VoxModel sv = cv;
                for (size_t q = 0; q < sv.m.size(); ++q)
                    if (gCampPlainVox.m[q]) sv.m[q] = 0;
                const VoxAsset A = toWorldWhole(sv);
                int lo[3] = {1 << 20, 1 << 20, 1 << 20}, hi[3] = {-1, -1, -1};
                for (int y = 0; y < A.sy; ++y)
                    for (int z = 0; z < A.sz; ++z)
                        for (int x = 0; x < A.sx; ++x)
                            if (A.at(x, y, z)) {
                                const int pq[3] = {x, y, z};
                                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], pq[a]), hi[a] = std::max(hi[a], pq[a]);
                            }
                if (hi[0] >= 0) {
                    offA = (0.5f * float(lo[0] + hi[0] + 1) - 0.5f * float(A.sx)) * VOXEL_M;
                    offL = (0.5f * float(lo[2] + hi[2] + 1) - 0.5f * float(A.sz)) * VOXEL_M;
                }
            }
            const Vec3 pr(kC4[c.turn], 0.0f, kS4[c.turn]), pin(-kS4[c.turn], 0.0f, kC4[c.turn]);
            const Vec3 d = pr * offA + pin * offL;
            offA = d.x, offL = d.z;   // (now world x, z)
        }
        drops_.popUp(cookedSteakTool_, st.models[0], st.sx, st.sy, st.sz,
                     Vec3(float(c.wx - ox) + offA, top, float(c.wz - oz) + offL),
                     top - 0.55f);   // (its hover, kDropHoverM over this: ~35 cm over the flames)
        toolSfx_.uiHover();
        std::printf("v2: a steak cooked on the campfire at world (%.1f, %.1f)%c", c.wx, c.wz, 10);
        std::fflush(stdout);
    }
    const int n = int(campfires_.size());
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // -- THE FLAME (see gCampFlameModel): the fires asked of Flow, every frame; a new readback made into each fire's voxels
    const VoxAsset campPlainA = toWorldWhole(gCampPlainVox), campCookA = toWorldWhole(gCampCookVox);
    // (ONLY THE LIT ONES -- see kLogCatchOneIn: Flow's fire k is campfire litIx[k]; the flame's arrays go by the campfire)
    std::vector<int> litIx;
    for (int i = 0; i < n && i < 8; ++i)
        if (campfireLit(campfires_[size_t(i)].wx, campfires_[size_t(i)].wz)) litIx.push_back(i);
    const int fireN = std::min(int(litIx.size()), kCampFlameMax);
    const bool flameOk = campPlainA.sx > 0 && !std::getenv("V2_NO_CAMP_FLOW");
    const int fnx = campPlainA.sx + 4, fnz = campPlainA.sz + 4, fny = std::max(campPlainA.sy, 18);
    int logRows = 0;   // (the logs' top row + 1)
    for (int y = 0; y < campPlainA.sy; ++y)
        for (int i = 0; i < campPlainA.sx * campPlainA.sz; ++i)
            if (campPlainA.a[size_t(i + y * campPlainA.sx * campPlainA.sz)]) logRows = y + 1;
    const float logTop = float(logRows) * VOXEL_M;
    float logWX = 0.9f, logWZ = 0.3f;
    campLogSize(&logWX, &logWZ);
    // THE STEAK'S FOOTPRINT: what the cooking frame has that the plain one does not, across and deep (the flame comes up
    // round it -- CampFlameAsk::steakHalfX)
    float steakHX = 0.25f, steakHZ = 0.3f;
    if (campCookA.sx == campPlainA.sx && campCookA.sz == campPlainA.sz) {
        int lo[2] = {1 << 20, 1 << 20}, hi[2] = {-1, -1};
        for (int y = 0; y < campCookA.sy; ++y)
            for (int z = 0; z < campCookA.sz; ++z)
                for (int x = 0; x < campCookA.sx; ++x)
                    if (campCookA.at(x, y, z) && (y >= campPlainA.sy || !campPlainA.at(x, y, z)))
                        lo[0] = std::min(lo[0], x), hi[0] = std::max(hi[0], x), lo[1] = std::min(lo[1], z), hi[1] = std::max(hi[1], z);
        if (hi[0] >= 0) steakHX = 0.5f * float(hi[0] - lo[0] + 1) * VOXEL_M, steakHZ = 0.5f * float(hi[1] - lo[1] + 1) * VOXEL_M;
    }
    // THE FIRE BURNS YOU (user 2026-12-03: "when the player is standing over the fire, have it cause damage. implement it the
    // same way as when the person is drowning"): feet within the logs' square (and the body's half width) and between the
    // ground under the fire and the flame's top -- one heart at once, then one every kDrownEverySec while you stay, no
    // exhaustion (Vitals::hurt's bypass, as drowning's); flying is spared there, as for all damage
    {
        const float hw = player_.halfWidth, half = 0.5f * float(std::max(campPlainA.sx, campPlainA.sz)) * VOXEL_M;
        bool over = false;
        for (const Campfire &c : campfires_) {
            if (!campfireLit(c.wx, c.wz)) continue;
            const float dx = player_.pos.x - float(c.wx - ox), dz = player_.pos.z - float(c.wz - oz);
            if (std::fabs(dx) < half + hw && std::fabs(dz) < half + hw && player_.pos.y > c.y - 0.3f && player_.pos.y < c.y + 1.6f) over = true;
        }
        if (over && simMs_ - gCampHurtAtMs >= double(kDrownEverySec) * 1000.0) {
            gCampHurtAtMs = simMs_;
            vitals_.hurt(1, "you burned in the campfire", /*bypass=*/true);
            std::printf("v2: the campfire burned you (-1 heart)%c", 10);
            std::fflush(stdout);
        }
    }
    if (gCampFlameVoxStamp != gCampVoxStamp) {   // (campfire.vox read again: the fires' models made again from it)
        gCampFlameVoxStamp = gCampVoxStamp;
        for (int k = 0; k < 8; ++k) gCampFlameModel[k] = -1, gCampFlameShown[k] = false;
    }
    if (gCampFlameByStamp != gCampVoxStamp) {
        gCampFlameByStamp = gCampVoxStamp;
        for (int k = 0; k < 8; ++k) gCampFlameModelBy[k][0] = gCampFlameModelBy[k][1] = gCampFlameModelBy2[k][0] = gCampFlameModelBy2[k][1] = -1;
    }
    if (gBenchCampStamp != gCampVoxStamp) gBenchCampStamp = gCampVoxStamp, gBenchCampModel = -1, gBenchCampShown = false;
    // (the bench's fire, one more after the placed ones, while the bench has asked lately -- see gBenchCampAskMs)
    const bool benchFire = flameOk && fireN < kCampFlameMax && simMs_ - gBenchCampAskMs < 600.0;
    if (!benchFire) gBenchCampShown = false;
    const int askN = fireN + (benchFire ? 1 : 0);
    if (flameOk && askN > 0) {
        std::vector<CampFlameAsk> ask(static_cast<size_t>(askN));
        if (benchFire) {
            CampFlameAsk &a = ask[size_t(fireN)];
            a.halfX = 0.5f * logWX, a.halfZ = 0.5f * logWZ;   // (the logs' own footprint, not the box padded for the steak)
            a.logTop = logTop;
            a.nx = fnx, a.ny = fny, a.nz = fnz;
        }
        for (int k = 0; k < fireN; ++k) {
            const Campfire &c = campfires_[size_t(litIx[size_t(k)])];
            CampFlameAsk &a = ask[size_t(k)];
            a.halfX = 0.5f * logWX, a.halfZ = 0.5f * logWZ;   // (the logs' own footprint, not the box padded for the steak)
            a.logTop = logTop;
            a.steakY = c.steak && campCookA.sx > 0 ? logTop + VOXEL_M : -1.0f;   // (laid a voxel over the logs -- campfireCookFrame)
            a.steakHalfX = steakHX, a.steakHalfZ = steakHZ;
            a.nx = fnx, a.ny = fny, a.nz = fnz;
            // THE WIND LEANS IT: the air at the flame, in the fire's own frame (its right and its depth)
            const Vec3 w = windField().sample(float(c.wx - ox), c.y + 0.6f, float(c.wz - oz));
            a.leanX = w.x * kC[c.turn] + w.z * kS[c.turn];
            a.leanZ = -w.x * kS[c.turn] + w.z * kC[c.turn];
        }
        for (int k = 0; k < 8; ++k) {   // (THE FIRE AS BIG AS ITS PILE -- gCampFlameGain: 1 log 0.55 .. 4 logs 1.0)
            float g = 1.0f;
            if (k < fireN) {
                const Campfire &c = campfires_[size_t(litIx[size_t(k)])];
                int pile = 0;
                for (const Campfire &e : campfires_)
                    if (std::fabs(e.wx - c.wx) < 0.7 && std::fabs(e.wz - c.wz) < 0.7 && std::fabs(e.y - c.y) < 1.0f) ++pile;
                g = std::min(1.15f, 0.55f + 0.15f * float(pile - 1));
            }
            gCampFlameGain[k] = g;
        }
        campFlameAsk(ask);
        // THE EMBERS (see CampEmber): thrown while the flame burns, each body read back every frame, given back when out
        if (physics_.available()) {
            auto rnd = [&]() {   // (0..1)
                gCampEmberRng ^= gCampEmberRng << 13, gCampEmberRng ^= gCampEmberRng >> 17, gCampEmberRng ^= gCampEmberRng << 5;
                return float(gCampEmberRng >> 8) * (1.0f / 16777216.0f);
            };
            for (int k = 0; k < fireN; ++k) {
                const int i = litIx[size_t(k)];
                if (!gCampFlameShown[i] || simMs_ < gCampEmberNextMs[i]) continue;
                gCampEmberNextMs[i] = simMs_ + 500.0 + 2500.0 * double(rnd());   // (one every ~0.5-3 s)
                if (gCampEmberNextMs[i] - simMs_ > 2900.0) continue;           // (...and now and then a while with none)
                int e = -1;
                for (int q = 0; q < 32 && e < 0; ++q)
                    if (!gCampEmber[q].live) e = q;
                if (e < 0) break;
                const Campfire &c = campfires_[size_t(i)];
                const float ang = 6.2831853f * rnd(), out = 0.6f + 1.4f * rnd();
                const Vec3 at(float(c.wx - ox) + 0.12f * std::cos(ang), c.y + logTop + 0.05f, float(c.wz - oz) + 0.12f * std::sin(ang));
                const Vec3 vel(out * std::cos(ang), 1.8f + 2.2f * rnd(), out * std::sin(ang));
                const Vec3 spin(6.0f * rnd() - 3.0f, 6.0f * rnd() - 3.0f, 6.0f * rnd() - 3.0f);
                const int h = physics_.addBox(at, Vec3(0.025f, 0.025f, 0.025f), vel, spin, 400.0f);
                if (h < 0) continue;
                CampEmber &em = gCampEmber[e];
                em.live = true, em.h = h, em.fire = i, em.bornMs = simMs_, em.lifeMs = 1800.0 + 2200.0 * double(rnd());
                em.p[0] = at.x, em.p[1] = at.y, em.p[2] = at.z;
            }
            for (CampEmber &em : gCampEmber) {
                if (!em.live) continue;
                const bool gone = em.fire >= n || !campfireLit(campfires_[size_t(em.fire)].wx, campfires_[size_t(em.fire)].wz) ||
                                  simMs_ - em.bornMs > em.lifeMs;
                if (gone) {
                    physics_.releaseBody(em.h);
                    em.live = false, em.h = -1;
                    continue;
                }
                physics_.clampAbove(em.h, campfires_[size_t(em.fire)].y + 0.025f);   // (never through the ground the fire is on)
                Vec3 p;
                float q[4];
                if (physics_.poseOf(em.h, &p, q)) em.p[0] = p.x, em.p[1] = p.y, em.p[2] = p.z;
            }
        }
        const std::shared_ptr<const CampFlames> fl = campFlames();
        if (fl && fl->step != gCampFlameStep && world_.flyersLoaded()) {
            gCampFlameStep = fl->step;
            // THE FLAME'S COLOURS (user 2026-12-03: "blend the fire better. lets have a nice blend of red and orange voxels"
            // ... "and yellow"): the sparks' gold, the car's front-light orange and the sparks' red -- all three emitters
            // -- no white core; each cell's pick its heat nudged by a hash of the cell (and the moment, a little), so the
            // three run into each other instead of lying in bands
            uint8_t mCore = world_.behaviourMtl(0), mBody = world_.behaviourMtl(10), mTip = world_.behaviourMtl(11);
            if (!mCore) mCore = particles_.sparkMtl();
            // (...THE RED AND THE ORANGE GONE -- user 2026-12-03: "just remove the red and orange voxels that look solid":
            //  the orange (the car's front-light amber) only glows on the car, so it came out a dark brown block, and the red
            //  read as solid)
            // THREE LAYERS (user 2026-12-03, a photo of a campfire: "the current yellow on the bottom, orange in the middle,
            // and dark orange at the top. make the orange and dark orange the same matieral properties as the yellow"): the
            // gold below, then kFlameOrangeRgb, then kFlameDarkOrangeRgb -- reserved as the gold is, each an emitter, its
            // light the gold's carried to its hue (a restart: the reservation is at load; without it, all gold)
            if (!mBody) mBody = mCore;
            if (!mTip) mTip = mBody;
            // (user 2026-12-03 tried deeper ones, (4.6, 0.9, 0.08) / (2.6, 0.34, 0.03), then: "actually restore the gradient
            //  to before")
            if (mBody != mCore) tracer_.addEmitter(mBody, Vec3(5.0f, 1.45f, 0.2f));   // (in place each time -- see addEmitter)
            if (mTip != mBody) tracer_.addEmitter(mTip, Vec3(3.4f, 0.62f, 0.07f));
            // ...AND NOT A SOLID BLOCK (user 2026-12-03: "the red and orange look too solid"): a cooler cell is drawn only
            // now and then -- the likelier the hotter (fireKeep), so the core stays whole and the body, the edges and the
            // tip break into licks and gaps -- and the colours are mixed harder; both picks roll again ~7 times a second
            const uint32_t flick = uint32_t(fl->step / 4);
            // (the layer by HEIGHT in the flame as it stands this moment -- the logs' top to its highest cell -- in thirds, the
            //  borders nudged a little a cell so they mesh instead of lying ruled)
            int flameLo = logRows, flameHi = logRows;
            // (user 2026-12-03 tried EVEN THIRDS BY COUNT -- "make the campfire gradient even across 3 colors" -- then:
            //  "actually restore the gradient to before": thirds of the flame's HEIGHT again)
            const auto fireMtl = [&](size_t q, int y) {
                const float f = float(y - flameLo) / float(std::max(1, flameHi - flameLo + 1)) +
                                0.22f * (hashUnit(uint32_t(q) * 2654435761u, flick) - 0.5f);
                return f < 0.34f ? mCore : f < 0.67f ? mBody : mTip;
            };
            const auto fireKeep = [&](float T, size_t q) {
                return (T - 0.28f) / 0.62f > hashUnit(uint32_t(q) * 40503u + 0x9E37u, flick * 7u + 3u);
            };
            std::vector<uint8_t> idn(256);
            for (int k = 0; k < 256; ++k) idn[size_t(k)] = uint8_t(k);   // (the box is written in materials already)
            for (int k = 0; k < fireN && k < int(fl->fire.size()); ++k) {
                const int i = litIx[size_t(k)];
                const CampFlameCells &fc = fl->fire[size_t(k)];
                if (fc.nx != fnx || fc.ny != fny || fc.nz != fnz || fc.temp.size() != size_t(fnx) * size_t(fny) * size_t(fnz)) continue;
                const Campfire &c = campfires_[size_t(i)];
                // THE FLAME MESHED ONLY AS OFTEN AS IT CAN BE SEEN (user 2026-12-07: "pursue optimizations on the fire, lags
                // the game a bit"): each new mesh is a BLAS built, 24 a second a log -- ~100 a second for a pile of four.
                // Within 6 m every step, as before; to 25 m every other; past that every fourth; behind you every eighth
                // (fresh enough for when you turn). The sim itself runs on regardless, so nothing jumps when it is drawn
                if (gCampFlameShown[i] && !std::getenv("V2_CAMP_MESH_ALL")) {   // (V2_CAMP_MESH_ALL=1: every step, as before -- the A/B)
                    const Vec3 fw = forward();
                    const float dx = float(c.wx - ox) - pos_.x, dy = c.y - pos_.y, dz = float(c.wz - oz) - pos_.z;
                    const float d2 = dx * dx + dy * dy + dz * dz;
                    const bool behind = d2 > 4.0f && dx * fw.x + dy * fw.y + dz * fw.z < -0.2f * std::sqrt(d2);
                    const uint64_t every = behind ? 8u : d2 < 36.0f ? 1u : d2 < 625.0f ? 2u : 4u;
                    if (fl->step < gCampMeshStep[i]) gCampMeshStep[i] = 0;   // (Flow started again: its count from 1)
                    if (fl->step - gCampMeshStep[i] < every) continue;
                }
                gCampMeshStep[i] = fl->step;
                const int kind = c.steak && campCookA.sx > 0 && gCampCookVox.sx > 0 ? 1 : 0;
                int sideK = kind ? campSteakSide(campfires_, size_t(i)) : 0;   // (the steak over the pile's middle)
                if (sideK && gCampCookVoxS[sideK - 1].sx == 0) sideK = 0;
                int &mdl = sideK ? gCampFlameModelBy2[i][sideK - 1] : gCampFlameModelBy[i][kind];
                const VoxModel &srcVox = !kind ? gCampPlainVox : sideK ? gCampCookVoxS[sideK - 1] : gCampCookVox;
                if (mdl < 0) {
                    int a = 0, b = 0, d = 0;
                    mdl = world_.addFlyerModel(srcVox, "campfire flame " + std::to_string(i), &a, &b, &d, false, 0);
                    if (mdl < 0) continue;
                    // ...ITS OWN COLOUR TABLE NOW (the logs' browns are PRIVATE -- the palette is full): a model made in play
                    // has none until this, and its private ids were read in the wood's table (user 2026-12-03: "the
                    // campfire color is wrong" -- green, yellow and purple logs). As the bridges' and caves' tiles do
                    world_.assignModelTables();
                }
                gCampFlameModel[i] = mdl;
                if (!gCampTablesSet) gCampTablesSet = true, world_.assignModelTables();   // (models made before that fix, once)
                const std::vector<uint8_t> *ids = world_.flyerEntryIds(mdl);
                if (!ids || ids->size() < 256) continue;
                const VoxAsset srcS = sideK ? toWorldWhole(srcVox) : VoxAsset{};
                const VoxAsset &src = sideK ? srcS : kind ? campCookA : campPlainA;
                VoxAsset A;
                A.sx = fnx, A.sy = fny, A.sz = fnz;
                A.a.assign(size_t(fnx) * size_t(fny) * size_t(fnz), 0);
                const int offX = (fnx - src.sx) / 2, offZ = (fnz - src.sz) / 2;
                for (int y = 0; y < src.sy && y < fny; ++y)
                    for (int z = 0; z < src.sz; ++z)
                        for (int x = 0; x < src.sx; ++x)
                            if (const uint8_t v = src.at(x, y, z))
                                A.a[size_t(x + offX) + size_t(z + offZ) * size_t(fnx) + size_t(y) * size_t(fnx) * size_t(fnz)] = (*ids)[v];
                double mx = 0.0, my = 0.0, mz = 0.0;
                int hot = 0;
                flameLo = logRows, flameHi = logRows;
                for (size_t q = 0; q < A.a.size(); ++q)
                    if (fc.temp[q] > 0.3f) flameHi = std::max(flameHi, int(q / (size_t(fnx) * size_t(fnz))));
                for (size_t q = 0; q < A.a.size(); ++q) {
                    if (A.a[q]) continue;   // (the logs and the steak win: the flame goes round them)
                    const float T = fc.temp[q];
                    if (T <= 0.3f || !fireKeep(T, q)) continue;
                    const int x = int(q % size_t(fnx)), z = int((q / size_t(fnx)) % size_t(fnz)), y = int(q / (size_t(fnx) * size_t(fnz)));
                    A.a[q] = fireMtl(q, y);
                    if (T > 0.45f) mx += x, my += y, mz += z, ++hot;
                }
                // ...ITS EMBERS, on the lattice: where each body is, if inside this fire's box -- hot, then cooling
                for (const CampEmber &em : gCampEmber) {
                    if (!em.live || em.fire != i) continue;
                    const float dx = em.p[0] - float(c.wx - ox), dz = em.p[2] - float(c.wz - oz);
                    const float lx = dx * kC[c.turn] + dz * kS[c.turn], lz = -dx * kS[c.turn] + dz * kC[c.turn];
                    const int x = int(std::floor(lx / VOXEL_M + 0.5f * float(fnx))), z = int(std::floor(lz / VOXEL_M + 0.5f * float(fnz)));
                    const int y = int(std::floor((em.p[1] - (c.y - VOXEL_M)) / VOXEL_M));
                    if (x < 0 || y < 0 || z < 0 || x >= fnx || y >= fny || z >= fnz) continue;
                    const size_t q = size_t(x) + size_t(z) * size_t(fnx) + size_t(y) * size_t(fnx) * size_t(fnz);
                    if (A.a[q]) continue;
                    const double age = simMs_ - em.bornMs;
                    A.a[q] = age < 350.0 ? mCore : age < 0.45 * em.lifeMs ? mBody : mTip;
                }
                gCampFlameMid[i][3] = float(hot);
                if (hot > 0)
                    gCampFlameMid[i][0] = (float(mx / hot) + 0.5f - 0.5f * float(fnx)) * VOXEL_M, gCampFlameMid[i][1] = (float(my / hot) + 0.5f) * VOXEL_M,
                    gCampFlameMid[i][2] = (float(mz / hot) + 0.5f - 0.5f * float(fnz)) * VOXEL_M;
                const VoxMesh mesh = meshAsset(A, idn, VOXEL_M);
                if (mesh.triCount() == 0) continue;
                world_.replaceFlyerMesh(gCampFlameModel[i], mesh);
                gCampFlameBox[i][0] = fnx, gCampFlameBox[i][1] = fny, gCampFlameBox[i][2] = fnz;
                gCampFlameShown[i] = true;
            }
            // THE BENCH'S FIRE (see gBenchCampAskMs): its logs and its flame, as a placed one's, in its own model
            if (benchFire && fireN < int(fl->fire.size())) {
                const CampFlameCells &fc = fl->fire[size_t(fireN)];
                if (fc.nx == fnx && fc.ny == fny && fc.nz == fnz && fc.temp.size() == size_t(fnx) * size_t(fny) * size_t(fnz)) {
                    if (gBenchCampModel < 0) {
                        int a = 0, b = 0, d = 0;
                        gBenchCampModel = world_.addFlyerModel(gCampPlainVox, "bench campfire flame", &a, &b, &d, false, 0);
                        if (gBenchCampModel >= 0) world_.assignModelTables();
                    }
                    const std::vector<uint8_t> *ids = gBenchCampModel >= 0 ? world_.flyerEntryIds(gBenchCampModel) : nullptr;
                    if (ids && ids->size() >= 256) {
                        VoxAsset A;
                        A.sx = fnx, A.sy = fny, A.sz = fnz;
                        A.a.assign(size_t(fnx) * size_t(fny) * size_t(fnz), 0);
                        const int offX = (fnx - campPlainA.sx) / 2, offZ = (fnz - campPlainA.sz) / 2;
                        for (int y = 0; y < campPlainA.sy && y < fny; ++y)
                            for (int z = 0; z < campPlainA.sz; ++z)
                                for (int x = 0; x < campPlainA.sx; ++x)
                                    if (const uint8_t v = campPlainA.at(x, y, z))
                                        A.a[size_t(x + offX) + size_t(z + offZ) * size_t(fnx) + size_t(y) * size_t(fnx) * size_t(fnz)] = (*ids)[v];
                        flameLo = logRows, flameHi = logRows;
                        for (size_t q = 0; q < A.a.size(); ++q)
                            if (fc.temp[q] > 0.3f) flameHi = std::max(flameHi, int(q / (size_t(fnx) * size_t(fnz))));
                        for (size_t q = 0; q < A.a.size(); ++q) {
                            if (A.a[q]) continue;
                            const float T = fc.temp[q];
                            if (T <= 0.3f || !fireKeep(T, q)) continue;
                            A.a[q] = fireMtl(q, int(q / (size_t(fnx) * size_t(fnz))));
                        }
                        const VoxMesh mesh = meshAsset(A, idn, VOXEL_M);
                        if (mesh.triCount() > 0) {
                            world_.replaceFlyerMesh(gBenchCampModel, mesh);
                            gBenchCampBox[0] = fnx, gBenchCampBox[1] = fny, gBenchCampBox[2] = fnz;
                            gBenchCampShown = true;
                        }
                    }
                }
            }
            campFrame_ = -1;   // (the slots point at the new meshes this frame)
            static bool told = false;
            if (!told) {
                told = true;
                char d[160];
                campFlameDescribe(d, int(sizeof d));
                std::printf("v2: campfire -- NVIDIA Flow's flame on the fire (%d x %d x %d box, materials %u %u %u) -- %s%c", fnx, fny, fnz,
                            unsigned(mCore), unsigned(mBody), unsigned(mTip), d, 10);
                std::fflush(stdout);
            }
        }
    } else {
        campFlameAsk({});
        for (CampEmber &em : gCampEmber)   // (no fire: its embers go with it)
            if (em.live) physics_.releaseBody(em.h), em.live = false, em.h = -1;
    }
    for (int k = 0; k < 8; ++k)
        if (std::find(litIx.begin(), litIx.end(), k) == litIx.end()) gCampFlameShown[k] = false;   // (out, or never lit)
    const int f = int(std::fmod(simMs_ / kCampFrameMs, double(campfireModels_.size())));
    const int fc = int(std::fmod(simMs_ / kCampCookFrameMs, double(campfireModels_.size())));   // (a steak on it)
    // ...AND ONCE MORE AFTER ANY CHANGE (user 2026-12-07: "the ghosting is still happening on the logs" -- one log smeared
    // standing still, worse moving): the log is ONE frame, so after a change nothing was published again, and the motion
    // the change left in the slot (the top log shifted over when the fourth went on, a slot handed to another log when one
    // was picked up) stayed on it for good -- the denoiser told every frame that the log was still moving. Two frames more
    // after each change, same place, so each slot's motion goes back to nothing
    // THE LOG'S FLIGHT LANDS (see gLogFlyDir): picked up, into the hand and its slot hidden; set down, the pass below draws
    // it in its place (the move from the flight's last pose there is its motion) -- and two publishes more after
    constexpr double kLogFlyMs = 320.0;
    if (gLogFlyDir && (simMs_ - gLogFlyT0 >= kLogFlyMs || campfires_.size() != gLogFlyN || gLogFlyIdx < 0 || gLogFlyIdx >= kCampfireSlots)) {
        if (gLogFlyDir == 1) {
            if (gLogFlyTool >= 0 && gLogFlyTool < held_.count()) held_.give(gLogFlyTool);
            if (gLogFlyIdx >= n && gLogFlyIdx < kCampfireSlots)
                world_.publishProp(kCampfireSlot0 + gLogFlyIdx, false, campfireModels_[0], campSx_, campSy_, campSz_, pos_, Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1));
        }
        // (SET DOWN, IT KNOCKS -- user 2026-12-07: "when I place a log down, play the wood sound when I hit a tree trunk with
        //  an axe": the axe's wood takes, as it lands)
        if (gLogFlyDir == 2) toolSfx_.woodAt(1.0f);
        gLogFlyDir = 0, gCampRepubN = 2;
    }
    // THE STEAK'S FLIGHT (see gSteakFly): its log found again by its place; landed -- or that log gone -- it is on the fire
    // (or back in the kit), its slot hidden. The slot: the first free one, past the log in flight's
    int steakTi = -1;
    if (gSteakFly)
        for (int k = 0; k < n; ++k)
            if (std::fabs(campfires_[size_t(k)].wx - gSteakFlyWX) < 0.01 && std::fabs(campfires_[size_t(k)].wz - gSteakFlyWZ) < 0.01 &&
                std::fabs(campfires_[size_t(k)].y - gSteakFlyY) < 0.05f)
                steakTi = k;
    const int steakSlot = n + ((gLogFlyDir && gLogFlyIdx == n) ? 1 : 0);
    if (gSteakFlyStamp != gCampVoxStamp) gSteakFlyStamp = gCampVoxStamp, gSteakFlyModel[0] = gSteakFlyModel[1] = gSteakFlyModel[2] = -1;
    const int steakSide = steakTi >= 0 ? campSteakSide(campfires_, size_t(steakTi)) : 0;
    if (gSteakFly && steakTi >= 0 && gSteakFlyModel[steakSide] == -1) {   // (its model, the first time it is wanted)
        int &mdl = gSteakFlyModel[steakSide];
        mdl = -2;
        const VoxModel &cv = steakSide && gCampCookVoxS[steakSide - 1].sx > 0 ? gCampCookVoxS[steakSide - 1] : gCampCookVox;
        if (cv.sx > 0 && cv.sx == gCampPlainVox.sx && cv.sy == gCampPlainVox.sy && cv.sz == gCampPlainVox.sz &&
            cv.m.size() == gCampPlainVox.m.size()) {
            VoxModel sv = cv;
            for (size_t q = 0; q < sv.m.size(); ++q)
                if (gCampPlainVox.m[q]) sv.m[q] = 0;
            const VoxAsset A = toWorldWhole(sv);
            int lo[3] = {1 << 20, 1 << 20, 1 << 20}, hi[3] = {-1, -1, -1};
            for (int y = 0; y < A.sy; ++y)
                for (int z = 0; z < A.sz; ++z)
                    for (int x = 0; x < A.sx; ++x)
                        if (A.at(x, y, z)) {
                            const int pq[3] = {x, y, z};
                            for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], pq[a]), hi[a] = std::max(hi[a], pq[a]);
                        }
            if (hi[0] >= 0) {
                int a0 = 0, b0 = 0, d0 = 0;
                const int made = world_.addFlyerModel(sv, "steak on its way " + std::to_string(steakSide), &a0, &b0, &d0, false, 0);
                if (made >= 0) {
                    world_.assignModelTables();   // (its own colour table -- a model made in play, as the flame's)
                    mdl = made;
                    const int dims[3] = {A.sx, A.sy, A.sz};
                    for (int a = 0; a < 3; ++a)
                        gSteakFlyOff[steakSide][a] = (0.5f * float(lo[a] + hi[a] + 1) - 0.5f * float(dims[a])) * VOXEL_M,
                        gSteakFlyBox[steakSide][a] = dims[a];
                }
            }
        }
    }
    constexpr double kSteakFlyMs = 520.0;   // (slower than the log's -- user 2026-12-07: "make the steak transition a little slower")
    if (gSteakFly && (simMs_ - gSteakFlyT0 >= kSteakFlyMs || steakTi < 0 || gSteakFlyModel[steakSide] < 0 || steakSlot >= kCampfireSlots)) {
        gSteakFly = false, gCampRepubN = 2;
        if (steakTi >= 0 && !campfires_[size_t(steakTi)].steak) {
            campfires_[size_t(steakTi)].steak = true;
            campfires_[size_t(steakTi)].steakAtMs = simMs_;
            campFrame_ = -1;
            if (gSizzleCue == -2) gSizzleCue = toolSfx_.loadCue(opt_.soundDir + "/nature/steak_sizzle.wav", kSizzleCueBase, 2);
            if (gSizzleCue >= 0) toolSfx_.playCue(gSizzleCue);
            else toolSfx_.uiHover();
            std::printf("v2: steak on campfire %d%c", steakTi, 10);
            std::fflush(stdout);
        } else if (steakTool_ >= 0) {
            held_.give(steakTool_);   // (its log went from under it: back in the kit)
        }
        if (steakSlot < kCampfireSlots && !campfireModels_.empty())
            world_.publishProp(kCampfireSlot0 + steakSlot, false, campfireModels_[0], campSx_, campSy_, campSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1));
    }
    const bool logFlying = gLogFlyDir != 0;
    if (gCampSweep && !campfireModels_.empty()) {   // (see gCampSweep: every slot past the logs, but the one in flight, hidden)
        gCampSweep = 0;
        for (int i = n; i < kCampfireSlots; ++i)
            if (!(logFlying && i == gLogFlyIdx) && !(gSteakFly && i == steakSlot))
                world_.publishProp(kCampfireSlot0 + i, false, campfireModels_[0], campSx_, campSy_, campSz_, pos_, Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1));
        world_.flushFlyerInstances();
    }
    const bool campChanged = f + 1000 * fc != campFrame_ || n != campShown_ || logFlying || gSteakFly;
    if (campChanged) gCampRepubN = 2;
    else if (gCampRepubN <= 0) return;   // (nothing new to draw: a flush a slot is a frame's cost)
    else --gCampRepubN;
    campFrame_ = f + 1000 * fc;
    bool flameDrawn = false;
    for (int i = 0; i < kCampfireSlots; ++i) {
        if (logFlying && i == gLogFlyIdx) continue;   // (the log in flight -- drawn below)
        if (i < n) {
            const Campfire &c = campfires_[size_t(i)];
            const Vec3 r(kC[c.turn], 0.0f, kS[c.turn]), u(0.0f, 1.0f, 0.0f), in(-kS[c.turn], 0.0f, kC[c.turn]);
            if (i < 8 && gCampFlameShown[i] && gCampFlameModel[i] >= 0) {   // (the fire with Flow's flame in it -- its own model)
                const Vec3 fmid(float(c.wx - ox), c.y - VOXEL_M + 0.5f * float(gCampFlameBox[i][1]) * VOXEL_M, float(c.wz - oz));
                world_.publishProp(kCampfireSlot0 + i, true, gCampFlameModel[i], gCampFlameBox[i][0], gCampFlameBox[i][1], gCampFlameBox[i][2], fmid, r, u, in);
                flameDrawn = true;
                continue;
            }
            // its bottom row ONE VOXEL into the ground, so no rounding shows daylight under the logs
            const Vec3 mid(float(c.wx - ox), c.y + 0.5f * float(campSy_) * VOXEL_M - VOXEL_M, float(c.wz - oz));
            const bool lit = campfireLit(c.wx, c.wz);
            const int model = !lit ? campfireModels_[0]   // (unlit: the logs alone -- kLogCatchOneIn)
                              : c.steak && !campfireCookModels_.empty()
                                  ? [&]() {   // (the steak over the pile's middle -- gCampSteakShift)
                                        const int sd = campSteakSide(campfires_, size_t(i));
                                        return sd && gCampCookShift[sd - 1].size() > size_t(fc) ? gCampCookShift[sd - 1][size_t(fc)]
                                                                                                : campfireCookModels_[size_t(fc)];
                                    }()
                                  : campfireModels_[size_t(f)];
            world_.publishProp(kCampfireSlot0 + i, true, model, campSx_, campSy_, campSz_, mid, r, u, in);
        } else if (i < campShown_) {
            world_.publishProp(kCampfireSlot0 + i, false, campfireModels_[0], campSx_, campSy_, campSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1));
        }
    }
    campShown_ = n;
    // THE LOG IN FLIGHT (see gLogFlyDir): between where it lies and where the hand holds it -- the held pose's anchor, axes
    // and size (HeldItem::xform at rest, as barrelTake's flight), so what lands is what the hand then holds
    if (logFlying) {
        const Vec3 pile(gLogFlyPile[0], gLogFlyPile[1], gLogFlyPile[2]);
        Vec3 pc = pile, pr(gLogFlyPile[3], gLogFlyPile[4], gLogFlyPile[5]), pu(gLogFlyPile[6], gLogFlyPile[7], gLogFlyPile[8]);
        if (gLogFlyDir == 2 && gLogFlyIdx < n) {   // (set down: its place now -- the pile may have shifted round it)
            const Campfire &c = campfires_[size_t(gLogFlyIdx)];
            pc = Vec3(float(c.wx - ox), c.y + 0.5f * float(campSy_) * VOXEL_M - VOXEL_M, float(c.wz - oz));
            pr = Vec3(kC[c.turn], 0.0f, kS[c.turn]), pu = Vec3(0.0f, 1.0f, 0.0f);
        }
        Vec3 hand = player_.eyePosition() + forward() * 0.9f + camRight() * 0.45f - camUp() * 0.5f;
        Vec3 hr = camRight(), hu = camUp();
        float hk = 0.65f;
        if (gLogFlyTool >= 0 && gLogFlyTool < held_.count()) {
            const auto &ht = held_.tool(gLogFlyTool);
            const auto &ps = ht.pose;
            const float cy = std::cos(ps.yaw), sy = std::sin(ps.yaw), cp = std::cos(ps.pitch), sp = std::sin(ps.pitch);
            const float cr = std::cos(ps.roll), sr = std::sin(ps.roll);
            const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
            const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
            const Vec3 az(sy, -cy * sp, cy * cp);
            const Vec3 cu = camRight(), cv = camUp(), cw = forward();
            const auto toWorld = [&](const Vec3 &v) { return cu * v.x + cv * v.y + cw * v.z; };
            const Vec3 hx = toWorld(ax), hy = toWorld(az), hz = toWorld(ay);   // (width, height, depth)
            const float vox = ps.scale * VOXEL_M;
            const Vec3 anchorW = pos_ + toWorld(Vec3(ps.x, ps.y, ps.z) * VOXEL_M);
            const float a0 = ht.anchor[0] >= 0.0f ? ht.anchor[0] : 0.5f * float(ht.sx);
            const float a1 = ht.anchor[1] >= 0.0f ? ht.anchor[1] : 0.5f * float(ht.sy);
            const float a2 = ht.anchor[2] >= 0.0f ? ht.anchor[2] : 0.5f * float(ht.sz);
            const Vec3 cornerH = anchorW - (hx * a0 + hy * a1 + hz * a2) * vox;
            hand = cornerH + (hx * (0.5f * float(ht.sx)) + hy * (0.5f * float(ht.sy)) + hz * (0.5f * float(ht.sz))) * vox;
            hr = hx, hu = hy, hk = ps.scale;
        }
        const float tf = std::clamp(float((simMs_ - gLogFlyT0) / kLogFlyMs), 0.0f, 1.0f);
        const float sm = tf * tf * (3.0f - 2.0f * tf);
        const float s = gLogFlyDir == 1 ? sm : 1.0f - sm;   // (0 at the pile, 1 in the hand)
        const Vec3 at = pc + (hand - pc) * s + Vec3(0.0f, 0.25f * std::sin(3.1415927f * tf), 0.0f);
        const auto unit = [](const Vec3 &v) {
            const float l = length(v);
            return l > 1e-6f ? v * (1.0f / l) : Vec3(1.0f, 0.0f, 0.0f);
        };
        const Vec3 rr = unit(pr * (1.0f - s) + unit(hr) * s);   // (the axes blended and squared up again)
        const Vec3 uw = pu * (1.0f - s) + unit(hu) * s;
        const Vec3 uu = unit(uw - rr * dot(rr, uw));
        const Vec3 ii = cross(rr, uu);
        const float k = 1.0f + (hk - 1.0f) * s;
        world_.publishProp(kCampfireSlot0 + gLogFlyIdx, true, campfireModels_[0], campSx_, campSy_, campSz_, at, rr * k, uu * k, ii * k);
        flameDrawn = true;   // (flushed below)
    }
    // THE STEAK IN FLIGHT (see gSteakFly): from where the hand holds it to its place on the logs -- the steak's middle on the
    // line between, the box round it turning from the hand's frame to the fire's
    if (gSteakFly && steakTi >= 0 && gSteakFlyModel[steakSide] >= 0 && steakSlot < kCampfireSlots && steakTool_ >= 0 &&
        steakTool_ < held_.count()) {
        const Campfire &c = campfires_[size_t(steakTi)];
        const int *bx = gSteakFlyBox[steakSide];
        const float *of = gSteakFlyOff[steakSide];
        const Vec3 pr(kC[c.turn], 0.0f, kS[c.turn]), pu(0.0f, 1.0f, 0.0f), pin(-kS[c.turn], 0.0f, kC[c.turn]);
        const Vec3 mid(float(c.wx - ox), c.y + 0.5f * float(bx[1]) * VOXEL_M - VOXEL_M, float(c.wz - oz));
        const Vec3 rest = mid + pr * of[0] + pu * of[1] + pin * of[2];
        const auto &ht = held_.tool(steakTool_);
        const auto &ps = ht.pose;
        const float cy = std::cos(ps.yaw), sy = std::sin(ps.yaw), cp = std::cos(ps.pitch), sp = std::sin(ps.pitch);
        const float cr = std::cos(ps.roll), sr = std::sin(ps.roll);
        const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
        const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
        const Vec3 az(sy, -cy * sp, cy * cp);
        const Vec3 cu = camRight(), cv = camUp(), cw = forward();
        const auto toWorld = [&](const Vec3 &v) { return cu * v.x + cv * v.y + cw * v.z; };
        const Vec3 hx = toWorld(ax), hy = toWorld(az), hz = toWorld(ay);
        const float vox = ps.scale * VOXEL_M;
        const Vec3 anchorW = pos_ + toWorld(Vec3(ps.x, ps.y, ps.z) * VOXEL_M);
        const float a0 = ht.anchor[0] >= 0.0f ? ht.anchor[0] : 0.5f * float(ht.sx);
        const float a1 = ht.anchor[1] >= 0.0f ? ht.anchor[1] : 0.5f * float(ht.sy);
        const float a2 = ht.anchor[2] >= 0.0f ? ht.anchor[2] : 0.5f * float(ht.sz);
        const Vec3 hand = anchorW - (hx * a0 + hy * a1 + hz * a2) * vox +
                          (hx * (0.5f * float(ht.sx)) + hy * (0.5f * float(ht.sy)) + hz * (0.5f * float(ht.sz))) * vox;
        const float tf = std::clamp(float((simMs_ - gSteakFlyT0) / kSteakFlyMs), 0.0f, 1.0f);
        const float s = tf * tf * (3.0f - 2.0f * tf);   // (0 in the hand, 1 on the logs)
        const Vec3 at = hand + (rest - hand) * s + Vec3(0.0f, 0.25f * std::sin(3.1415927f * tf), 0.0f);
        const auto unit = [](const Vec3 &v) {
            const float l = length(v);
            return l > 1e-6f ? v * (1.0f / l) : Vec3(1.0f, 0.0f, 0.0f);
        };
        const Vec3 rr = unit(unit(hx) * (1.0f - s) + pr * s);
        const Vec3 uw = unit(hy) * (1.0f - s) + pu * s;
        const Vec3 uu = unit(uw - rr * dot(rr, uw));
        const Vec3 ii = cross(rr, uu);
        const float k = ps.scale + (1.0f - ps.scale) * s;
        const Vec3 centre = at - (rr * of[0] + uu * of[1] + ii * of[2]) * k;
        world_.publishProp(kCampfireSlot0 + steakSlot, true, gSteakFlyModel[steakSide], bx[0], bx[1], bx[2], centre, rr * k, uu * k, ii * k);
        flameDrawn = true;
    }
    if (flameDrawn) world_.flushFlyerInstances();
}

// WHICH PLACED CAMPFIRE THE CROSSHAIR IS ON: the eye's ray against each one's box (it is drawn square, turned in
// quarters, so the box is the same whichever way it faces), the nearest within reach
int ForestApp::campfireUnderCrosshair(float reachM) const {
    if (campfires_.empty() || campfireModels_.empty()) return -1;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const float hx = 0.5f * float(std::max(campSx_, campSz_)) * VOXEL_M, hy = 0.5f * float(campSy_) * VOXEL_M;
    int best = -1;
    float bestT = reachM;
    for (size_t i = 0; i < campfires_.size(); ++i) {
        const Campfire &c = campfires_[i];
        const Vec3 mid(float(c.wx - ox), c.y + hy - VOXEL_M, float(c.wz - oz));   // (as tickCampfires draws it)
        const float lo[3] = {mid.x - hx, mid.y - hy, mid.z - hx}, hi[3] = {mid.x + hx, mid.y + hy, mid.z + hx};
        const float o[3] = {eye.x, eye.y, eye.z}, d[3] = {dir.x, dir.y, dir.z};
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            if (fabsf(d[a]) < 1e-6f) {
                if (o[a] < lo[a] || o[a] > hi[a]) hit = false;
                continue;
            }
            float ta = (lo[a] - o[a]) / d[a], tb = (hi[a] - o[a]) / d[a];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT) bestT = t0, best = int(i);
    }
    return best;
}

// -- THE WHEAT THE SEEDS GROW INTO (user 2026-10-17) -- see Crop in ui/app_room.inl ----------------------------------
void ForestApp::loadCrops() {
    for (int k = 0; k < kCropModels; ++k) {
        // TWICE AS TALL (user 2026-10-17: "double the height of the wheat"): each of plWheat's rows drawn twice
        const VoxModel w = generateWheat(opt_.r.seed + 0xC409u * uint32_t(k + 1));
        VoxModel &t = cropVox_[k];
        t.sx = w.sx, t.sy = w.sy, t.sz = w.sz * 2, t.pal = w.pal;
        t.m.assign(size_t(t.sx) * size_t(t.sy) * size_t(t.sz), 0);
        for (int z = 0; z < t.sz; ++z)
            for (int y = 0; y < t.sy; ++y)
                for (int x = 0; x < t.sx; ++x) t.m[size_t(x + y * t.sx + z * t.sx * t.sy)] = w.at(x, y, z / 2);
        // ...AND SCATTERED IN ITS OWN COLOURS (user 2026-10-17: "make the texture of the wheat have a scattered texture
        // within the same color group. it will add texture"): each colour the plant wears (stalk greens, straw, the ear's
        // golds, the awns) gets four shades of itself -- the same hue, 14 and 7 percent darker and lighter -- and every
        // voxel takes one of the five at random (hashed on the voxel and the model, so a plant is the same every time)
        {
            int np = 0;
            for (uint8_t v : t.m) np = std::max(np, int(v));
            static const float kShade[4] = {0.86f, 0.93f, 1.07f, 1.14f};
            int shadeOf[256][4] = {};
            const int used = np;
            for (int e = 1; e <= used && np + 4 <= 255; ++e) {
                bool present = false;
                for (uint8_t v : t.m) present = present || v == e;
                if (!present) continue;
                const auto &c = t.pal[size_t(e - 1)];
                for (int j = 0; j < 4; ++j) {
                    auto &d = t.pal[size_t(np)];
                    for (int q = 0; q < 3; ++q) d[size_t(q)] = uint8_t(std::clamp(int(std::lround(float(c[size_t(q)]) * kShade[j])), 0, 255));
                    d[3] = 255;
                    shadeOf[e][j] = ++np;
                }
            }
            for (int z = 0; z < t.sz; ++z)
                for (int y = 0; y < t.sy; ++y)
                    for (int x = 0; x < t.sx; ++x) {
                        uint8_t &v = t.m[size_t(x + y * t.sx + z * t.sx * t.sy)];
                        if (!v || !shadeOf[v][0]) continue;
                        const uint32_t h = hashU32(uint32_t(x + 7 * y + 61 * z) * 2654435761u, 0xC409u + uint32_t(k) * 977u);
                        const int j = int(h % 5u);   // (the fifth: the colour itself)
                        if (j < 4) v = uint8_t(shadeOf[v][j]);
                    }
        }
        cropModel_[k] = world_.addFlyerModel(t, "crop wheat " + std::to_string(k), &cropSx_[k], &cropSy_[k], &cropSz_[k], false, 0);
        // ...AND IN BANDS (user 2026-10-17: "make sure its into multiple pieces when swaying"): the same box across, a
        // kCropBands-th of its height each -- the reeds' cut (TreeStream::loadWeedModels)
        for (int b = 0; b < kCropBands; ++b) {
            const int z0 = t.sz * b / kCropBands, z1 = t.sz * (b + 1) / kCropBands;
            VoxModel band;
            band.sx = t.sx, band.sy = t.sy, band.sz = std::max(1, z1 - z0), band.pal = t.pal;
            band.m.assign(size_t(band.sx) * size_t(band.sy) * size_t(band.sz), 0);
            for (int z = z0; z < z1; ++z)
                for (int y = 0; y < t.sy; ++y)
                    for (int x = 0; x < t.sx; ++x) band.m[size_t(x + y * band.sx + (z - z0) * band.sx * band.sy)] = t.at(x, y, z);
            cropBand_[k][b] = world_.addFlyerModel(band, "crop wheat band", &cropBandSx_[k][b], &cropBandSy_[k][b], &cropBandSz_[k][b],
                                                   false, 0);
            cropBandZ0_[k][b] = z0, cropBandH_[k][b] = z1 - z0;
        }
    }
    std::printf("  crops    %d wheat models, %d x %d x %d in %d bands, a seed grows in %.0f s%c", kCropModels, cropSx_[0], cropSy_[0],
                cropSz_[0], kCropBands, ClipGround::kGrowSec, 10);
}

void ForestApp::tickWild() {
    // NO WILD WHEAT (user 2026-11-13: "remove the wheat from the game"): no patch grows on its own any more, and any that
    // stands goes. (Wheat you sow from seeds still grows -- ClipGround::till / growSeeds, below in tickCrops)
    {
        bool gone = false;
        for (size_t i = 0; i < crops_.size();) {
            if (crops_[i].wild) {
                crops_.erase(crops_.begin() + std::ptrdiff_t(i));
                gone = true;
                continue;
            }
            ++i;
        }
        if (gone) cropDirty_ = true;
        return;
    }
    if (cropModel_[0] < 0 || !clip_.ok || !trees_.ok) return;
    // (no wild wheat in a songbirds' place -- user 2026-10-30: "get the wheat out of the grand canyons"; a seed the
    //  player sows there still grows, ClipGround::till)
    if (place().songbirdsOnly || canyonHere_ || arcticHere_) return;   // (...nor in a merged canyon's square, nor Antarctica)
    const double ox = clip_.originX, oz = clip_.originZ;
    const double ex = ox + double(pos_.x), ez = oz + double(pos_.z);
    const double moved = std::hypot(ex - wildCx_, ez - wildCz_);
    if (simMs_ - wildAtMs_ < 1000.0 && moved < 8.0) return;   // (once a second, or after 8 m)
    wildAtMs_ = simMs_, wildCx_ = ex, wildCz_ = ez;
    auto mix = [](uint64_t v) {   // splitmix64's finaliser
        v ^= v >> 30, v *= 0xBF58476D1CE4E5B9ull, v ^= v >> 27, v *= 0x94D049BB133111EBull, v ^= v >> 31;
        return v;
    };
    auto unit = [](uint64_t v, int shift) { return float((v >> shift) & 0xFFFFu) / 65535.0f; };
    // WHICH PLANTS STAND: every patch cell within kWildR, NEAREST FIRST, until kWildCap -- the ones already standing
    // keep their place without being asked again; the rest are tested where they would grow. Then what is not wanted
    // goes (past the reach, or given way to a nearer patch) and what is wanted and missing comes
    const int64_t gx0 = int64_t(std::floor((ex - kWildR) / kWildCellM)), gx1 = int64_t(std::floor((ex + kWildR) / kWildCellM));
    const int64_t gz0 = int64_t(std::floor((ez - kWildR) / kWildCellM)), gz1 = int64_t(std::floor((ez + kWildR) / kWildCellM));
    struct Cell { double d, cx, cz; uint64_t h; };
    std::vector<Cell> cells;
    for (int64_t gz = gz0; gz <= gz1; ++gz)
        for (int64_t gx = gx0; gx <= gx1; ++gx) {
            const uint64_t cell = mix((uint64_t(uint32_t(int32_t(gx))) << 32) ^ uint64_t(uint32_t(int32_t(gz))) ^ 0x57EA7F1E1Du);
            if (unit(cell, 0) >= kWildChance) continue;
            const double cx = (double(gx) + 0.15 + 0.7 * unit(cell, 16)) * kWildCellM;
            const double cz = (double(gz) + 0.15 + 0.7 * unit(cell, 32)) * kWildCellM;
            const double d = std::hypot(cx - ex, cz - ez);
            if (d <= double(kWildR) + 15.0) cells.push_back({d, cx, cz, cell});   // (+15: see the rim, below)
        }
    std::sort(cells.begin(), cells.end(), [](const Cell &p, const Cell &q) { return p.d < q.d; });
    std::unordered_set<uint64_t> standing;   // the wild plants up now
    for (const Crop &c : crops_)
        if (c.wild) standing.insert(c.key);
    const int ownN = int(crops_.size()) - int(standing.size());   // (your own beds keep their slots)
    std::unordered_set<uint64_t> want;
    std::vector<Crop> fresh;
    std::vector<Solid> block;
    for (const Cell &ce : cells) {
        if (int(want.size()) >= kWildCap || int(want.size()) + ownN >= kCropSlots) break;
        const uint64_t cell = ce.h;
        const double cx = ce.cx, cz = ce.cz;
        const int n = 3 + int((cell >> 48) % 12u);              // 3..14 plants
        const float spread = 0.8f + 0.22f * float(n);           // its radius, metres: a bigger patch spreads wider
        bool asked = false;
        for (int i = 0; i < n && int(want.size()) < kWildCap && int(want.size()) + ownN < kCropSlots; ++i) {
            const uint64_t key = (cell & ~uint64_t(0xF)) | uint64_t(i);
            if (wildTaken_.count(key)) continue;
            if (standing.count(key)) {   // (it grew here before: it stands)
                want.insert(key);
                continue;
            }
            // THE RIM: past kWildR one that stands stays (to kWildR + 15 m), none is born -- so a patch at the edge is not
            // born and dropped as you sway on the spot
            if (ce.d > double(kWildR)) continue;
            if (!asked) {   // (what stands there already: the trunks and the boulders a plant must not grow inside)
                asked = true;
                block.clear();
                trees_.trunksNear(cx, cz, spread + 1.5f, ox, oz, clip_.datumY, &block);
                trees_.rocksNear(cx, cz, spread + 1.5f, ox, oz, clip_.datumY, &block);
            }
            const uint64_t ph = mix(cell + uint64_t(i) * 0x9E3779B97F4A7C15ull);
            const float a = 6.2831853f * unit(ph, 0), r = spread * std::sqrt(unit(ph, 16));   // (even over the disc)
            const double wx = cx + double(std::cos(a) * r), wz = cz + double(std::sin(a) * r);
            const float lx = float(wx - ox), lz = float(wz - oz);
            // DRY, NOT A BEACH, LEVEL (no more than 35 cm over a metre's reach), CLEAR OF WOOD AND STONE
            if (lifeWet(lx, lz) || lifeSand(lx, lz)) continue;
            // ...AND NOT IN THE DESERT (user 2026-10-25: "the wheat is still in the desert which needs to be removed") --
            // the LANDFIRE desert the cacti, the birds and the snow all go by (TreeStream::desertAt, world metres)
            if (trees_.desertAt(float(wx), float(wz))) continue;
            // ...AND NOT ON A ROAD (user 2026-11-13, wild wheat standing on the asphalt: "remove wheat from the roads") --
            // the OSM roads' paved half width and a metre more, as the flowers and grass keep off it (ClipGround::onRoad)
            if (clip_.onRoad(wx, wz, 1.0)) continue;
            const float g = lifeGroundM(lx, lz);
            const float sl = std::max(std::max(std::fabs(lifeGroundM(lx + 0.5f, lz) - g), std::fabs(lifeGroundM(lx - 0.5f, lz) - g)),
                                      std::max(std::fabs(lifeGroundM(lx, lz + 0.5f) - g), std::fabs(lifeGroundM(lx, lz - 0.5f) - g)));
            if (sl > 0.35f) continue;
            bool inside = false;
            for (const Solid &so : block) {
                const float dx = so.cx - lx, dz = so.cz - lz, rr = std::max(so.hx, so.hz) + 0.3f;
                if (dx * dx + dz * dz < rr * rr) { inside = true; break; }
            }
            if (inside) continue;
            Crop c;
            c.wx = wx, c.wz = wz, c.y = g;
            c.model = int((ph >> 40) % uint64_t(kCropModels)), c.turn = int((ph >> 44) & 3u);
            c.wild = true, c.key = key;
            fresh.push_back(c);
            want.insert(key);
        }
    }
    bool changed = false;
    for (size_t i = 0; i < crops_.size();) {
        if (crops_[i].wild && !want.count(crops_[i].key)) {
            crops_.erase(crops_.begin() + std::ptrdiff_t(i));
            changed = true;
            continue;
        }
        ++i;
    }
    for (const Crop &c : fresh) crops_.push_back(c), changed = true;
    const int wildN = int(want.size());
    if (changed) {
        cropDirty_ = true;
        static double saidMs = -1e18;
        if (simMs_ - saidMs > 5000.0) {
            saidMs = simMs_;
            std::printf("v2: wild wheat -- %d plant(s) standing within %.0f m%c", wildN, double(kWildR), 10);
            std::fflush(stdout);
        }
    }
}

void ForestApp::tickCrops(bool growAll) {
    if (cropModel_[0] < 0 || !clip_.ok) return;
    tickWild();   // (the wild patches round you -- see Crop)
    cropsGrown_.clear();
    clip_.growSeeds(&cropsGrown_, growAll);
    if (!cropsGrown_.empty()) {
        const WalkWorld ww = walkWorld();
        for (const Vec3 &p : cropsGrown_) {
            Crop c;
            c.wx = clip_.originX + double(p.x), c.wz = clip_.originZ + double(p.z);
            c.y = walkGroundM(ww, p.x, p.z);   // ON the turned earth: nothing floats
            const uint32_t h = uint32_t(int64_t(std::floor(c.wx * 10.0)) * 73856093) ^ uint32_t(int64_t(std::floor(c.wz * 10.0)) * 19349663);
            c.model = int(h % uint32_t(kCropModels)), c.turn = int((h >> 8) & 3u);
            if (int(crops_.size()) >= kCropSlots) {   // (full: a wild plant gives way first, else the oldest of yours)
                auto w = std::find_if(crops_.begin(), crops_.end(), [](const Crop &q) { return q.wild; });
                crops_.erase(w != crops_.end() ? w : crops_.begin());
            }
            crops_.push_back(c);
        }
        cropDirty_ = true;
        std::printf("v2: %zu seed(s) grew into wheat -- %zu standing%c", cropsGrown_.size(), crops_.size(), 10);
        std::fflush(stdout);
    }
    if (clip_.originX != cropOx_ || clip_.originZ != cropOz_) cropDirty_ = true;   // (a moved origin: drawn again where they stand)
    // IN THE WIND (user 2026-10-17: "make the wheat subject to wind"): with [L]'s wind box on, every plant is drawn again
    // each frame, bent; off, only when something changed (and straight)
    const bool sway = opt_.swayOn && trees_.ok;
    const bool animate = sway && !crops_.empty();
    const bool settle = !animate && cropSwayed_;   // (the wind box just went off: one straight draw)
    cropSwayed_ = animate;
    if (!cropDirty_ && !animate && !settle) return;
    cropDirty_ = false;
    cropOx_ = clip_.originX, cropOz_ = clip_.originZ;
    cropClock_ = simMs_ * 0.001;
    // THE WIND: the prevailing one's heading and speed, and at each plant the shared gust (TreeStream::gustAt -- the
    // trees, the grass and the reeds lean by the same field, so a gust crossing a field of wheat moves it with them)
    Vec3 wv = sway ? windField().prevailing() : Vec3(0.0f, 0.0f, 0.0f);
    wv.y = 0.0f;
    const float speed = std::sqrt(wv.x * wv.x + wv.z * wv.z);
    const float ux = speed > 1e-3f ? wv.x / speed : 1.0f, uz = speed > 1e-3f ? wv.z / speed : 0.0f;
    const float reach = std::clamp(0.10f + 0.03f * speed, 0.0f, 0.32f);   // the plant's lean, metres a metre, in a full gust
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const int n = int(crops_.size());
    // WHICH PLANT EACH SLOT DREW LAST TIME (user 2026-11-02: "WHEN HITTING the wheat, the wheat glitches out"): the slots
    // are the list's ORDER, and a harvest erases from the middle of it (so does an eviction, and the wild patches coming
    // and going) -- every plant after it moved into the slot of the one before, and the tracer read that as each of them
    // jumping and turning across the field in one frame (place() / the derived turn), which Ray Reconstruction smeared.
    // A slot handed a DIFFERENT plant is hidden and shown again in the same frame: no history, nothing to smear.
    static std::vector<uint64_t> slotWho;
    if (slotWho.size() != size_t(kCropSlots)) slotWho.assign(size_t(kCropSlots), 0);
    for (int i = 0; i < kCropSlots && (i < n || i < cropShown_); ++i) {
        if (i < n) {
            const Crop &c = crops_[size_t(i)];
            const int k = c.model;
            const uint64_t who = c.key ? c.key
                                       : ((uint64_t(int64_t(std::llround(c.wx * 10.0))) << 32) ^
                                          uint64_t(uint32_t(int32_t(std::llround(c.wz * 10.0))))) | 1u;
            if (slotWho[size_t(i)] != who) {
                for (int b = 0; b < kCropBands; ++b)
                    world_.publishProp(kCropSlot0 + i * kCropBands + b, false, cropBand_[0][b], cropBandSx_[0][b],
                                       cropBandSy_[0][b], cropBandSz_[0][b], pos_, Vec3(1, 0, 0), Vec3(0, 1, 0),
                                       Vec3(0, 0, 1), false);
                slotWho[size_t(i)] = who;
            }
            const Vec3 r0(kC[c.turn], 0.0f, kS[c.turn]);
            // ITS LEAN: the gust here, the plant's own flutter on it, a little swirl across the wind
            float la = 0.0f, lc = 0.0f;
            if (sway) {
                const uint32_t h = uint32_t(int64_t(std::floor(c.wx * 10.0)) * 73856093) ^ uint32_t(int64_t(std::floor(c.wz * 10.0)) * 19349663);
                const float hf = float(h & 1023u) / 1023.0f;
                const float g = trees_.gustAt(c.wx, c.wz);
                const float f = std::sin(float(cropClock_) * (2.2f + 1.4f * hf) + 6.2831853f * hf);
                la = reach * g * (0.78f + 0.22f * f);
                lc = 0.12f * reach * g * std::sin(float(cropClock_) * (1.3f + 0.9f * hf) + 3.1f * hf);
            }
            const float lx = ux * la - uz * lc, lz = uz * la + ux * lc;   // metres a metre, world x / z
            // ...BENT IN ITS BANDS (the reeds' rule): band b of n leans 2(b + 0.5)/n of it -- little at the foot, most at
            // the ear -- and stands on the top of the band under it, so the stalk curves rather than tipping as a rod.
            // Its foot ONE VOXEL into the bed, as a campfire's logs are.
            Vec3 base(float(c.wx - cropOx_), c.y - VOXEL_M, float(c.wz - cropOz_));
            for (int b = 0; b < kCropBands; ++b) {
                const float bl = 2.0f * (float(b) + 0.5f) / float(kCropBands);
                Vec3 u(lx * bl, 1.0f, lz * bl);
                u = normalize(u);
                Vec3 r = r0 - u * dot(r0, u);
                r = normalize(r);
                const Vec3 in = cross(r, u);
                const float hM = float(cropBandH_[k][b]) * VOXEL_M;
                const Vec3 mid = base + u * (0.5f * hM);
                world_.publishProp(kCropSlot0 + i * kCropBands + b, true, cropBand_[k][b], cropBandSx_[k][b], cropBandSy_[k][b],
                                   cropBandSz_[k][b], mid, r, u, in, false);
                base = base + u * hM;
            }
        } else {
            for (int b = 0; b < kCropBands; ++b)
                world_.publishProp(kCropSlot0 + i * kCropBands + b, false, cropBand_[0][b], cropBandSx_[0][b], cropBandSy_[0][b],
                                   cropBandSz_[0][b], pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
            slotWho[size_t(i)] = 0;
        }
    }
    world_.flushFlyerInstances();
    cropShown_ = n;
}

// WHICH GROWN PLANT THE CROSSHAIR IS ON: the eye's ray against each one's box, the nearest within reach
int ForestApp::cropUnderCrosshair(float reachM) const {
    if (crops_.empty() || cropModel_[0] < 0) return -1;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    int best = -1;
    float bestT = reachM;
    for (size_t i = 0; i < crops_.size(); ++i) {
        const Crop &c = crops_[i];
        const int k = c.model;
        const float hx = 0.5f * float(std::max(cropSx_[k], cropSz_[k])) * VOXEL_M, hy = 0.5f * float(cropSy_[k]) * VOXEL_M;
        const Vec3 mid(float(c.wx - ox), c.y + hy - VOXEL_M, float(c.wz - oz));   // (as tickCrops draws it)
        const float lo[3] = {mid.x - hx, mid.y - hy, mid.z - hx}, hi[3] = {mid.x + hx, mid.y + hy, mid.z + hx};
        const float o[3] = {eye.x, eye.y, eye.z}, d[3] = {dir.x, dir.y, dir.z};
        float t0 = 0.0f, t1 = bestT;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            if (fabsf(d[a]) < 1e-6f) {
                if (o[a] < lo[a] || o[a] > hi[a]) hit = false;
                continue;
            }
            float ta = (lo[a] - o[a]) / d[a], tb = (hi[a] - o[a]) / d[a];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) hit = false;
        }
        if (hit && t0 < bestT) bestT = t0, best = int(i);
    }
    return best;
}

// LMB ON A GROWN PLANT: IT CRUMBLES (user 2026-10-17: "when the player left clicks on the wheat, it crumbles into chunks
// like the fellen trees") -- the plant's own voxels become one body where it stood, broken by the felled trees' shatter
// (World::shatterFelled, the wild wheat's kWheatChunkVox pieces); every piece carries Debris::wheat, so taking it in
// pays WHEAT VOXELS (user: "we're going to introduce wheat voxels") -- the bread's and the seeds'. Nothing else comes out
// (no seed: "dont have wheat drop seeds, just wheat"); the bed under a farmed one is bare turned earth, to sow again.
bool ForestApp::harvestCrop() {
    const int i = cropUnderCrosshair(4.0f);
    if (i < 0) return false;
    const Crop c = crops_[size_t(i)];
    crops_.erase(crops_.begin() + i);
    cropDirty_ = true;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 at(float(c.wx - ox), c.y + 0.15f, float(c.wz - oz));
    int made = 0, body = -1;
    {
        // THE PLANT AS A BODY: a cube n on a side (spawnDebris' layout, y up), the plant's voxels in it in the game's ids
        // (its whole model's table), standing as it stood -- its foot a voxel into the bed
        const int k = c.model;
        const VoxModel &vm = cropVox_[k];
        const int n = std::max(vm.sx, std::max(vm.sy, vm.sz));
        std::vector<uint8_t> vol(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        const int x0 = (n - vm.sx) / 2, z0 = (n - vm.sy) / 2;
        for (int zv = 0; zv < vm.sz; ++zv)
            for (int yv = 0; yv < vm.sy; ++yv)
                for (int xv = 0; xv < vm.sx; ++xv)
                    if (const uint8_t e = vm.at(xv, yv, zv))
                        vol[size_t(xv + x0) + size_t(yv + z0) * size_t(n) + size_t(zv) * size_t(n) * size_t(n)] =
                            world_.flyerId(cropModel_[k], int(e));
        const Vec3 centre(at.x, c.y - VOXEL_M + 0.5f * float(n) * VOXEL_M, at.z);
        const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
        if (physics_.available())
            body = world_.spawnDebris(physics_, vol, n, centre, kNoVel, kNoVel, simMs_, float(c.turn) * 1.5707963f, nullptr,
                                      uint8_t(kDebrisSoft), kAbsorbNever, world_.flyerMatBase(cropModel_[k]), /*severed=*/false);
        if (body >= 0) {
            world_.markWheat(body);   // (before the shatter: the pieces inherit it)
            world_.setFellWhy("a harvest");
            made = world_.shatterFelled(physics_, body, simMs_, kWheatChunkVox);
        }
    }
    // (NO SEED any more -- user 2026-10-17: "dont have wheat drop seeds, just wheat": the seeds are crafted of wheat voxels)
    if (c.wild) wildTaken_.insert(c.key);   // (a wild plant stays gone this session)
    toolSfx_.soil();
    std::printf("v2: wheat harvested at world (%.1f, %.1f) -- %s, %zu standing%c", c.wx, c.wz,
                body < 0 ? "NO BODY (physics?)" : made > 0 ? "crumbling" : "whole for now (a tree is coming apart)", crops_.size(), 10);
    std::fflush(stdout);
    return true;
}

// -- A REED HIT DOWN LIKE THE WHEAT (user 2026-10-18: "let the reeds in the water able to be hit down like the wheat"
//    + "make it count towards wheat voxels", then the fix: "when I hit a reed, it teleports to a new location ... takes
//    chunks from another reed. make sure the distances are measured to determine whether they will be connected as
//    one") -- the first stem voxel under the crosshair (TreeStream::reedUnderRay, voxel by voxel, placed as drawn),
//    the reed joined to it (26-way) out of its bed, and harvestCrop's crumble on THOSE voxels where they stood: one
//    body in the bed's own colours, marked wheat before the shatter so every piece is, absorbed as wheat (kVkWheat).
//    The rest of the bed stands; a bed with nothing left is gone this session, as a harvested wild plant is.
bool ForestApp::cutReed() {
    if (!trees_.ok || !clip_.ok) return false;
    const TreeStream::ReedHit rh = trees_.reedUnderRay(player_.eyePosition(), forward(), 4.0f);
    if (!rh.hit) return false;
    const TreeStream::ReedTaken rt = trees_.cutReed(world_, rh);
    if (!rt.ok || rt.baseModel < 0) return false;
    const VoxModel &vm = rt.vox;
    int made = 0, body = -1;
    {
        const int n = std::max(vm.sx, std::max(vm.sy, vm.sz));
        std::vector<uint8_t> vol(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        const int x0 = (n - vm.sx) / 2, z0 = (n - vm.sy) / 2;
        for (int zv = 0; zv < vm.sz; ++zv)
            for (int yv = 0; yv < vm.sy; ++yv)
                for (int xv = 0; xv < vm.sx; ++xv)
                    if (const uint8_t e = vm.at(xv, yv, zv))
                        vol[size_t(xv + x0) + size_t(yv + z0) * size_t(n) + size_t(zv) * size_t(n) * size_t(n)] =
                            world_.flyerId(rt.baseModel, int(e));
        const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
        if (physics_.available())
            body = world_.spawnDebris(physics_, vol, n, rt.centre, kNoVel, kNoVel, simMs_, float(rt.turn) * 1.5707963f, nullptr,
                                      uint8_t(kDebrisSoft), kAbsorbNever, world_.flyerMatBase(rt.baseModel), /*severed=*/false);
        if (body >= 0) {
            // STRING, NOT WHEAT (user 2026-10-18: "make reeds count towards string voxels") -- a reed's fibre is the
            // bow's string; marked before the shatter, so the pieces inherit it (and come apart on the click, as wheat did)
            world_.markString(body);
            world_.setFellWhy("a reed cut");
            made = world_.shatterFelled(physics_, body, simMs_, kWheatChunkVox);
        }
    }
    toolSfx_.soil();
    std::printf("v2: reed cut (%d voxels, %s) at local (%.1f, %.1f, %.1f), struck %.2f m off -- %s%c", rt.voxels,
                rt.bedGone ? "its bed now empty" : "its bed still standing", double(rt.centre.x), double(rt.centre.y),
                double(rt.centre.z), double(rh.t),
                body < 0 ? "NO BODY (physics?)" : made > 0 ? "crumbling into string" : "whole for now (a tree is coming apart)", 10);
    std::fflush(stdout);
    return true;
}

// -- A LILY PAD BROKEN AND ABSORBED (user 2026-10-18: "let the lillypads be broken and absorbed as well") -- the pad under
//    the crosshair (LakeLife::padUnderRay, its leaf's disc), and harvestCrop's crumble on its voxels where it lay: one
//    body in its own colours, marked FOLIAGE before the shatter so every piece is (a leaf is foliage -- the E menu's
//    "foliage", what seeds were once made of), absorbed as foliage voxels. Its site stays empty this session.
bool ForestApp::breakLilyPad() {
    const LakeLife::PadHit ph = lake_.padUnderRay(player_.eyePosition(), forward(), 4.0f);
    if (ph.i < 0) return false;
    const LakeLife::PadTaken pt = lake_.breakPad(ph.i);
    if (!pt.ok || !pt.vox || pt.model < 0) return false;
    const VoxModel &vm = *pt.vox;
    int made = 0, body = -1;
    {
        const int n = std::max(vm.sx, std::max(vm.sy, vm.sz));
        std::vector<uint8_t> vol(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        const int x0 = (n - vm.sx) / 2, z0 = (n - vm.sy) / 2;
        for (int zv = 0; zv < vm.sz; ++zv)
            for (int yv = 0; yv < vm.sy; ++yv)
                for (int xv = 0; xv < vm.sx; ++xv)
                    if (const uint8_t e = vm.at(xv, yv, zv))
                        vol[size_t(xv + x0) + size_t(yv + z0) * size_t(n) + size_t(zv) * size_t(n) * size_t(n)] =
                            world_.flyerId(pt.model, int(e));
        // the leaf on the water as it lay: the cube's floor at the water line, its middle over the pad's
        const Vec3 centre(pt.at.x, pt.at.y + 0.5f * float(n) * VOXEL_M, pt.at.z);
        const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
        if (physics_.available())
            body = world_.spawnDebris(physics_, vol, n, centre, kNoVel, kNoVel, simMs_, pt.th, nullptr, uint8_t(kDebrisSoft),
                                      kAbsorbNever, world_.flyerMatBase(pt.model), /*severed=*/false);
        if (body >= 0) {
            world_.markFoliage(body);   // (before the shatter: the pieces inherit it)
            world_.setFellWhy("a lily pad broken");
            made = world_.shatterFelled(physics_, body, simMs_, kWheatChunkVox);
        }
    }
    toolSfx_.soil();
    std::printf("v2: lily pad broken at local (%.1f, %.1f, %.1f), struck %.2f m off -- %s%c", double(pt.at.x), double(pt.at.y),
                double(pt.at.z), double(ph.t), body < 0 ? "NO BODY (physics?)" : made > 0 ? "crumbling into foliage" : "whole for now", 10);
    std::fflush(stdout);
    return true;
}

// -- THE HENS' EGGS (user 2026-10-17) -- see Egg in ui/app_room.inl ---------------------------------------------------
void ForestApp::loadEggs() {
    // AN EGG, 3 x 3 across and 4 tall (the hens are drawn at twice life, so is the egg): round in plan, its widest a
    // little under the middle, a darker fleck or two on the cream shell
    VoxModel vm;
    vm.sx = 3, vm.sy = 3, vm.sz = 4;   // (z up, as a .vox)
    vm.m.assign(size_t(vm.sx * vm.sy * vm.sz), 0);
    vm.pal[0] = {236, 222, 196, 255};   // the shell
    vm.pal[1] = {214, 190, 152, 255};   // ...a fleck
    vm.pal[2] = {246, 238, 222, 255};   // ...the light on its crown
    auto set = [&](int x, int y, int z, uint8_t c) { vm.m[size_t(x + y * vm.sx + z * vm.sx * vm.sy)] = c; };
    for (int z = 0; z < 4; ++z)
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x) {
                const bool corner = (x != 1) && (y != 1);
                if (z == 3 && (x != 1 || y != 1)) continue;   // the narrow end: one voxel
                if (corner && z != 1) continue;               // the widest row keeps its corners
                set(x, y, z, z == 3 ? 3 : 1);
            }
    set(0, 1, 1, 2);
    set(2, 0, 1, 2);
    set(1, 2, 2, 2);
    eggModel_ = world_.addFlyerModel(vm, "hen's egg", &eggSx_, &eggSy_, &eggSz_, false, 0, false);
    std::printf("  eggs     a hen lays every %.0f-%.0f s, an egg hatches in %.0f s, a chick grows up in %.0f s%c",
                double(Bunnies::kLayMinSec), double(Bunnies::kLayMaxSec), kEggHatchMs * 0.001, double(Bunnies::kChickGrowSec), 10);
}

void ForestApp::layEgg(const Vec3 &at) {
    if (eggModel_ < 0) return;
    Egg e;
    e.wx = (clip_.ok ? clip_.originX : 0.0) + double(at.x);
    e.wz = (clip_.ok ? clip_.originZ : 0.0) + double(at.z);
    e.y = at.y;
    e.laidMs = simMs_;
    e.turn = int(uint32_t(std::floor(e.wx * 10.0) * 31.0 + std::floor(e.wz * 10.0)) & 3u);
    if (int(eggs_.size()) >= kEggSlots) eggs_.erase(eggs_.begin());   // (the oldest goes)
    eggs_.push_back(e);
    eggDirty_ = true;
    std::printf("v2: a hen laid an egg at world (%.1f, %.1f) -- %zu eggs%c", e.wx, e.wz, eggs_.size(), 10);
    std::fflush(stdout);
}

void ForestApp::tickEggs(bool hatchAll) {
    if (eggModel_ < 0) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // HATCHED: a chick where the egg was, the egg gone -- or, every chick of the farm in use, it waits
    for (size_t i = 0; i < eggs_.size();) {
        const Egg &e = eggs_[i];
        if (!hatchAll && simMs_ - e.laidMs < kEggHatchMs) {
            ++i;
            continue;
        }
        const float x = float(e.wx - ox), z = float(e.wz - oz);
        if (!bunnies_.hatchChick(x, z, [this](float qx, float qz) { return lifeGroundM(qx, qz); })) {
            ++i;
            continue;
        }
        std::printf("v2: an egg hatched at world (%.1f, %.1f) -- a chick%c", e.wx, e.wz, 10);
        std::fflush(stdout);
        eggs_.erase(eggs_.begin() + std::ptrdiff_t(i));
        eggDirty_ = true;
    }
    if (ox != eggOx_ || oz != eggOz_) eggDirty_ = true;
    if (!eggDirty_) return;
    eggDirty_ = false;
    eggOx_ = ox, eggOz_ = oz;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const int n = int(eggs_.size());
    for (int i = 0; i < kEggSlots && (i < n || i < eggShown_); ++i) {
        if (i < n) {
            const Egg &e = eggs_[size_t(i)];
            const Vec3 r(kC[e.turn], 0.0f, kS[e.turn]), u(0.0f, 1.0f, 0.0f), in(-kS[e.turn], 0.0f, kC[e.turn]);
            const Vec3 mid(float(e.wx - ox), e.y + 0.5f * float(eggSy_) * VOXEL_M, float(e.wz - oz));   // on the ground
            world_.publishProp(kEggSlot0 + i, true, eggModel_, eggSx_, eggSy_, eggSz_, mid, r, u, in, false);
        } else {
            world_.publishProp(kEggSlot0 + i, false, eggModel_, eggSx_, eggSy_, eggSz_, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0),
                               Vec3(0, 0, 1), false);
        }
    }
    world_.flushFlyerInstances();
    eggShown_ = n;
}

// -- PULLING UP A CARROT (user 2026-10-20: "have it where when the player left clicks the carrot, the player picks it
//    up") -- the one under the crosshair within the hand's reach (TreeStream::takeCarrot) comes out of the ground and
//    pops up as a DROP of the carrot food -- root and all -- which comes to you on the drops' own absorb, as the cooked
//    steak off a campfire does. True when the click was the carrot's.
// ...AND AN ONION THE SAME WAY (user 2026-10-20: "apply all the mechanics to the onion as you did the carrot") --
// takeVeg says which it was, and that food is the drop. EATEN as every food is (the right button held, the bites off
// the model, one health and one hunger a mouthful -- user: "let the carrot restore one health/damage point").
bool ForestApp::pickCarrot() {
    if (!clip_.ok) return false;
    Vec3 at;
    const int veg = trees_.takeVeg(world_, pos_, forward(), kLifeReachM, &at);
    if (veg < 0) return false;
    // (a forest-floor APPLE is the tree apple's food -- user 2026-11-21: "let the player pick up the apple by right clicking")
    const int tool = veg == TreeStream::kVegOnion ? onionTool_ : veg == TreeStream::kVegApple ? appleTool_ : carrotTool_;
    rmbUsed_ = true;   // (the right button's press is the pickup's -- no bite of what is in the hand, no bow drawn)
    // ...AND IT COMES TO YOUR HAND SMOOTHLY (user 2026-10-20: "have the pop out transition be smooth instead of jerky
    // like it currently is"): it was tossed up 1.6 m/s from 40 cm over where it stood, fell back under gravity and was
    // then snatched to you. Now it is taken as a picked fruit is (Drops::grabFrom): from where it stood, its own middle,
    // straight onto the pickup's eased curve to your chest -- no jump, no fall, no snatch.
    // ...AND NOW IT RISES AND WAITS (user 2026-10-21: "when the person left clicks, it currently just picks up the item
    // and goes straight to the inventory. I just want the carrot to levitate above the ground when the person left clicks
    // it. then the player can pick it up (absorb it)"): Drops::liftOut -- eased up out of the ground onto a dropped
    // item's hover over where it stood, then absorbed as any floating drop is, once you are within kPickupM
    if (tool >= 0) {
        const Tool &t = held_.tool(tool);
        if (!t.models.empty())
            drops_.liftOut(tool, t.models[0], t.sx, t.sy, t.sz, at + Vec3(0.0f, 0.5f * float(t.sy) * VOXEL_M, 0.0f), at.y);
    }
    toolSfx_.uiHover();
    std::printf("v2: picked up %s at (%.1f, %.1f, %.1f)%c",
                veg == TreeStream::kVegOnion ? "an onion" : veg == TreeStream::kVegApple ? "an apple" : "a carrot", at.x, at.y, at.z, 10);
    std::fflush(stdout);
    return true;
}

// -- A COUPLE'S HEARTS (user 2026-10-17) -- see Heart in ui/app_room.inl ----------------------------------------------

void ForestApp::loadHearts() {
    // THE HEART, row by row from the top: two lobes, a full body, narrowing to its point. One voxel thick; it is
    // turned to face you as it rises (tickHearts), so it is never seen edge-on.
    static const char *kRows[5] = {".X.X.", "XXXXX", "XXXXX", ".XXX.", "..X.."};
    VoxModel vm;
    vm.sx = 5, vm.sy = 1, vm.sz = 5;   // (z up, as a .vox)
    vm.m.assign(size_t(vm.sx * vm.sy * vm.sz), 0);
    vm.pal[0] = {222, 34, 62, 255};    // the red
    vm.pal[1] = {184, 22, 48, 255};    // ...its shadowed edge
    vm.pal[2] = {255, 150, 172, 255};  // ...the highlight on the left lobe
    for (int r = 0; r < 5; ++r)
        for (int x = 0; x < 5; ++x) {
            if (kRows[r][x] != 'X') continue;
            const int z = 4 - r;
            uint8_t c = 1;
            if ((r == 0 && x == 1) || (r == 1 && x == 1)) c = 3;               // the shine
            else if (x == 4 || (r >= 3 && (x == 3 || r == 4))) c = 2;          // the right and lower edge in shadow
            vm.m[size_t(x + z * vm.sx * vm.sy)] = c;
        }
    heartModel_ = world_.addFlyerModel(vm, "couple's heart", &heartSx_, &heartSy_, &heartSz_, false, 0, false);
    std::printf("  hearts   a buck and his doe within %.0f m give off hearts every %.1f-%.1f s%c", double(Bunnies::kHeartM),
                double(Bunnies::kHeartMinSec), double(Bunnies::kHeartMaxSec), 10);
}

void ForestApp::addHeart(const Vec3 &p) {
    // NO HEARTS (user 2026-10-18: "remove the hearts from the buck and deer"): the couples still pair up and keep
    // together; nothing floats up off them any more
    constexpr bool kDeerHearts = false;
    if (!kDeerHearts || heartModel_ < 0) return;
    if (int(hearts_.size()) >= kHeartSlots) hearts_.erase(hearts_.begin());
    Heart h;
    h.at = p;
    h.bornMs = simMs_;
    h.phase = float(hearts_.size()) * 1.9f + float(std::fmod(simMs_ * 0.001, 6.283));
    hearts_.push_back(h);
    static bool said = false;   // (the session's first, so a log shows the couples are meeting)
    if (!said) {
        said = true;
        std::printf("v2: a deer couple's first heart, at (%.1f, %.1f, %.1f)\n", p.x, p.y, p.z);
        std::fflush(stdout);
    }
}

void ForestApp::tickHearts() {
    if (heartModel_ < 0) return;
    while (!hearts_.empty() && simMs_ - hearts_.front().bornMs >= kHeartLifeMs) hearts_.erase(hearts_.begin());
    const int n = int(hearts_.size());
    if (n == 0 && heartShown_ == 0) return;
    const Vec3 eye = player_.eyePosition();
    for (int i = 0; i < kHeartSlots && (i < n || i < heartShown_); ++i) {
        if (i < n) {
            const Heart &h = hearts_[size_t(i)];
            const float t = float((simMs_ - h.bornMs) * 0.001);
            const Vec3 mid(h.at.x + 0.18f * sinf(t * 3.1f + h.phase), h.at.y + kHeartRiseMps * t, h.at.z);
            // FACING YOU: its flat side (the model's y) turned toward the eye, upright
            Vec3 in(eye.x - mid.x, 0.0f, eye.z - mid.z);
            in = lengthSq(in) > 1e-6f ? normalize(in) : Vec3(0.0f, 0.0f, 1.0f);
            const Vec3 u(0.0f, 1.0f, 0.0f), r(in.z, 0.0f, -in.x);
            world_.publishProp(kHeartSlot0 + i, true, heartModel_, heartSx_, heartSy_, heartSz_, mid, r, u, in, false);
        } else {
            world_.publishProp(kHeartSlot0 + i, false, heartModel_, heartSx_, heartSy_, heartSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1), false);
        }
    }
    world_.flushFlyerInstances();
    heartShown_ = n;
}

bool ForestApp::cropNear(const Vec3 &at, float rM) const {
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (const Crop &c : crops_) {
        const float dx = float(c.wx - ox) - at.x, dz = float(c.wz - oz) - at.z;
        if (dx * dx + dz * dz <= rM * rM) return true;
    }
    return false;
}

// RMB WITH A RAW STEAK ON A CAMPFIRE: one steak off the pile, laid on the fire (user 2026-10-15)
bool ForestApp::placeSteakOnFire() {
    const int t = held_.selected();
    if (steakTool_ < 0 || t != steakTool_ || !held_.tool(t).carried || campfireCookModels_.empty()) return false;
    int i = campfireUnderCrosshair(4.0f);
    if (i < 0) return false;
    rmbUsed_ = true;   // (the press is the fire's -- no bite)
    // ON THE PILE'S TOP (user 2026-12-07: "let me right click the top of the logs to put down the steak, there must be 2 logs
    // on top to put down steak"): any log of the pile clicked -- the steak goes on a TOP log (the one clicked, or the first
    // over the one clicked), and only when that top has a partner beside it on its layer: two logs up
    {
        const auto upOnLogs = [&](int k) {
            const Campfire &a = campfires_[size_t(k)];
            for (size_t j = 0; j < campfires_.size(); ++j)
                if (int(j) != k && campfires_[j].y < a.y - 0.1f && std::fabs(campfires_[j].wx - a.wx) < 0.6 &&
                    std::fabs(campfires_[j].wz - a.wz) < 0.6)
                    return true;
            return false;
        };
        int top = upOnLogs(i) ? i : -1;
        for (size_t j = 0; j < campfires_.size() && top < 0; ++j)
            if (campfires_[j].y > campfires_[size_t(i)].y + 0.1f && std::fabs(campfires_[j].wx - campfires_[size_t(i)].wx) < 0.6 &&
                std::fabs(campfires_[j].wz - campfires_[size_t(i)].wz) < 0.6)
                top = int(j);
        int mates = 0;
        if (top >= 0)
            for (size_t j = 0; j < campfires_.size(); ++j) {
                const Campfire &e = campfires_[j], &tl = campfires_[size_t(top)];
                if (int(j) != top && std::fabs(e.y - tl.y) < 0.15f && (e.turn & 1) == (tl.turn & 1) && std::fabs(e.wx - tl.wx) < 0.6 &&
                    std::fabs(e.wz - tl.wz) < 0.6)
                    ++mates;
            }
        if (top < 0 || mates < 1) {
            parrotNote_ = "lay two logs across the top to set the steak on";
            parrotNoteAtMs_ = simMs_;
            return true;
        }
        i = top;
    }
    if (!campfireLit(campfires_[size_t(i)].wx, campfires_[size_t(i)].wz)) {
        parrotNote_ = "light the log first -- strike the flint over it";
        parrotNoteAtMs_ = simMs_;
        return true;
    }
    if (campfires_[size_t(i)].steak) {
        parrotNote_ = "there is already a steak on the fire";
        parrotNoteAtMs_ = simMs_;
        return true;
    }
    if (gSteakFly) return true;   // (one already on its way)
    if (held_.consumeSelected() < 0) return true;
    // (...IT FLIES THERE -- gSteakFly: on the logs, cooking and sizzling, as it lands; no free slot to fly in: at once)
    if (int(campfires_.size()) < kCampfireSlots) {
        gSteakFly = true, gSteakFlyT0 = simMs_;
        gSteakFlyWX = campfires_[size_t(i)].wx, gSteakFlyWZ = campfires_[size_t(i)].wz, gSteakFlyY = campfires_[size_t(i)].y;
        std::printf("v2: steak on its way to campfire %d%c", i, 10);
        std::fflush(stdout);
        return true;
    }
    campfires_[size_t(i)].steak = true;
    campfires_[size_t(i)].steakAtMs = simMs_;
    campFrame_ = -1;
    if (gSizzleCue == -2) gSizzleCue = toolSfx_.loadCue(opt_.soundDir + "/nature/steak_sizzle.wav", kSizzleCueBase, 2);   // (gSizzleCue)
    if (gSizzleCue >= 0) toolSfx_.playCue(gSizzleCue);
    else toolSfx_.uiHover();
    std::printf("v2: steak on campfire %d%c", i, 10);
    std::fflush(stdout);
    return true;
}

// LMB ON A CAMPFIRE: IT BREAKS (user 2026-12-03: "when I left click the campfire, have it break into chunks like the trees for
// example, then gets absorbed by the player. the voxels that were use to make the campfire, return to the players
// inventory/crafting bench") -- was: it came back into the kit whole (user 2026-10-15). The slot shows its plain logs
// (no flame, no steak) and World::shatterFlyer breaks them into wood pieces that fall, then fly to the player and are taken
// (creditAbsorbed: a wood voxel each); the rest of the 100 kb of wood its recipe took (kCraftables' "campfire") goes
// straight back to the memory, so the whole of it returns. A steak on it goes back into the kit
bool ForestApp::pickUpCampfire() {
    const int i = campfireUnderCrosshair(4.0f);
    if (i < 0) return false;
    constexpr uint64_t kCampfireWood = 100000u;   // (= kCraftables' campfire row, {kVkWood} {100000u})
    const Campfire c = campfires_[size_t(i)];
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 r(kC[c.turn], 0.0f, kS[c.turn]), u(0.0f, 1.0f, 0.0f), in(-kS[c.turn], 0.0f, kC[c.turn]);
    const Vec3 mid(float(c.wx - ox), c.y + 0.5f * float(campSy_) * VOXEL_M - VOXEL_M, float(c.wz - oz));
    // ...BACK WHOLE NOW (user 2026-12-07: "when I press left click on the log it picks it up and puts it back in the
    // inventory"): the log itself into the kit (it piles -- HeldItem::stacks), not broken into wood -- the old way kept
    // under kLogShatters
    constexpr bool kLogShatters = false;
    int pieces = 0;
    uint64_t logVox = 0;
    if (kLogShatters) {
        world_.publishProp(kCampfireSlot0 + i, true, campfireModels_[0], campSx_, campSy_, campSz_, mid, r, u, in);   // (the logs alone)
        pieces = world_.shatterFlyer(physics_, kCampfireSlot0 + i, pos_, simMs_, kDebrisWood);
        for (uint8_t v : gCampPlainVox.m)
            if (v) ++logVox;
        if (pieces <= 0) logVox = 0;   // (nothing broke off: all of it straight back)
        world_.giveVox(kVkWood, kCampfireWood > logVox ? kCampfireWood - logVox : 0u);
    } else {
        // (...AND IT FLIES THERE -- gLogFlyDir: given as it lands; one still on its way lands first)
        if (gLogFlyDir == 1 && gLogFlyTool >= 0 && gLogFlyTool < held_.count()) held_.give(gLogFlyTool);
        if (gLogFlyDir) gCampSweep = 1;
        gLogFlyDir = 0;
        for (int k = 0; k < held_.count(); ++k)
            if (held_.tool(k).name && std::string(held_.tool(k).name) == "campfire") {
                gLogFlyDir = 1, gLogFlyTool = k, gLogFlyT0 = simMs_;
                const Vec3 pv[4] = {mid, r, u, in};
                for (int q = 0; q < 4; ++q) gLogFlyPile[q * 3] = pv[q].x, gLogFlyPile[q * 3 + 1] = pv[q].y, gLogFlyPile[q * 3 + 2] = pv[q].z;
                break;
            }
    }
    if (c.steak && steakTool_ >= 0) held_.give(steakTool_);
    campfireSetLit(c.wx, c.wz, false);
    campfires_.erase(campfires_.begin() + i);
    tracer_.resetHistory();   // (no ghost of the log taken -- see placeCampfire)
    // NOTHING FLOATS: a log that lay on this one comes down to the ground under it (it was the pile's top)
    for (Campfire &e : campfires_) {
        const float rest = campLogRestY(wideWalkWorld(8.0f), clip_, float(e.wx - ox), float(e.wz - oz), e.turn);
        if (e.y <= rest + 0.15f) continue;
        bool held = false;
        for (const Campfire &f : campfires_)
            if (&f != &e && f.y < e.y - 0.1f && std::fabs(f.wx - e.wx) < 0.6 && std::fabs(f.wz - e.wz) < 0.6) held = true;
        if (!held) e.y = rest;
    }
    if (i < 8)
        for (int k = i; k < 7; ++k) gCampFlameShown[k] = gCampFlameShown[k + 1];
    campFrame_ = -1;   // (tickCampfires draws the rest in their slots again, and hides the last)
    if (gLogFlyDir == 1) gLogFlyIdx = int(campfires_.size()), gLogFlyN = campfires_.size();   // (its flight in the slot freed)
    toolSfx_.pickedUp();
    if (kLogShatters)
        std::printf("v2: campfire broken -- %d wood pieces (%llu voxels) to the player, %llu wood straight back%s; %zu burning%c", pieces,
                    (unsigned long long)logVox, (unsigned long long)(kCampfireWood - logVox), c.steak ? ", the steak to the kit" : "",
                    campfires_.size(), 10);
    else
        std::printf("v2: log picked up whole into the kit%s; %zu placed%c", c.steak ? " (the steak too)" : "", campfires_.size(), 10);
    std::fflush(stdout);
    return true;
}

// A CAMPFIRE IN THE HAND IS A LIGHT, as the torch is (tickTorch): one bulb in the top of its flame -- the box's
// most upright axis, a couple of voxels down from its top end
void ForestApp::publishHeldCampfireLight(const HeldXform &hx, bool drawn) {
    const int t = held_.selected();
    if (!drawn || t < 0 || t >= held_.count() || !held_.tool(t).carried) return;
    // ...AND THE TORCH IN THE RIGHT HAND (user 2026-10-26: "put the torch in the inventory ... make sure its animated as
    // well"), its flame lit as the left hand's is (tickTorch: the ember's strength, three voxels down from the top)
    const bool torch = t == torchTool_;
    if (!torch) return;   // (THE LOG IN THE HAND IS NOT LIT -- user 2026-12-07; was: the campfire in the hand lit too)
    const Tool &tl = held_.tool(t);
    const Vec3 col[3] = {Vec3(hx.m[0], hx.m[3], hx.m[6]), Vec3(hx.m[1], hx.m[4], hx.m[7]), Vec3(hx.m[2], hx.m[5], hx.m[8])};
    const int sz3[3] = {tl.sx, tl.sy, tl.sz};
    int ax = 1;
    float best = -1.0f;
    for (int a = 0; a < 3; ++a) {
        const float len = std::sqrt(col[a].x * col[a].x + col[a].y * col[a].y + col[a].z * col[a].z);
        const float k = len > 0.0f ? fabsf(col[a].y) / len : 0.0f;
        if (k > best) best = k, ax = a;
    }
    const Vec3 mid = Vec3(hx.tx, hx.ty, hx.tz) + col[0] * (0.5f * float(sz3[0])) + col[1] * (0.5f * float(sz3[1])) +
                     col[2] * (0.5f * float(sz3[2]));
    const float up = col[ax].y >= 0.0f ? 1.0f : -1.0f;
    const Vec3 flame = mid + col[ax] * (up * (0.5f * float(sz3[ax]) - (torch ? 3.0f : 2.5f)));
    if (tracer_.bulbs.size() >= size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - 1);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    tracer_.bulbs.push_back(flame);
    tracer_.bulbGain.push_back(torch ? kSparkLightGain : kCampHeldLightGain);
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all fire, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// THE FLINT AND STEEL'S SPARK LIGHTS, as the torch's flame does (user 2026-10-26: "the spark voxel on the flint and steel
// isnt emitting light like the torch voxels"): the spark material only draws the voxel bright -- the light is a bulb, at
// the spark's own voxel on each strike frame it is out (flintSparkAt_), the torch's strength
void ForestApp::publishHeldFlintLight(const HeldXform &hx, bool drawn) {
    const Vec3 col[3] = {Vec3(hx.m[0], hx.m[3], hx.m[6]), Vec3(hx.m[1], hx.m[4], hx.m[7]), Vec3(hx.m[2], hx.m[5], hx.m[8])};
    // THE WHITE PIECE, WHERE IT IS BETWEEN ITS KEYS (see gFlintSmoothBase): the strike's clock as heldDrawModel's, but the
    // fraction kept -- at a whole step it is exactly the key's place, so the sparks still leave from the end of its stroke
    {
        const bool show = drawn && gFlintSmoothWhite >= 0 && gFlintWhiteN >= 2 && held_.ready() && held_.drawnTool() == flintTool_;
        if (show) {
            const double u = flintStriking_ ? std::max(0.0, simMs_ - flintStrikeAtMs_) / (kFlintFrameMs * kFlintSlow) : 0.0;
            const int f0 = int(std::fmod(std::floor(u), double(gFlintWhiteN))), f1 = (f0 + 1) % gFlintWhiteN;
            const float t = float(u - std::floor(u));
            float d[3];
            for (int k = 0; k < 3; ++k)
                d[k] = gFlintWhiteAt[f0][k] + (gFlintWhiteAt[f1][k] - gFlintWhiteAt[f0][k]) * t - gFlintWhiteAt[0][k];
            const Vec3 w = col[0] * d[0] + col[1] * d[1] + col[2] * d[2];
            world_.setLinePieceInstance(kFlintWhiteSlot, gFlintSmoothWhite, hx.m, hx.tx + w.x, hx.ty + w.y, hx.tz + w.z, true,
                                        /*inWorld*/ view_ != 0);
            world_.flushLinePieces(kLinePieceInstances);
            gFlintWhiteShown = true;
        } else if (gFlintWhiteShown) {
            world_.setLinePieceInstance(kFlintWhiteSlot, -1, nullptr, 0.0f, 0.0f, 0.0f, false, false);
            world_.flushLinePieces(kLinePieceInstances);
            gFlintWhiteShown = false;
        }
    }
    auto sparkPoint = [&](int f) {
        const std::array<float, 4> &sp = flintSparkAt_[size_t(f)];
        return Vec3(hx.tx, hx.ty, hx.tz) + col[0] * sp[0] + col[1] * sp[1] + col[2] * sp[2];
    };
    // ...AND IT FLIES OFF, DOWN TO THE GROUND (user 2026-10-26: "observe where the spark is on the flint and steel...
    // detect it, then create your own using the same positings except have the spark continue downwards onto the
    // terrain"): on the strike frame (the white piece at the end of its stroke -- flintSparkAt_; the file's own spark is
    // gone, user 2026-10-26), a few embers from the white piece -- thrown a little forward and out the way the steel
    // strikes, falling under the one gravity onto the ground under it (Particles::fallingEmber)
    // ...ON EVERY CYCLE (user 2026-10-27: "when using the flint and steel. sparks dont come off on every cycle"): once a
    // STRIKE -- the cycle counted off flintStrikeAtMs_ -- as soon as its time passes the first spark frame, whether or not a
    // drawn frame landed on that frame (a slow frame stepped over it and the strike threw nothing); and the embers' band
    // hands its oldest over when every one is still in the air (Particles::fallingEmber)
    const int nf = int(flintFrames_.size());
    int sparkF = -1;
    for (int f = 0; f < nf && f < int(flintSparkAt_.size()) && sparkF < 0; ++f)
        if (flintSparkAt_[size_t(f)][3] >= 0.5f) sparkF = f;
    if (drawn && flintStriking_ && nf > 0 && sparkF >= 0) {
        // (the sparks on the same, slowed clock as the frames -- kFlintSlow)
        const long long step = static_cast<long long>(std::max(0.0, simMs_ - flintStrikeAtMs_) / (kFlintFrameMs * kFlintSlow));
        const int cycle = int(step / nf), inCycle = int(step % nf);
        if (inCycle >= sparkF && cycle != flintEmberFrame_) {
            flintEmberFrame_ = cycle;
            {   // (the strike heard -- the user's own, sound/flint_strike.wav: see EmberLand's note)
                if (gFlintCue[0] == -2) gFlintCue[0] = toolSfx_.loadCue(opt_.soundDir + "/flint_strike.wav", kFlintCueBase, 2);
                if (gFlintCue[0] >= 0) toolSfx_.playCue(gFlintCue[0]);
            }
            const Vec3 at = sparkPoint(sparkF);
            const Vec3 f = forward();
            const float fl = std::sqrt(f.x * f.x + f.z * f.z);
            const Vec3 fw = fl > 1e-4f ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, -1.0f);
            const Vec3 side(-fw.z, 0.0f, fw.x);
            const WalkWorld g = groundWorld();
            const int n = 2 + std::rand() % 3;   // (a strike throws a few -- two to four)
            for (int q = 0; q < n; ++q) {
                const float r0 = float(std::rand()) / float(RAND_MAX) - 0.5f, r1 = float(std::rand()) / float(RAND_MAX);
                const Vec3 v = fw * (0.5f + 0.9f * r1) + side * (0.8f * r0) + Vec3(0.0f, -0.4f - 0.6f * r1, 0.0f);
                particles_.fallingEmber(at, v, [&](float x, float z) { return walkGroundM(g, x, z); }, simMs_);
                // ...AND WHERE IT COMES DOWN, for the sticks (gEmberLand): fallingEmber's sum, asked twice over the slope
                const float ha = 0.5f * kSparkG;
                float t = 0.0f, gx = at.x, gz = at.z, gy = walkGroundM(g, at.x, at.z);
                for (int it = 0; it < 3; ++it) {
                    gy = walkGroundM(g, gx, gz);
                    const float drop = at.y - (gy + 0.5f * VOXEL_M);
                    if (drop <= 0.0f) { t = 0.0f; break; }
                    t = (v.y + std::sqrt(v.y * v.y + 4.0f * ha * drop)) / (2.0f * ha);
                    gx = at.x + v.x * t, gz = at.z + v.z * t;
                }
                for (EmberLand &el : gEmberLand)
                    if (!el.live) {
                        el = EmberLand{true, simMs_ + double(t) * 1000.0, {gx, gy, gz}};
                        break;
                    }
            }
        }
    } else if (!flintStriking_) {
        flintEmberFrame_ = -1;   // (the next strike's first cycle throws)
    }
    if (!drawn || flintShown_ < 0 || flintShown_ >= int(flintSparkAt_.size()) || flintSparkAt_[size_t(flintShown_)][3] < 0.5f)
        return;   // (no spark out: no light)
    const Vec3 at = sparkPoint(flintShown_);
    if (tracer_.bulbs.size() >= size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - 1);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    tracer_.bulbs.push_back(at);
    tracer_.bulbGain.push_back(kSparkLightGain);
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all fire, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// THE PLACED CAMPFIRES' LIGHT, after the embers' (app_frame: publishSparkLights): one bulb a fire, the nearest first,
// just over the top of its flame -- inside the flame the shadow ray would stop on the flame's own voxels. They come
// before the embers when the list is full: a fire is lit for minutes, an ember for a moment.
void ForestApp::publishCampfireLights() {
    if (campfires_.empty() || campfireModels_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    struct Near { float d2; Vec3 p; };
    std::vector<Near> fires;
    for (size_t ci = 0; ci < campfires_.size(); ++ci) {
        const Campfire &c = campfires_[ci];
        if (!campfireLit(c.wx, c.wz)) continue;   // (an unlit log gives no light)
        // (a steak on it: just over its licking rim, not up where the flame's tip was)
        const int top = c.steak && gCampCookTopVox >= 0 ? gCampCookTopVox + 1 : campSy_;
        Vec3 p(float(c.wx - ox), c.y + float(top) * VOXEL_M - VOXEL_M + 0.05f, float(c.wz - oz));
        // (FLOW'S FLAME: the light in the middle of its burning cells, where it is this moment -- it moves as the flame does)
        if (ci < 8 && gCampFlameShown[ci] && gCampFlameMid[ci][3] > 0.0f) {
            static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
            const float mx = gCampFlameMid[ci][0], mz = gCampFlameMid[ci][2];
            p = Vec3(float(c.wx - ox) + mx * kC[c.turn] - mz * kS[c.turn], c.y - VOXEL_M + gCampFlameMid[ci][1],
                     float(c.wz - oz) + mx * kS[c.turn] + mz * kC[c.turn]);
        }
        const float dx = p.x - pos_.x, dy = p.y - pos_.y, dz = p.z - pos_.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= kCampLightReachM * kCampLightReachM) fires.push_back(Near{d2, p});
    }
    if (fires.empty()) return;
    std::sort(fires.begin(), fires.end(), [](const Near &a, const Near &b) { return a.d2 < b.d2; });
    const size_t want = std::min(fires.size(), size_t(kBulbSlots));
    if (tracer_.bulbs.size() + want > size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - want);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    for (size_t i = 0; i < want; ++i) {
        tracer_.bulbs.push_back(fires[i].p);
        tracer_.bulbGain.push_back(kCampLightGain);
    }
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all fire, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.05f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

struct Craftable {
    const char *tool;
    const char *label;
    int kind[3];
    uint64_t bits[3];
    // THE SHOWCASE'S ROW (user 2026-10-25: "add another row on top of the current row ... add steak, bread, seeds, and
    // the campfire to the top row"): 0 the tools and weapons, dead ahead; 1 the food, the seeds and the fire, over them;
    // -1 (and -2) the rows under the tools, for what comes later -- SHIFT + the wheel goes up and down them (cycleCraftRow)
    int row = 0;
    // ...AND THE INVENTORY'S ONLY: carried, never made -- the crafting menu does not show it (user 2026-10-25: "put the
    // feather, pencil, hammer, clippers, and compass in the inventory" -- "keep the crafting menu the same")
    bool invOnly = false;
};
// A FIXED CAPACITY, NOT ITS COUNT (user 2026-11-20: "can you fix the hot reload when adding an item to inventory"): the
// table and every per-item array are kCraftCap long whatever is in them, so a new entry changes no size -- blink refused
// the carrot ("kCraftables changed size", and fourteen arrays with it). The entries end at the first empty one (tool
// null): kCraftableN counts them. A new entry's model is loaded into a running game by tickCraft (craftShow_ grows)
static constexpr int kCraftCap = 64;
static constexpr Craftable kCraftables[kCraftCap] = {
    // (user 2026-10-12: "make the steak cost 1 kb. make the stone tools/weapons cost 1 mb" -- a weapon 1 mb in all,
    //  600 kb of its main kind and 400 kb of the other; then "make the stone tools cost 1 mb each of each material";
    //  then 2026-10-13: "make the crafting cost of the stone tools/weapons... cost 500 kb of wood and 10 kb of stone"
    //  -> "make the stone cost just 1 kb. make the wood cost 100 kb") -> "make it cost 100 stone bits and keep the wood the same"
    //  -> 2026-10-18: "make the stone tools cost 50kb of wood not 100"
    //  -> 2026-10-19: "make the stone tools cost 25kb of wood instead of 50kb" -> same day: "restore the wood prices for
    //  the tools made recently" -- back to 50 kb -> 2026-10-21: "make it cost 25kb of wood to get a stone tool. any recipe
    //  that costs 50kb of wood, make it 25kb" -- 25 kb (the bow's 50 kb too)
    //  -> same day: "make stone cost 250 bits ... to make a stone tool" -- 250 stone bits (was 100)
    {"stone pick", "stone pick", {kVkStone, kVkWood, -1}, {250u, 25000u, 0u}},
    {"stone axe", "stone axe", {kVkStone, kVkWood, -1}, {250u, 25000u, 0u}},
    {"stone shovel", "stone shovel", {kVkStone, kVkWood, -1}, {250u, 25000u, 0u}},
    {"stone hoe", "stone hoe", {kVkStone, kVkWood, -1}, {250u, 25000u, 0u}},
    // the spear with them, at their price (user 2026-10-24: "add the spear to the stone tools lineup in the e crafting
    // menu. make it cost the same as the rest of the tools")
    // (THE WEAPONS ROW, UNDER THE TOOLS -- user 2026-10-25: "create a 3x3 grid of items in the e menu": the spear, the
    //  rod and the bow off the tools' row, row -1, so the grid has three rows)
    {"stone spear", "stone spear", {kVkStone, kVkWood, -1}, {250u, 25000u, 0u}, -1},
    // the bow: 1 kb of wood and 1 kb of string (user 2026-10-12) -> the string 500 bits, the wood kept at 1 kb (user
    // 2026-10-14); the guns are off the showcase ("remove the guns from the crafting menu from now")
    // the fishing rod at the bow's price (user 2026-10-24: "make the fishing rod cost as much as the bow")
    // (...AND A STONE -- user 2026-11-29: "add the fishing rod to the crafting menu. wood and string" + "and stone": the tools' 250)
    {"fishing rod", "fishing rod", {kVkWood, kVkString, kVkStone}, {25000u, 250u, 250u}, -1},
    {"bow", "bow", {kVkWood, kVkString, -1}, {25000u, 250u, 0u}, -1},   // 25 kb of wood (user 2026-10-21: every 50 kb of wood -> 25 kb; was 50 kb, user 2026-10-18); 250 string bits (user 2026-10-19: "make the string cost 250 string bits")
    {"steak", "steak", {kVkMeat, -1, -1}, {1000u, 0u, 0u}, 1},   // 1 kb of meat (user 2026-11-19: "have raw steak cost 1 kb not 500 mb"; was 500 bits, 2026-10-18)
    // BREAD, OF WHEAT VOXELS (user 2026-10-17: "wheat voxels can be turned into bread on the e menu") -- 500 of them (user
    // 2026-10-17: "make the bread cost 500 bits"; was 200): a plant crumbles into ~80-90, so about two beds of three a loaf
    {"bread", "bread", {kVkWheat, -1, -1}, {500u, 0u, 0u}, 1},
    // THE SEEDS (user 2026-10-14: "implement the foilage voxel next to the other voxels when pressing e. add the seed.vox
    // ... make it cost 1 kb") -- the held seeds (game/assets/decoration/seeds.vox), 1 kb of the leaves' bits: the cost
    // bar shows the foliage voxel as it shows the wood's and the stone's
    // ...OF WHEAT VOXELS NOW (user 2026-10-17: "remove the foilage voxel to create seeds. wheat voxels will be used to
    // create more seeds") -- 100 of them (a plant crumbles into ~80-90); was 10 kb of foliage
    // ...OF FOLIAGE AGAIN (user 2026-11-29: "with the foilage voxels be able to craft the seeds") -- 1 kb of it, the first
    // price ("make it cost 1 kb"); the bench's hammer column picks foliage for it
    // (10 KB NOW -- user 2026-12-03: "make the seeds cost 10kb"; was 1 kb)
    {"seeds", "seeds", {kVkLeaves, -1, -1}, {10000u, 0u, 0u}, 1},
    // THE STICK, OF WOOD; THE PINE SAPLING, OF FOLIAGE (user 2026-11-29 -- see app_load's held stick and sapling): 1 kb each
    // (THE STICK OFF -- user 2026-11-29: "remove the stick from earth.bat and water.bat"; its held model stays loaded)
    // (...BACK ON THE BENCH 2026-12-03 -- at the end of the table, below, so the barrels' indices hold)
    {"sapling", "sapling", {kVkLeaves, -1, -1}, {1000u, 0u, 0u}, 1},
    // THE CAMPFIRE (user 2026-10-13: "put the campfire in the e menu. make it cost 1 mb of wood voxels") -- the user's
    // fire.vox (source/wip/decor), its flames in the sparks' colour so they ARE spark voxels (songgen::kOwlEyeGlowRgb)
    // 250 kb (user 2026-10-19: "make the campfire costs 250kb of wood"; was 500 kb, user 2026-10-14)
    // (100 KB NOW -- user 2026-12-03: "make the campfire cost 100kb wood"; was 250 kb)
    {"campfire", "log", {kVkWood, -1, -1}, {100000u, 0u, 0u}, 1},   // (CALLED "log" -- user 2026-12-07: "call it log instead of campfire")
    // THE ESC MENU'S THINGS (invOnly -- see Craftable): the inventory shows them, the crafting does not
    {"feather", "feather", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"pencil", "pencil", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    // ...THE HAMMER MADE TOO (user 2026-10-31: "have the hammer cost 100 stone bits and 100 wood bits. put it in the crafting
    // menu") -- with the stone tools (craftGroup); like them, not shown to make while one is carried
    {"hammer", "hammer", {kVkStone, kVkWood, -1}, {100u, 100u, 0u}, 0},
    {"clippers", "clippers", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"compass", "compass", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    // THE FLINT AND STEEL (user 2026-10-26: "place it in the players inventory and let me select it to put in my hand") --
    // carried, not made; the right button strikes it (flintFrames_)
    {"flint and steel", "flint & steel", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},   // (13 glyphs: over two slots, holoSetWord2)
    // THE TORCH (user 2026-10-27: "the torch is still not in the inventory" -- "put it on the same line as the seeds"):
    // on the food-and-fire row (row 1, craftGroup), after the campfire -- CRAFTED NOW (user 2026-10-29: "let the player
    // craft a torch with 100 bits of coal and 100 bits of wood"; it was carried, never made)
    {"torch", "torch", {kVkCoal, kVkWood, -1}, {100u, 100u, 0u}, 1},
    // THE HUNTING RIFLE (user 2026-11-16: "make sure theres a hunting rifle is in the inventory. I dont see it"): --start-kit
    // and a respawn give it (kitTool), but the inventory only shows what this table names -- and the guns were taken off
    // it with the crafting ("remove the guns from the crafting menu"). Carried, never made: on the weapons row
    {"hunting rifle", "hunting rifle", {-1, -1, -1}, {0u, 0u, 0u}, -1, true},   // (13 glyphs: over two slots, as the flint's)
    // THE CARROT (user 2026-11-20: "I dont see the carrot in the inventory"): pulled up in the wood (pickCarrot) and carried
    // as food, but never on this table, so the inventory had no place to show it. Carried, never made: with the food.
    // (LAST, so every older entry keeps its index -- the saved places and the barrels name them by it)
    {"carrot", "carrot", {-1, -1, -1}, {0u, 0u, 0u}, 1, true},
    // THE APPLE (user 2026-11-20: "add an apple too"): carried food off the trees, never made -- with the food
    {"apple", "apple", {-1, -1, -1}, {0u, 0u, 0u}, 1, true},
    // THE ONION (user 2026-11-24: "when I picked up onion, I don't see it in my inventory") -- pulled up as the carrot is and
    // carried as food (addFood), but not on this table, so no place showed it; the ORANGE (picked off the trees as the
    // apple is) and the COOKED STEAK (a steak off the fire) were the same. Carried, never made: with the food
    {"onion", "onion", {-1, -1, -1}, {0u, 0u, 0u}, 1, true},
    {"orange", "orange", {-1, -1, -1}, {0u, 0u, 0u}, 1, true},
    {"cooked steak", "cooked steak", {-1, -1, -1}, {0u, 0u, 0u}, 1, true},   // (12 glyphs: over two slots, as the flint's)
    // THE OAR IN THE INVENTORY (user 2026-11-29: "I dont see the ore in the inventory"): the canoe's paddle (the user's
    // ore.vox, held as "oar" since 11-28) was carried but on no list, so the ring never showed it -- carried, never made,
    // with the weapons under the tools
    {"oar", "oar", {-1, -1, -1}, {0u, 0u, 0u}, -1, true},
    // THE STICK ON THE BENCH AGAIN (user 2026-12-03: "HAVE the stick be crafted in the crfting bench"): 1 kb of wood, its
    // 11-29 price, in the wood's column, with the food and the fire (row 1). LAST, as the carrot's note says: every
    // older entry keeps its index (the barrels hold them by it)
    // (25 KB -- user 2026-12-03: "have it cost 25KB"; was 1 kb)
    // (OFF THE RECIPES -- user 2026-12-03: "remove the hand held sticks from the game and also in the crafting recipes. replacing
    //  it with this campfire": the campfire's own entry above makes it; the stick was LAST, so no older index moves)
    // THE IRON AND DIAMOND PICK AND AXE (user 2026-12-12: "make me an iron and diamond version of the stone pickaxe. put it in
    // a barrel on redstone.bat. do the axe too"): the stone tools' own models, their heads recoloured
    // (game/assets/stone_tools/iron_pick.vox ...), carried, never made -- loaded in every game (addMetalTools): redstone.bat's
    // deck barrel holds them, earth.bat's kit carries them (user 2026-12-12: "put this on earth.bat"). LAST, as the carrot's note says
    // ...ALL FOUR MAIN TOOLS, EACH METAL TOGETHER (user 2026-12-12: "load in the four main tools. pick, axe, shovel, hoe ...
    // keep the diamond tools together and the iron together. I should be able to cycle through 9 slots total"): the wheel
    // goes round a row in this table's order, so the iron four, then the diamond four -- eight, one ring row, + the hand = 9.
    // (Reordered among themselves only: the barrels' and the inventory's files hold items by NAME, craftableKey)
    {"iron pick", "iron pick", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"iron axe", "iron axe", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"iron shovel", "iron shovel", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},   // (11 glyphs)
    {"iron hoe", "iron hoe", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"diamond pick", "diamond pick", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},   // (12 glyphs: over two slots, as the flint's)
    {"diamond axe", "diamond axe", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"diamond shovel", "diamond shovel", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    {"diamond hoe", "diamond hoe", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
    // ...AND A DIAMOND KNIFE, the iron four out of the hand's turn (user 2026-12-12: "remove the iron tools from the lineup.
    // ( keep them in code) add a diamond knife"): the bench's stone_knife.vox, its head the diamond axe's shades. LAST
    {"diamond knife", "diamond knife", {-1, -1, -1}, {0u, 0u, 0u}, 0, true},
};
static constexpr int craftCount() {
    int n = 0;
    while (n < kCraftCap && kCraftables[n].tool) ++n;
    return n;
}
static constexpr int kCraftableN = craftCount();
static_assert(kCraftableN < kCraftCap, "kCraftables is full -- raise kCraftCap (a restart, once)");
// WHAT A THING COSTS, BY ITS NAME (player/app_mapedit.cpp: /bench's tool shows its voxels beside it -- user 2026-11-29):
// the voxel kinds (-1 none) and the bits of each, kCraftables' own; false: no such recipe
bool craftCostOf(const std::string &tool, int kind[3], uint64_t bits[3]) {
    for (int c = 0; c < kCraftableN; ++c)
        if (tool == kCraftables[c].tool) {
            for (int j = 0; j < 3; ++j) kind[j] = kCraftables[c].kind[j], bits[j] = kCraftables[c].bits[j];
            return true;
        }
    return false;
}

// (the barrels' file names what they hold -- see saveBarrels)
static std::string craftableKey(int c) {
    std::string k = c >= 0 && c < kCraftableN ? kCraftables[c].tool : "?";
    std::replace(k.begin(), k.end(), ' ', '_');
    return k;
}
static int craftableFromKey(const std::string &key) {
    for (int c = 0; c < kCraftableN; ++c)
        if (craftableKey(c) == key) return c;
    return -1;
}
// (the same, for ui/app_redstone.cpp's deck barrel: kCraftables is this file's)
int craftableIndexOf(const char *key) { return craftableFromKey(key); }

// THE KNIFE RIGHT WAY UP (user 2026-12-12: "the knife is upside down"): the shovel's bake was its start, and a half turn on
// the PITCH -- the outermost rotation, the view's own frame, as the shovel's and the hoe's flips were -- puts the blade
// over the handle: 1.722 - pi. A running game's knife was added on the old bake, so it is put right while in hand
static constexpr float kKnifePitch = -1.420f;
// ...AND HALF A TURN ABOUT ITS OWN LONG AXIS (user 2026-12-12, a shot of it upright: "now rotate the knife 180 degrees"): the
// roll is the innermost rotation, so pi spins the knife where it is and its blade's wide side goes to the other side. 0.009 + pi
static constexpr float kKnifeRoll = 3.151f;
static constexpr float kDiamondShovelYaw = 3.182f;
// ...AND THE OTHER HALF TURN, ON THE PITCH (user: "no you made the shovel upside down. do the other 180 flip"): at this pose's
// ~90 deg pitch the yaw acts about a level axis, so its pi alone stood the shovel on its head; with the pitch's pi on top
// the pair is a half turn about the view's vertical -- turned around, right way up. 1.722 - pi
static constexpr float kDiamondShovelPitch = -1.420f;
static void knifeUpright(HeldItem &held) {
    const int s = held.selected();
    if (held.ready() && s >= 0 && s < held.count() && held.tool(s).name && std::strcmp(held.tool(s).name, "diamond knife") == 0 &&
        (held.pose().pitch != kKnifePitch || held.pose().roll != kKnifeRoll))
        held.pose().pitch = kKnifePitch, held.pose().roll = kKnifeRoll;
    // THE DIAMOND SHOVEL TURNED AROUND (user 2026-12-12: "rotate the diamond shovel 180 degrees" -> "Turned around"): half a
    // turn on the YAW, about the view's vertical -- it leans the other way, its blade to the other side. 0.040 + pi
    if (held.ready() && s >= 0 && s < held.count() && held.tool(s).name && std::strcmp(held.tool(s).name, "diamond shovel") == 0 &&
        (held.pose().yaw != kDiamondShovelYaw || held.pose().pitch != kDiamondShovelPitch))
        held.pose().yaw = kDiamondShovelYaw, held.pose().pitch = kDiamondShovelPitch;
}

// THE IRON AND DIAMOND PICKS AND AXES IN THE HAND (redstone.bat -- see their kCraftables entries): the stone pick's and axe's
// poses and what they take, their recoloured models; once each, by name, so a running game (tickCraft's new items) and the
// load (loadCraftItems) both come here. True when one was added -- its colours then want their table (assignModelTables)
static bool addMetalTools(World &world, HeldItem &held) {
    // kind: 0 pick, 1 axe, 2 shovel, 3 hoe -- each the stone one's own pose (app_load.cpp) and what it takes
    // sib: a shovel or hoe arriving in a RUNNING game comes carried when its metal's pick is (user 2026-12-12, the four
    // main tools: they join the kit in hand without a restart); otherwise loaded, not carried -- the barrel hands them over
    struct MetalTool { const char *name, *file; int kind; const char *sib; };
    // (kind 4: the knife -- the shovel's bake, its blade as wide across as the shovel's; takes nothing from the ground, it
    //  is for life, as the spear. The IRON ones are put away whenever they come through here: loaded, never in the hand's
    //  turn unless handed over again -- user 2026-12-12, "remove the iron tools from the lineup. ( keep them in code)")
    static const MetalTool kMetalSet[] = {{"iron pick", "game/assets/stone_tools/iron_pick.vox", 0, nullptr},
                                       {"iron axe", "game/assets/stone_tools/iron_axe.vox", 1, nullptr},
                                       {"iron shovel", "game/assets/stone_tools/iron_shovel.vox", 2, "iron pick"},
                                       {"iron hoe", "game/assets/stone_tools/iron_hoe.vox", 3, "iron pick"},
                                       {"diamond pick", "game/assets/stone_tools/diamond_pick.vox", 0, nullptr},
                                       {"diamond axe", "game/assets/stone_tools/diamond_axe.vox", 1, nullptr},
                                       {"diamond shovel", "game/assets/stone_tools/diamond_shovel.vox", 2, "diamond pick"},
                                       {"diamond hoe", "game/assets/stone_tools/diamond_hoe.vox", 3, "diamond pick"},
                                       {"diamond knife", "game/assets/stone_tools/diamond_knife.vox", 4, "diamond pick"}};
    bool added = false;
    for (const MetalTool &m : kMetalSet) {
        bool have = false, sibCarried = false;
        for (int i = 0; i < held.count(); ++i) {
            const bool mine = held.tool(i).name && std::strcmp(held.tool(i).name, m.name) == 0;
            have |= mine;
            if (mine && std::strncmp(m.name, "iron ", 5) == 0 && held.tool(i).carried) held.stow(i);
            sibCarried |= m.sib && held.tool(i).name && std::strcmp(held.tool(i).name, m.sib) == 0 && held.tool(i).carried;
        }
        if (have) continue;
        const bool ok =
            m.kind == 1   ? held.add(world, m.name, v2::asset(m.file),
                                     HeldPose{8.799f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.000f}, Takes::Wood)
            : m.kind == 2 ? held.add(world, m.name, v2::asset(m.file),
                                     HeldPose{8.512f, -0.910f, 8.730f, 0.040f, 1.722f, 0.009f, 1.003f}, Takes::Soil)
            : m.kind == 3 ? held.add(world, m.name, v2::asset(m.file),
                                     HeldPose{8.512f, -0.910f, 8.730f, 0.040f, -1.420f, 4.722f, 1.003f}, Takes::Earth)
            : m.kind == 4 ? held.add(world, m.name, v2::asset(m.file),
                                     HeldPose{8.512f, -0.910f, 8.730f, 0.040f, kKnifePitch, kKnifeRoll, 1.003f}, Takes::Nothing)
                          : held.add(world, m.name, v2::asset(m.file),
                                     HeldPose{8.512f, -0.910f, 8.730f, 0.040f, -1.420f, 1.580f, 1.003f}, Takes::Stone);
        if (ok && !sibCarried) held.stow(held.count() - 1);
        std::printf("  metal    %s %s%c", m.name, ok ? "loaded" : "did NOT load", 10);
        added |= ok;
    }
    std::fflush(stdout);
    return added;
}

// A RUNNING GAME'S SHOWCASE, ITS TABLE REORDERED (2026-12-12: the metal tools regrouped iron | diamond): craftShow_ is by
// kCraftables index, so from the first entry whose tool is no longer that index's name every entry is cleared to be made
// again (tickCraft's new-item pass) -> where to start; nothing stale: its size, as before
template <class Shows> static int staleShowFrom(Shows &shows, const HeldItem &held) {
    int from = int(shows.size());
    for (int c = 0; c < int(shows.size()) && c < kCraftableN && from == int(shows.size()); ++c) {
        const int t = shows[size_t(c)].tool;
        if (t >= 0 && t < held.count() && held.tool(t).name && std::strcmp(held.tool(t).name, kCraftables[c].tool) != 0) from = c;
    }
    for (int c = from; c < int(shows.size()); ++c) shows[size_t(c)] = {};
    return from;
}

int ForestApp::barrelHolds(int barrel, int item) const {
    if (barrel < 0 || barrel >= int(barrels_.size())) return 0;
    for (const auto &it : barrels_[size_t(barrel)].items)
        if (it.first == item) return it.second;
    return 0;
}

// EACH ITEM'S MODEL: the held tool's own .vox again, as a flyer (it floats in the world, not in the hand) --
// THE BOW SHOWS ITS "base" PIECE ONLY (user 2026-10-13: "get the file called base within the bow vox file and put it
// in the crafting menu"): bow/base.vox is a node named "base" (model 0, 2x9x9), the arrow and the seven draw frames,
// and composed whole (voxLoad) all nine lay on top of one another
bool workbenchPieceVox(int piece, VoxModel *out);   // app_load.cpp
bool compassVoxModels(std::vector<VoxModel> *models, std::vector<uint8_t> *seq, float pivot[3], std::string *err);
static bool craftShowVox(const Craftable &c, const std::string &path, VoxModel *vm, std::string *err) {
    // (the Esc menu's: made in code, not a held .vox path)
    const std::string n(c.tool);
    // (THE HAMMER AT ITS OWN SIZE -- user 2026-10-31: "shrink it down to be its real size"; it was drawn 2x for an evening:
    //  "I still dont see the hammer" -- it is 2nd from the left on the tools' row, the carousel round the selected one)
    if (n == "pencil" || n == "hammer" || n == "clippers") return workbenchPieceVox(n == "pencil" ? 4 : n == "hammer" ? 0 : 5, vm);
    if (n == "compass") {
        std::vector<VoxModel> cm;
        std::vector<uint8_t> seq;
        float pivot[3] = {};
        if (!compassVoxModels(&cm, &seq, pivot, err) || seq.empty()) return false;
        *vm = std::move(cm[seq[0]]);
        return true;
    }
    if (std::string(c.tool) == "campfire") return campfireVox(vm);   // (its log base and the first flame, not all ten frames)
    if (n == "torch") {   // (loadTorch's first frame -- the hand's torch is built from torch.vox's pieces, not a path)
        if (gTorchShowVox.m.empty()) return false;
        *vm = gTorchShowVox;
        return true;
    }
    // the flint and steel at rest: its strike's first frame, the file's own way up (user 2026-10-26: "the flint and steel
    // is upside down in the inventory" -- the hand's frames are turned, see flintSteelFrames) and cut to ITS voxels -- the
    // frames' box holds the spark's whole flight, and the showcase spun and flew it round that box's middle, off to one
    // side ("when grabbing the flint and steel from the inventory ... the center of gravity is off. it wobbles")
    if (n == "flint and steel") {
        std::vector<VoxModel> ff;
        if (!flintSteelFrames(&ff, /*turned=*/false) || ff.empty()) return false;
        const VoxModel &f0 = ff[0];
        int lo[3] = {f0.sx, f0.sy, f0.sz}, hi[3] = {-1, -1, -1};
        for (int z = 0; z < f0.sz; ++z)
            for (int y = 0; y < f0.sy; ++y)
                for (int x = 0; x < f0.sx; ++x)
                    if (f0.at(x, y, z)) {
                        lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y), lo[2] = std::min(lo[2], z);
                        hi[0] = std::max(hi[0], x), hi[1] = std::max(hi[1], y), hi[2] = std::max(hi[2], z);
                    }
        if (hi[0] < 0) return false;
        VoxModel cut;
        cut.sx = hi[0] - lo[0] + 1, cut.sy = hi[1] - lo[1] + 1, cut.sz = hi[2] - lo[2] + 1;
        cut.pal = f0.pal;
        cut.m.assign(size_t(cut.sx) * size_t(cut.sy) * size_t(cut.sz), 0);
        for (int z = 0; z < cut.sz; ++z)
            for (int y = 0; y < cut.sy; ++y)
                for (int x = 0; x < cut.sx; ++x)
                    cut.m[size_t(x + y * cut.sx + z * cut.sx * cut.sy)] = f0.at(x + lo[0], y + lo[1], z + lo[2]);
        *vm = std::move(cut);
        return true;
    }
    // THE BREAD LIES ON ITS BELLY (user 2026-10-17: "rotate the bread 90 degrees in the e menu so that it lays flat on its
    // belly with the 3 wide"): the loaf is drawn standing on its side (11 long, 4 deep, 5 tall -- its flat sides the 3
    // rows between the rounded corners), so on the showcase it is turned a quarter about its length: 4 tall, a flat side
    // down. The hand keeps the file's way up (its pose is the user's bake)
    if (std::string(c.tool) == "bread") {
        VoxModel src;
        if (!voxLoadRef(path, &src, err)) return false;
        *vm = voxQuarterAboutX(src);   // (the dropped loaf lies the same way -- see breadTool_ in app_load.cpp)
        return true;
    }
    if (std::string(c.tool) != "bow") return voxLoadRef(path, vm, err);   // (a "file#piece" path: that piece)
    std::vector<VoxModel> all;
    if (!voxLoadAll(path, &all, err) || all.empty()) return false;
    *vm = std::move(all[0]);
    return true;
}
static bool gCraftBowIsBase = false;   // set by a load that ran this code; a running game's boot did not (tickCraft)
static std::vector<int> gCraftCompassModels;      // the showcase's compass needles (loadCraftItems), -1 one that would not box
static std::vector<uint8_t> gCraftCompassSeq;     // ...and the order they swing in, the Esc menu's
static constexpr double kCraftCompassFps = 10.0;  // (World's kCompassFps -- the Esc menu's pace)
// THE EMPTY SLOT'S SQUARE (user 2026-10-28: "are the empty voxel slots being rendered through the same pass as the world?
// if not, make it so"): 2 x 2 voxels, one deep, the slider glass's dark grey -- a model like the items', traced with the
// world (lit, shadowed, denoised), in a showcase cell no item is using. It was the tone map's glass, laid over the
// finished picture. Solid: the world's trace has no see-through material
// ...ORANGE SPARK VOXELS (user 2026-10-28: "actually make the empty spots orange emmissive spark voxels ... the same ones
// from the flint and steel" -- white, then the sliders' gold, for a few minutes before): the flame's orange, forced to
// the sparks' own glowing material as the flint and steel's spark and the campfire's flame are (campfireFlameIsSpark).
// ...TRANSPARENT DARK VOXELS AGAIN (user 2026-10-28: "restore the empty squares to transparent dark voxels" -- white,
// gold, spark orange and the diamonds' cyan in the hour before): the menus' dark glass (kMenuGlassRgb), drawn faded
// (kMenuGlassFade) in the camera's glass pass as the sliders' glass is -- see tickCraft
// ...SOLID WHITE, TEXTURED (user 2026-10-28: "give me solid white voxels with texture. (the empty squares)"): the
// sliders' shading in whites -- the bottom right a shade darker, the top right a shade lighter, the other two between
// (the pattern the user gave for the gold a little earlier), one shade apart; solid, not the glass pass.
// slotSquareModel makes it, at the load and once into a running game (gSlotMade, tickCraft) -- a live reload does not
// run the load again, and starts this file's statics over
static int gSlotModel = -1, gSlotSx = 0, gSlotSy = 0, gSlotSz = 0;
// ...THE TOP RIGHT DARKER, A SHADE OF ITS OWN (user 2026-10-28: "give the top right voxel a darker texture, not the same
// texture as the bottom left") -- a step under the bottom right's
static constexpr uint8_t kSlotWhite[3][3] = {{214, 215, 220}, {228, 229, 233}, {241, 242, 245}};   // darker, middle, lighter
static constexpr uint8_t kSlotWhiteTopRight[3] = {204, 205, 210};   // (its own -- a live reload refuses a resized array)
static bool gSlotMade = false;
// ...THE USER'S OWN EMPTY.VOX SINCE 2026-11-07 (user: "look to the desktop for the empty vox file. instead of the 2x2
// squares in the empty ui, use that empty.vox file instead"): game/assets/ui/empty.vox -- a 4 x 4 ring of whites, one
// voxel standing proud -- drawn the way it was made, lying in the file's x-y (MagicaVoxel's top view), so it is stood
// up here to face you as the square did: the file's y is up, its z (the proud voxel) the one deep. Its own palette.
// The square below is what draws if the file is missing or will not read.
static bool slotVoxModel(VoxModel *out) {
    VoxModel f;
    std::string err;
    if (!voxLoad(v2::asset("game/assets/ui/empty.vox"), &f, &err) || f.sx <= 0 || f.sy <= 0 || f.sz <= 0) {
        std::printf("  craft    game/assets/ui/empty.vox would not load (%s) -- the 2 x 2 square instead\n", err.c_str());
        return false;
    }
    // cut to its voxels first (the user's 11-07 edit is one layer in a 4 x 4 x 2 file -- an empty layer would turn the
    // ring round a point beside it)
    int lo[3] = {f.sx, f.sy, f.sz}, hi[3] = {-1, -1, -1};
    for (int z = 0; z < f.sz; ++z)
        for (int y = 0; y < f.sy; ++y)
            for (int x = 0; x < f.sx; ++x)
                if (f.at(x, y, z)) {
                    lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y), lo[2] = std::min(lo[2], z);
                    hi[0] = std::max(hi[0], x), hi[1] = std::max(hi[1], y), hi[2] = std::max(hi[2], z);
                }
    if (hi[0] < 0) return false;
    const int fx = hi[0] - lo[0] + 1, fy = hi[1] - lo[1] + 1, fz = hi[2] - lo[2] + 1;
    VoxModel up;
    up.sx = fx, up.sy = fz, up.sz = fy;
    up.pal = f.pal;
    up.m.assign(size_t(up.sx) * size_t(up.sy) * size_t(up.sz), 0);
    for (int z = 0; z < fz; ++z)
        for (int y = 0; y < fy; ++y)
            for (int x = 0; x < fx; ++x)
                up.m[size_t(x) + size_t(fz - 1 - z) * size_t(up.sx) + size_t(y) * size_t(up.sx) * size_t(up.sy)] =
                    f.at(x + lo[0], y + lo[1], z + lo[2]);
    *out = std::move(up);
    return true;
}
// (THE INVENTORY RING'S EMPTY PLACE: one white voxel -- user 2026-11-20: "empty slots should represent a single white
//  voxel"; the crafting keeps empty.vox's ring)
static int gRingWhite = -1, gRingWhiteS[3] = {0, 0, 0};
// (THE RING'S NAME IN THE PANEL'S FACE -- user 2026-11-20: "replace the text in the middle with our new modern text": the
//  chosen item's name, or "empty", handed to the UI pass -- ui/app_hud.cpp drawRingName, Jost in the ring's middle -- in
//  place of the pixel holo word; empty: none. A plain buffer, not a std::string: nothing to construct)
char gRingName[48] = {};
static void slotSquareModel(World &world) {
    {
        VoxModel w;
        w.sx = w.sy = w.sz = 1;
        w.m = {1};
        w.pal[0] = {245, 245, 245, 255};
        gRingWhite = world.addFlyerModel(w, "inventory empty voxel", &gRingWhiteS[0], &gRingWhiteS[1], &gRingWhiteS[2], false, 0);
    }
    VoxModel sq;
    if (slotVoxModel(&sq)) {
        gSlotModel = world.addFlyerModel(sq, "craft empty slot", &gSlotSx, &gSlotSy, &gSlotSz, false, 0);
        gSlotMade = true;
        return;
    }
    sq.sx = 2, sq.sy = 1, sq.sz = 2;   // (a .vox's z is up: 2 across, 1 deep, 2 tall -- facing you)
    // voxel x + z * 2 (y is the one deep): bottom left, bottom right, top left, top right -- entry c is pal[c - 1]
    sq.m = {2, 1, 2, 4};
    for (int k = 0; k < 3; ++k) sq.pal[size_t(k)] = {kSlotWhite[k][0], kSlotWhite[k][1], kSlotWhite[k][2], 255};
    sq.pal[3] = {kSlotWhiteTopRight[0], kSlotWhiteTopRight[1], kSlotWhiteTopRight[2], 255};
    gSlotModel = world.addFlyerModel(sq, "craft empty slot", &gSlotSx, &gSlotSy, &gSlotSz, false, 0);
    gSlotMade = true;
}
static std::vector<int> gCraftTorchModels;        // the showcase's torch flames (loadCraftItems), the hand's frames
static bool gCraftBowTabled = false;

// THE SHOWCASE'S MOVING FRAMES -- the compass's needles, the torch's flames (both below, in loadCraftItems' words): made at
// the load, and AGAIN ONCE IN A RUNNING GAME that a live reload has given fresh statics (user 2026-10-28: "the torch
// doesnt seem to be animated in the menu" -- after blink's reloads the frame lists were empty and the item stood still;
// gCraftFramesMade, tickCraft)
static bool gCraftFramesMade = false;
template <class Show>
static void craftFrameModels(World &world, const std::vector<Show> &show) {
    // THE COMPASS'S NEEDLE SWINGS ON THE SHOWCASE, AS ON THE ESC MENU (user 2026-10-26: "make the compass item work while
    // its in the inventory or crafting menu. just like it does on the esc menu"): every needle frame a model of its own,
    // played in the file's order at the menu's pace (World::publishButtons, kCompassFps) -- one boxed as the item is
    gCraftCompassModels.clear(), gCraftCompassSeq.clear();
    for (int c = 0; c < kCraftableN; ++c) {
        const auto &s = show[size_t(c)];
        if (std::string(kCraftables[c].tool) != "compass" || s.model < 0) continue;
        std::vector<VoxModel> cm;
        std::vector<uint8_t> seq;
        float pivot[3] = {};
        std::string err;
        if (!compassVoxModels(&cm, &seq, pivot, &err)) break;
        for (size_t k = 0; k < cm.size(); ++k) {
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(cm[k], "craft compass " + std::to_string(k), &sx, &sy, &sz, false, 0);
            gCraftCompassModels.push_back(m >= 0 && sx == s.sx && sy == s.sy && sz == s.sz ? m : -1);
        }
        gCraftCompassSeq = seq;
        std::printf("  craft    the compass swings on the showcase: %zu needles, %zu frames\n", cm.size(), seq.size());
    }
    // THE TORCH BURNS ON THE SHOWCASE TOO (user 2026-10-27: "have the torch animate while its in the inventory or crafting
    // menu"): every flame frame of the hand's (loadTorch -- one box, the item's first frame) a model of its own, lit as the
    // item is (campfireFlameIsSpark), played at the hand's 24 a second (kTorchFrameMs)
    gCraftTorchModels.clear();
    for (int c = 0; c < kCraftableN; ++c) {
        const auto &s = show[size_t(c)];
        if (std::string(kCraftables[c].tool) != "torch" || s.model < 0) continue;
        if (gTorchShowFrames.empty()) {   // (a live reload: the load's copy is gone with the statics -- read again)
            std::string err;
            torchFrameVox(&gTorchShowFrames, &err);
        }
        for (size_t k = 0; k < gTorchShowFrames.size(); ++k) {
            int sx = 0, sy = 0, sz = 0;
            const size_t forcedWas = campfireFlameIsSpark(world, gTorchShowFrames[k]);
            const int m = world.addFlyerModel(gTorchShowFrames[k], "craft torch " + std::to_string(k), &sx, &sy, &sz, false, 0);
            world.forcedColour_.resize(forcedWas);
            gCraftTorchModels.push_back(m >= 0 && sx == s.sx && sy == s.sy && sz == s.sz ? m : -1);
        }
        std::printf("  craft    the torch burns on the showcase: %zu frames\n", gCraftTorchModels.size());
    }
    gCraftFramesMade = true;
}

// AN ITEM'S VOXELS FOR A BARREL'S BUILD (see gBarrelBuildTau): each a 1-voxel model of its colour, the bottom first. Made
// for every item at the load (loadCraftItems -- user 2026-12-02: "when cycling through items, it hitches the game": made
// the first time each one showed, every new item read its file and made its colours mid-frame); a running game, live
template <class Show>   // (ForestApp::CraftShow, private -- deduced)
static void barrelVoxBuild(World &world, const Show &s, int item, const std::string &path) {
    if (item < 0 || item >= kCraftableN) return;
    if (gBarrelVox.size() < size_t(kCraftableN)) gBarrelVox.resize(size_t(kCraftableN)), gBarrelVoxTried.resize(size_t(kCraftableN), 0);
    if (gBarrelVoxTried[size_t(item)]) return;
    gBarrelVoxTried[size_t(item)] = 1;
    std::vector<BarrelVox> &out = gBarrelVox[size_t(item)];
    out.clear();
    VoxModel vm;
    std::string err;
    if (s.tool < 0 || s.model < 0 || !craftShowVox(kCraftables[item], path, &vm, &err)) return;
    if (vm.sx != s.sx || vm.sz != s.sy || vm.sy != s.sz) {   // (the shown model's box is not the file's: shown whole)
        std::printf("v2: barrel build -- %s: %dx%dx%d is not the shown %dx%dx%d, shown whole\n", kCraftables[item].tool, vm.sx,
                    vm.sz, vm.sy, s.sx, s.sy, s.sz);
        return;
    }
    int colourModel[256];
    for (int &c : colourModel) c = -2;
    for (int z = 0; z < vm.sz; ++z)   // (the bottom first, as the bench's handle)
        for (int x = 0; x < vm.sx; ++x)
            for (int y = 0; y < vm.sy; ++y) {
                const uint8_t c = vm.at(x, y, z);
                if (!c) continue;
                if (colourModel[c] == -2) {
                    VoxModel one;
                    one.sx = one.sy = one.sz = 1;
                    one.m.assign(1, uint8_t(1));
                    one.pal[0] = vm.pal[size_t(c) - 1];
                    int a = 0, bb = 0, cc = 0;
                    colourModel[c] = world.addFlyerModel(one, "barrel item voxel", &a, &bb, &cc, false, 0);
                }
                if (colourModel[c] >= 0) out.push_back(BarrelVox{x, y, z, colourModel[c]});
            }
    if (out.size() > size_t(kBarrelVoxMax)) out.clear();   // (more than the slots: shown whole)
}

void ForestApp::loadCraftItems() {
    // (the iron and diamond pick and axe -- redstone.bat's barrel, earth.bat's kit since 12-12; their table at the load's
    //  top-up) -- THE DEVELOPER'S ONLY (user 2026-12-13, the publish: "make sure to leave out the diamond tools that were
    //  added to the inventory"): on the players' saves none is loaded -- no showcase model, nothing to carry or /give
    if (!opt_.playerSaves) addMetalTools(world_, held_);
    craftShow_.assign(size_t(kCraftableN), CraftShow{});
    int n = 0;
    for (int c = 0; c < kCraftableN; ++c) {
        CraftShow &s = craftShow_[size_t(c)];
        for (int i = 0; i < held_.count(); ++i)
            if (std::string(held_.tool(i).name) == kCraftables[c].tool) s.tool = i;
        if (s.tool < 0) continue;
        VoxModel vm;
        std::string err;
        if (!craftShowVox(kCraftables[c], held_.tool(s.tool).path, &vm, &err)) continue;
        const std::string ct(kCraftables[c].tool);
        const size_t forcedWas = ct == "campfire" || ct == "torch" ? campfireFlameIsSpark(world_, vm)   // (the flame lit)
                                                                   : world_.forcedColour_.size();
        s.model = world_.addFlyerModel(vm, std::string("craft ") + kCraftables[c].tool, &s.sx, &s.sy, &s.sz, false, 0);
        world_.forcedColour_.resize(forcedWas);
        n += s.model >= 0;
    }
    gCraftBowIsBase = true;
    craftFrameModels(world_, craftShow_);   // (the compass's needles and the torch's flames)
    slotSquareModel(world_);   // (the empty slot's square -- see gSlotModel)
    size_t barrelVoxN = 0;
    for (int c = 0; c < kCraftableN; ++c) {   // (every item's voxels for a barrel's build -- see barrelVoxBuild)
        const CraftShow &s = craftShow_[size_t(c)];
        barrelVoxBuild(world_, s, c, s.tool >= 0 ? held_.tool(s.tool).path : std::string());
        barrelVoxN += gBarrelVox[size_t(c)].size();
    }
    std::printf("  craft    %d of %d items on show (%zu voxels for the barrels' builds)\n", n, kCraftableN, barrelVoxN);
}

// ...AND INTO A RUNNING GAME, once: the bow's composed model is swapped for the base piece (the old one's GPU memory
// given back -- nothing else wears it)
template <class Show>   // (ForestApp::CraftShow, which is private -- deduced, it is never named here)
static void craftBowBaseLive(World &world, HeldItem &held, std::vector<Show> &show) {
    if (gCraftBowIsBase) return;
    gCraftBowIsBase = true;
    for (int c = 0; c < kCraftableN && c < int(show.size()); ++c) {
        auto &s = show[size_t(c)];
        if (std::string(kCraftables[c].tool) != "bow" || s.tool < 0 || s.model < 0) continue;
        VoxModel vm;
        std::string err;
        int sx = 0, sy = 0, sz = 0;
        if (!craftShowVox(kCraftables[c], held.tool(s.tool).path, &vm, &err)) return;
        const int m = world.addFlyerModel(vm, "craft bow (base)", &sx, &sy, &sz, false, 0);
        if (m < 0) return;
        world.releaseFlyerModel(s.model);
        s.model = m, s.sx = sx, s.sy = sy, s.sz = sz;
        // ...AND ITS COLOUR TABLE: the palette is full, so its colours are PRIVATE, and a model born after the load's
        // assignModelTables keeps matBase 0 and reads them out of the wood's table -- reds (user 2026-10-13: "the bows
        // color pallete is messed up"). Idempotent; it uploads.
        world.assignModelTables();
        std::printf("live: the crafting menu's bow is its base piece now (%dx%dx%d)\n", sx, sy, sz);
        std::fflush(stdout);
    }
}

// HOW FAST THE SHOWCASE TURNS, radians a second -- the item and the cost voxels under it alike. 0.45, down from 0.7:
// less turn a frame is less for Ray Reconstruction to blend across (user 2026-10-12: "better motion vectors on the
// rotating items ... better then it was before but could use improvements")
// 0 since 2026-11-18 (user: "stop rotating objects in the ui"): the items, cost voxels and empty squares hold still
static constexpr float kCraftSpinRad = 0.0f;
// ...BUT THE INVENTORY'S RING TURNS AGAIN (user 2026-11-20: "can you rotate the single voxels and the items in the inventory
// like it was before"): its items and its empty voxels at the old 0.45 rad/s; the crafting and the rest hold still
static constexpr float kRingSpinRad = 0.45f;

// THE SHOWCASE'S NUMBERS, WHOLE (user 2026-10-12: "remove the decimal in the crafting menu"): rounded DOWN, so it never
// shows more than you have -- 96 760 bits is "96 kb"
static std::string craftBitsLabel(uint64_t n) {
    static const char *kUnit[7] = {"b", "kb", "mb", "gb", "tb", "pb", "eb"};
    int u = 0;
    while (n >= 1000u && u < 6) n /= 1000u, ++u;
    return std::to_string(n) + " " + kUnit[u];
}

// (2026-10-15's free crafting -- every item affordable, for testing -- was removed 2026-10-17 at the user's word:
// an item is made only with the bits for it)
// ...AND BACK, ON A KEY (user 2026-10-18: "bring back the tab to craft anything"): with TAB HELD every item is made,
// whatever the voxel memory holds, and nothing is taken from it. `free` is the caller's tabHeld() -- and a DEVELOPER'S
// key only (user, same day: "make sure this tab feature is only on the developer build. the player.bat build doesnt have
// it"): never in the players' build (player.bat's --player, the installed voxelbit.exe -- Options::playerBuild).
static bool craftAffordable(const World &w, const Craftable &c, bool free = false) {
    if (free) return true;
    for (int j = 0; j < 3; ++j)
        if (c.kind[j] >= 0 && w.voxMem(c.kind[j]) < c.bits[j]) return false;
    return true;
}

// THE ROWS (user 2026-10-25): Craftable.row, 0 the tools dead ahead, +1 over them, -1 under them ("the future bottom
// section") -- any row from kCraftRowLo to kCraftRowHi that has an item. Each row's items in kCraftables order (those
// with a model), the one each row last had in the middle, and the rows' slide -- the vertical twin of craftItemSlide_
// (in rows: +1 the row now in the middle was one row up a moment ago)
static constexpr int kCraftRowLo = -2, kCraftRowHi = 2;
// ...AND THE INVENTORY'S ROWS (see ForestApp::invMode_ / refreshInv): each craftable's row there, three to a row in
// kCraftables order, -1000 where the hand does not carry it -- itemRow and the row range answer for whichever is up
// ...SEVEN TO A ROW (user 2026-10-25: "have each row be able to hold 7 items in the inventory. so 21 in total. when the
// amout of items go past 7, a new row is created" -- "keep the crafting menu the same"): a new row each seven
// ...FIVE since (user 2026-10-25: "make the inventory and crafting rows 5 long"): five to a row, four rows (twenty --
// kCraftSlots holds them)
// ...SEVEN TO A ROW, THREE ROWS, BOTH MENUS, FILLED MIDDLE - TOP - BOTTOM (user 2026-10-26: "stack items to be 5 across
// first, and then start stacking on the top row and eventually bottom row" -- "make it 7 items in a row, not 5. totaling
// 21 unique items" -- "organize the items correctly. for example all the stone tools on one row"): packRows lays what is
// shown (carried / makeable) by GROUP -- the stone tools, the stone weapons and the rod, the food and the fire, the
// esc menu's kit -- seven to a row, the middle row (0) first, then the top (+1), then the bottom (-1); a group that will
// not fit what is left of a row and would fit a whole one starts the next
// ...FIVE TO A ROW AGAIN, FIVE ROWS (user 2026-10-27: "IN THE inventory, only have 5 slots to a row, not 7"): a row holds
// what it shows; the 18 things carried need five rows of five by group (tools 4, weapons 3, food and fire 5, the kit 6) --
// the middle first, then over, under, over that, under that. Three rows show at a time round the selected one, as before
// ...THREE ROWS (user 2026-10-28: "only have there be 3 rows, not 5"): the 3 x 5 on screen is the whole grid -- the
// middle first, then over, then under; what does not fit in fifteen places is not shown
static constexpr int kInvPerRow = 5, kInvRowsMax = 3;
// (a barrel's storage: three across -- see tickCraft, user 2026-12-02 -- then ONE AT A TIME, the same day: "actually just
//  have one object at a time. not 3. but keep the animation": the middle place alone; the wheel slides the next one in)
static constexpr float kBarrelHalfShown = 0.5f;
static constexpr int kInvShown = 5;   // ...and a row shows all five, round the middle one (see tickCraft)
// ...THE INVENTORY'S RING EIGHT (user 2026-11-20: "make it 8 slots"): its rows are kInvRing wide -- rowW() -- while the
// crafting's grid and a barrel's storage keep kInvPerRow (eight across a grid would run off the screen). kRowMax sizes
// the arrays for either. gRowW is set by refreshInv for the menu it lays out
static constexpr int kInvRing = 8, kRowMax = 8;
static int gRowW = kInvPerRow;
static int rowW() { return gRowW; }
static constexpr int kPackRow[kInvRowsMax] = {0, 1, -1};
static constexpr int kNoRow = -1000;   // (packRows' "not on any row")
static int gInvRow[kCraftCap];
static int gCraftRow[kCraftCap];
// ...AND THE SLOT IN ITS ROW (0..kInvPerRow-1, -1 off the grid) -- a row is five PLACES now, not a list
static int gInvSlot[kCraftCap], gCraftSlot[kCraftCap];
// THE PLACES THE PLAYER CHOSE (user 2026-10-28, [caps] -- craftMoveKey): 1 + kPackRow index * kInvPerRow + slot, 0 for
// "packed by its group" -- each menu its own. An item put somewhere stays there (if it is not shown, its place waits)
static int gInvPlace[kCraftCap], gCraftPlace[kCraftCap];
static bool gInvMode = false;
static int craftGroup(int c) {
    const Craftable &k = kCraftables[c];
    // THE HAMMER WITH THE STONE TOOLS (user 2026-10-31: "I still dont see the hammer in the starter kit" -- the kit is 17
    // things for 15 places, and the Esc menu's group packs last: only the feather fit). It mends the cabin now ([F]): a
    // tool, the fifth on the tools' row
    if (std::string(k.tool) == "hammer") return 0;
    return k.invOnly && k.row == 0 ? 3 : k.row == 0 ? 0 : k.row < 0 ? 1 : 2;   // (an invOnly on a row of its own: that row's group -- the torch)
}
// ...THE CHOSEN PLACES FIRST (`place`, see gInvPlace), then the rest by group into the places left -- `slotOf`, each
// one's place in its row
template <class Has>
static void packRows(Has has, int *rowOf, int *slotOf = nullptr, const int *place = nullptr) {
    int slotTmp[kCraftableN];
    if (!slotOf) slotOf = slotTmp;
    const int W = rowW();
    bool taken[kInvRowsMax][kRowMax] = {};
    for (int c = 0; c < kCraftableN; ++c) rowOf[c] = kNoRow, slotOf[c] = -1;
    if (place)
        for (int c = 0; c < kCraftableN; ++c) {
            if (place[c] <= 0 || !has(c)) continue;
            const int p = place[c] - 1, r = p / W, s = p % W;
            if (r >= kInvRowsMax || taken[r][s]) continue;
            taken[r][s] = true, rowOf[c] = kPackRow[r], slotOf[c] = s;
        }
    const auto freeIn = [&](int r) {
        int n = 0;
        for (int s = 0; s < W; ++s) n += !taken[r][s];
        return n;
    };
    int r = 0;
    for (int g = 0; g < 4; ++g) {
        int n = 0;
        for (int c = 0; c < kCraftableN; ++c) n += craftGroup(c) == g && has(c) && rowOf[c] == kNoRow;
        if (!n) continue;
        // (a group that will not fit what is left of a part-used row, and would fit a whole one, starts the next)
        if (r < kInvRowsMax && freeIn(r) < W && freeIn(r) < n && n <= W) ++r;
        for (int c = 0; c < kCraftableN; ++c) {
            if (craftGroup(c) != g || !has(c) || rowOf[c] != kNoRow) continue;
            while (r < kInvRowsMax && freeIn(r) == 0) ++r;
            if (r >= kInvRowsMax) break;
            int s = 0;
            while (taken[r][s]) ++s;
            taken[r][s] = true, rowOf[c] = kPackRow[r], slotOf[c] = s;
        }
    }
    // ...AND WHAT DID NOT FIT, INTO THE PLACES LEFT EMPTY (a group starting a new row leaves the last one part full): a
    // row's spare slots before nothing at all
    for (int c = 0; c < kCraftableN; ++c) {
        if (!has(c) || rowOf[c] != kNoRow) continue;
        for (int rr = 0; rr < kInvRowsMax && rowOf[c] == kNoRow; ++rr)
            for (int s = 0; s < W; ++s)
                if (!taken[rr][s]) {
                    taken[rr][s] = true, rowOf[c] = kPackRow[rr], slotOf[c] = s;
                    break;
                }
    }
}
// ...AND THE CRAFTING SHOWS ONLY WHAT CAN BE MADE (user 2026-10-25: "in the crafting menu, only show items that can be
// crafted with the current voxels"): refreshInv's, each frame -- what the voxel memory holds enough of for
static bool gCraftOk[kCraftCap];
static int itemRow(int c) { return c < 0 || c >= kCraftableN ? kNoRow : gInvMode ? gInvRow[c] : gCraftRow[c]; }
static int itemSlot(int c) { return c < 0 || c >= kCraftableN ? -1 : gInvMode ? gInvSlot[c] : gCraftSlot[c]; }
// THE ITEM BEING MOVED ([caps], craftMoveKey): lifted out of its place and held in front of the middle one, nearer
// (user 2026-10-28: "when an item is being moved, have [it] come closer towards the player") -- -1 none; in the menu
// it was lifted in (gMoveInv). gNearItem eases its kMoveNearM in (lifted) and back out (put down) -- gNearK 0..1
static int gMoveItem = -1, gNearItem = -1;
static bool gMoveInv = false;
static float gNearK = 0.0f;
static constexpr float kMoveNearM = 1.1f;
// ...AND THE ONE IT SWAPPED WITH GLIDES TO ITS NEW PLACE (user 2026-10-29: "when swapping an item in the inventory with
// caps lock, have the item being swapped transition smoothly to the new location. not instant"): gGlideArm set by
// craftMoveKey; tickCraft then starts it where it was drawn last (gDrawnX/Y, the grid's metres) and eases the
// difference (gGlideX/Y) out
static bool gGlideArm[kCraftCap] = {};
static float gGlideX[kCraftCap] = {}, gGlideY[kCraftCap] = {};
static float gDrawnX[kCraftCap] = {}, gDrawnY[kCraftCap] = {};
static bool gDrawn[kCraftCap] = {};
static int rowLo() { return -1; }   // (three rows, 2026-10-28 -- was -2..2)
static int rowHi() { return 1; }
static float gCraftRowSlide = 0.0f;
// THE ROW IN THE MIDDLE, EMPTY OR NOT (user 2026-10-28: Shift + the wheel onto the empty glass rows too -- "i want it"):
// the grid is drawn round it and craftItem_ is the item in the middle of it, -1 on a row with nothing in it. kNoRow:
// choose one (the menu just opened, or changed mode) -- refreshInv
static int gSelRow = kNoRow;
// ...AND THE SLOT ALONG EACH ROW, EMPTY OR NOT (user 2026-10-28: "regular [scroll] still doesnt work. it should scroll
// through items on a single row"): the selection is a PLACE in the grid -- a row's items fill its slots from the first,
// the rest are glass -- and the plain wheel steps along all kInvShown of the MIDDLE row's ("only move the section in the
// middle when using just the scroll wheel" -- one column for the whole grid had turned all three); every row keeps its
// own, so a row comes back to the middle as it was left
static int gRowCol[8] = {};
static int &rowCol(int row) { return gRowCol[std::clamp(row - rowLo(), 0, 7)]; }

template <class Show>
static std::vector<int> craftRowItems(const std::vector<Show> &show, int row) {
    std::vector<int> out;
    for (int c = 0; c < kCraftableN && c < int(show.size()); ++c)
        if (itemRow(c) == row && show[size_t(c)].model >= 0) out.push_back(c);
    return out;
}

// the item in the place (row, col) -- -1, an empty one
template <class Show>
static int slotItem(const std::vector<Show> &show, int row, int col) {
    for (int c = 0; c < kCraftableN && c < int(show.size()); ++c)
        if (itemRow(c) == row && itemSlot(c) == col && show[size_t(c)].model >= 0) return c;
    return -1;
}

// THE NEXT ROW UP (dir +1) OR DOWN (-1) THAT HAS ITEMS -- SHIFT + WHEEL (user 2026-10-25: "when the player presses shift
// + scroll to scroll to the top section of the crafting menu. as well as the future bottom section"): up the wheel goes
// up, and it stops at the top and the bottom (`wrap` false); RIGHT CLICK goes round them all (`wrap` true). The row comes
// back with the item it had in the middle.
void ForestApp::cycleCraftRow(int dir, bool wrap) {
    if (craftShow_.empty() || dir == 0 || gSelRow == kNoRow) return;
    // (a barrel's screen: Shift + the wheel goes through what it holds as the wheel does -- cycleCraftItem; never an empty row)
    if (barrelOpen_ >= 0 && invMode_) {
        cycleCraftItem(dir);
        return;
    }
    // ...EVERY ROW NOW, THE EMPTY ONES TOO (user 2026-10-28): it went only to rows with items, so with one row of them
    // Shift + the wheel did nothing over the glass rows round it -- now one row a notch, round all of them
    const int lo = rowLo(), span = rowHi() - lo + 1;
    int to = gSelRow + dir;
    if (to < lo || to > rowHi()) {
        if (!wrap) return;   // (the top or the bottom: nothing past it)
        to = ((to - lo) % span + span) % span + lo;
    }
    // ...BUT THE INVENTORY'S RIGHT CLICK ONLY TO A ROW WITH SOMETHING IN IT (user 2026-11-21: "right clicking inside of
    // the inventory wheel... shows a new wheel with nothing in it.. prevent that from happening"): round the rows to the
    // next that holds an item; none but this one -- nothing happens
    if (invMode_ && wrap) {
        int k = 0;
        while (k < span - 1 && craftRowItems(craftShow_, to).empty()) {
            to += dir;
            if (to < lo || to > rowHi()) to = ((to - lo) % span + span) % span + lo;
            ++k;
        }
        if (to == gSelRow || craftRowItems(craftShow_, to).empty()) return;
    }
    gSelRow = to;
    craftItem_ = slotItem(craftShow_, gSelRow, rowCol(gSelRow));   // (that row as it was left -- rowCol)
    // (one row's height, the way it went -- round the end of the rows too, as the grid draws them)
    gCraftRowSlide = float(dir) * (fabsf(gCraftRowSlide) < 0.15f ? 1.0f : 0.25f);
    craftItemSlide_ = 0.0f;
    craftDenyMs_ = -1e9;
    toolSfx_.uiHover();
}

// [CAPS] OVER THE MENUS (user 2026-10-28 -- see app_input): no item lifted, the one in the middle is lifted (every
// item first pinned where it stands, so lifting one moves nothing else -- gInvPlace); one lifted, it is put down on the
// place in the middle now: empty, it goes there; taken, the two swap. Nothing in the middle to lift: the refusal sound
void ForestApp::craftMoveKey() {
    if (!craftOpen_ || gSelRow == kNoRow) return;
    int *place = invMode_ ? gInvPlace : gCraftPlace;
    const int *rowOf = invMode_ ? gInvRow : gCraftRow, *slotOf = invMode_ ? gInvSlot : gCraftSlot;
    const auto rowIdx = [](int row) {
        for (int k = 0; k < kInvRowsMax; ++k)
            if (kPackRow[k] == row) return k;
        return -1;
    };
    if (gMoveItem < 0) {
        if (craftItem_ < 0 || craftItem_ >= kCraftableN) {
            toolSfx_.craftDenied();
            return;
        }
        for (int c = 0; c < kCraftableN; ++c)
            if (rowOf[c] != kNoRow && slotOf[c] >= 0 && rowIdx(rowOf[c]) >= 0)
                place[c] = 1 + rowIdx(rowOf[c]) * rowW() + slotOf[c];
        gMoveItem = gNearItem = craftItem_, gMoveInv = invMode_;
        toolSfx_.pickedUp();
        return;
    }
    const int k = rowIdx(gSelRow);
    if (k < 0) return;
    const int to = 1 + k * rowW() + rowCol(gSelRow), there = slotItem(craftShow_, gSelRow, rowCol(gSelRow));
    if (there >= 0 && there != gMoveItem) place[there] = place[gMoveItem], gGlideArm[there] = true;   // (taken: the two swap)
    place[gMoveItem] = to;
    craftItem_ = gMoveItem, gMoveItem = -1;   // (gNearItem eases it back into its place -- tickCraft)
    toolSfx_.pickedUp();
}

std::string ForestApp::craftWhere() const {
    const bool on = craftItem_ >= 0 && craftItem_ < kCraftableN;
    return "row " + std::to_string(gSelRow) + " slot " + std::to_string(rowCol(gSelRow)) + ", " +
           (on ? std::string(kCraftables[craftItem_].tool) : std::string("(empty)"));
}

void ForestApp::cycleCraftItem(int dir) {
    if (craftShow_.empty() || dir == 0 || gSelRow == kNoRow) return;
    // A BARREL WITH THINGS IN IT: THE WHEEL GOES FROM ONE TO THE NEXT, never onto an empty place (user 2026-12-02: "if there
    // are items in the barrel, dont show the empty voxel at all") -- through all it holds, row after row (kPackRow order);
    // one thing alone: nothing to step to
    if (barrelOpen_ >= 0 && invMode_) {
        struct At { int row, slot; };
        std::vector<At> all;
        for (int r : kPackRow)
            for (int s = 0; s < rowW(); ++s)
                if (slotItem(craftShow_, r, s) >= 0) all.push_back({r, s});
        if (!all.empty()) {
            int cur = -1;
            for (int k = 0; k < int(all.size()); ++k)
                if (all[size_t(k)].row == gSelRow && all[size_t(k)].slot == rowCol(gSelRow)) cur = k;
            const int nAll = int(all.size());
            const int next = cur < 0 ? 0 : ((cur + dir) % nAll + nAll) % nAll;
            if (next == cur) return;
            const At to = all[size_t(next)];
            // (ALWAYS ONE PLACE THE WAY THE WHEEL WENT -- user 2026-12-02: "when scrolling in the barrel, keep the scroll going
            //  in the same direction repeatedly, dont reverse the scroll direction": the slide was the places between the two,
            //  so wrapping from the last back to the first came in from the other side, and a row change slid it across;
            //  one place by `dir`, whatever the jump -- the next comes in from the same side every notch)
            craftItemSlide_ = std::clamp(craftItemSlide_ + float(dir), -2.0f, 2.0f);
            gCraftRowSlide = 0.0f;
            gSelRow = to.row, rowCol(to.row) = to.slot;
            craftItem_ = slotItem(craftShow_, gSelRow, to.slot);
            toolSfx_.uiHover();
            craftDenyMs_ = -1e9;
            return;
        }
    }
    // (ROUND ITS OWN ROW, as it always was -- right click / Shift + the wheel change the row, cycleCraftRow)
    // ...EVERY SLOT OF IT, THE EMPTY ONES TOO (2026-10-28 -- see rowCol): one a notch, round all kInvShown -- this row only
    int &col = rowCol(gSelRow);
    col = ((col + dir) % rowW() + rowW()) % rowW();
    craftItem_ = slotItem(craftShow_, gSelRow, col);
    toolSfx_.uiHover();
    // A STEP FROM REST SLIDES IN FROM A WHOLE STEP OVER; ONE WHILE IT IS STILL SLIDING ONLY NUDGES IT (user 2026-10-12:
    // "when scrolling quickly in the crafting menu, the items get stuck to one side of the screen"): the slide was ADDED,
    // up to 2 steps, and a quick wheel re-added it every notch, so the item sat out at the side for as long as you scrolled
    // ...ADDED TO WHAT IS LEFT OF THE LAST ONE NOW (user 2026-10-31: "when scrolling in the menus... the items glitch out ...
    // only when scrolling with just the scroll wheel"): the nudge SET the slide to a quarter step while one was still
    // running, so every quick notch threw each item ~1.25 places back in one frame. The step moves every item one place,
    // the slide takes that place back -- slide + dir keeps each where it was drawn; held to 2 places (past that it snaps), and
    // it settles faster the further it has to go (tickCraft), so a fast wheel does not leave them out at the side
    craftItemSlide_ = std::clamp(craftItemSlide_ + float(dir), -2.0f, 2.0f);
    craftDenyMs_ = -1e9;
}

static constexpr double kCraftAbsorbMs = 360.0;
static struct {
    double t0 = -1e9;   // when it was made
    int item = -1;      // kCraftables index
    Vec3 from{0.0f, 0.0f, 0.0f};
    bool landed = true;
    // ...OR, FROM THE INVENTORY, INTO THE HAND (user 2026-10-25: "let the player left click in the inventory menu on an
    // item to select the item and it smoothly transfers to hand"): the same flight to the hand's place, low on the right;
    // as it arrives the hand takes `tool` and the menu goes (invTake / tickCraft)
    bool toHand = false;
    int tool = -1;
} gCraftAbsorb;
static bool gInvHandDone = false;   // the inventory's flight landed this frame: the hand takes it (end of tickCraft)
static bool gAbsorbBarrel = false;  // the flight on its way is OUT OF A BARREL (barrelTake): eased to the hand -- drawFlight
extern int gHeldRetractTool;        // the menu's hand lowered out of frame as an item flies into it (helditem.cpp, xform)
extern float gHeldRetractK;
static Vec3 gCraftItemAt{0.0f, 0.0f, 0.0f};   // where the showcase's item was drawn last (tickCraft)
Vec3 invShownItemAt() { return gCraftItemAt; }   // (the inventory's Q throws from there -- platform/app_input.cpp)

// -- THE INVENTORY'S ROWS (see invMode_): every craftable the hand carries (a pile with something on it), three to a row
//    in kCraftables order; the middle moved onto one it carries if the one it was on is gone -- filling up from empty as
//    things are gathered and made
void ForestApp::refreshInv() {
    gInvMode = invMode_;
    gRowW = invMode_ && barrelOpen_ < 0 ? kInvRing : kInvPerRow;   // (the inventory's ring 8 a row -- see kInvRing)
    // ...A BARREL'S SCREEN IS THIS ONE OVER WHAT THE BARREL HOLDS (see barrelOpen_, PlacedBarrel::items)
    if (barrelOpen_ >= 0 && invMode_) packRows([&](int c) { return barrelHolds(barrelOpen_, c) > 0; }, gInvRow, gInvSlot, nullptr);
    else packRows([&](int c) { return carriedItem(c); }, gInvRow, gInvSlot, gInvPlace);
    // A BARREL'S SCREEN OPENS ON WHAT IT HOLDS (user 2026-12-02: "so the item went to the barrel, but it doesnt show in the
    // inventory of the barrel"): it showed the place the inventory's ring was left on -- with one place shown (kBarrelHalfShown)
    // that was an empty one beside the stored apple. Each time a barrel's screen comes up: its first row with anything, at
    // the first place in it that holds something
    {
        static int barrelSelFor = -1;
        if (barrelOpen_ >= 0 && invMode_) {
            // (...and again whenever the place shown is empty while it holds something -- the last of one taken out: user
            //  2026-12-02, "if there are items in the barrel, dont show the empty voxel at all")
            if (barrelSelFor != barrelOpen_ || gSelRow == kNoRow || slotItem(craftShow_, gSelRow, rowCol(gSelRow)) < 0) {
                barrelSelFor = barrelOpen_;
                for (int r : kPackRow) {
                    int bestS = 1 << 30;
                    for (int c = 0; c < kCraftableN; ++c)
                        if (gInvRow[c] == r && gInvSlot[c] >= 0) bestS = std::min(bestS, gInvSlot[c]);
                    if (bestS < (1 << 30)) {
                        gSelRow = r, rowCol(r) = bestS;
                        break;
                    }
                }
            }
        } else {
            barrelSelFor = -1;
        }
    }
    static const bool kInvLog = std::getenv("V2_INV_LOG") != nullptr;   // (a TEST: where each carried thing went)
    if (kInvLog && invMode_) {
        static int logged = 0;
        if (logged++ == 0)
            for (int c = 0; c < kCraftableN; ++c) {
                const int t = c < int(craftShow_.size()) ? craftShow_[size_t(c)].tool : -1;
                std::printf("inv: %-16s tool %3d carried %d model %d -> row %d slot %d\n", kCraftables[c].tool, t,
                            t >= 0 && held_.tool(t).carried ? 1 : 0, c < int(craftShow_.size()) ? craftShow_[size_t(c)].model : -1,
                            gInvRow[c], gInvSlot[c]);
            }
    }
    // THE CRAFTING'S: what the voxels can make now (gCraftOk -- TAB's free crafting, a developer's, makes everything);
    // the item in the middle, once it cannot be made (the last one just made it), gives way to the next that can on its
    // own row, else the first that can anywhere -- none: the menu shows nothing
    // ...NOR WHAT IS ALREADY CARRIED AND DOES NOT STACK (user 2026-10-28: "if the player has an item that is not stackable
    // in their inventory, then it will not display in the crafting section. the tools/weapons are an example") -- craftMake
    // refuses it anyway ("you already have the ..."); a steak's pile still shows
    const bool free = tabHeld() && opt_.background;
    const auto haveOne = [&](int c) {
        const int t = c < int(craftShow_.size()) ? craftShow_[size_t(c)].tool : -1;
        return held_.ready() && t >= 0 && held_.tool(t).carried && !held_.stacks(t);
    };
    for (int c = 0; c < kCraftableN; ++c)
        gCraftOk[c] = !kCraftables[c].invOnly && !haveOne(c) && craftAffordable(world_, kCraftables[c], free);
    packRows([&](int c) { return gCraftOk[c] && c < int(craftShow_.size()) && craftShow_[size_t(c)].model >= 0; }, gCraftRow,
             gCraftSlot, gCraftPlace);
    // THE ONE IN THE MIDDLE IS THE SLOT IN THE MIDDLE (gSelRow and its rowCol -- user 2026-10-28, the wheel and Shift + the
    // wheel over the empty places too): opened, the slot of what it had, else the first slot of the first row with
    // anything (the middle row, then over, under ...); then whatever is in that slot, -1 for glass. And when the one in
    // the middle GOES (made, eaten, dropped) and leaves its row empty, the first row that has anything, as before -- only
    // a place you went to yourself stays empty
    const int *rowOf = invMode_ ? gInvRow : gCraftRow;
    const bool had = craftItem_ >= 0 && craftItem_ < kCraftableN;
    const auto firstRowWith = [&]() {
        for (int r : kPackRow)
            for (int c = 0; c < kCraftableN; ++c)
                if (rowOf[c] == r) return r;
        return kNoRow;
    };
    if (gSelRow == kNoRow) {
        gSelRow = had && rowOf[craftItem_] != kNoRow ? rowOf[craftItem_] : firstRowWith();
        if (gSelRow == kNoRow) gSelRow = 0;
        else if (had && rowOf[craftItem_] == gSelRow && itemSlot(craftItem_) >= 0)
            rowCol(gSelRow) = itemSlot(craftItem_);
    }
    int now = slotItem(craftShow_, gSelRow, rowCol(gSelRow));
    if (now < 0 && had && craftRowItems(craftShow_, gSelRow).empty() && firstRowWith() != kNoRow) {
        gSelRow = firstRowWith();
        const std::vector<int> items = craftRowItems(craftShow_, gSelRow);
        rowCol(gSelRow) = items.empty() ? 0 : std::max(0, itemSlot(items[0]));
        now = slotItem(craftShow_, gSelRow, rowCol(gSelRow));
    }
    craftItem_ = now;
}

// THE WHEEL IN THE HAND, ROUND ITS ROW (user 2026-10-25: "when the player is on a specific row in the inventory. only
// let the player scroll through those items in first person"): the inventory's rows as refreshInv lays them (what is
// carried, in kCraftables' order, kInvPerRow to a row) -- the held item's row is the wheel's, round and round
// ...AND THE EMPTY HAND ON EVERY ROW (user 2026-10-25: "always have the hand be an empty space on every row"): the bare
// arm's slot last in each row's turn, the row it was reached from kept (gHandRow) so the wheel goes on round that one;
// anything else in the hand (the menu's pencil, a level's gun) walks the whole kit as before
// ...ITS ROWS THE INVENTORY'S OWN (packRows, user 2026-10-26: seven to a row, by group)
static int gHandRow = 0;
bool ForestApp::carriedItem(int c) const {
    if (c < 0 || c >= int(craftShow_.size()) || !held_.ready()) return false;
    const CraftShow &s = craftShow_[size_t(c)];
    if (s.model < 0 || s.tool < 0) return false;
    return held_.tool(s.tool).carried && !(held_.stacks(s.tool) && held_.tool(s.tool).stack <= 0);
}
void ForestApp::cycleHandInRow(int d) {
    int rowOf[kCraftableN];
    int slotOf[kCraftableN];
    const int wWas = gRowW;
    gRowW = kInvRing;   // (the inventory's rows, eight wide -- whichever menu was laid out last)
    packRows([&](int c) { return carriedItem(c); }, rowOf, slotOf, gInvPlace);
    gRowW = wWas;
    auto rowTools = [&](int r) {   // the row's tools, in the inventory's order (the menu's pencil, the feather, not)
        std::vector<int> out;
        for (int c = 0; c < kCraftableN; ++c)
            if (rowOf[c] == r && !menuHandTool(craftShow_[size_t(c)].tool)) out.push_back(craftShow_[size_t(c)].tool);
        return out;
    };
    int bare = -1;
    for (int i = 0; i < held_.count() && bare < 0; ++i)
        if (held_.tool(i).bare >= 0) bare = i;
    const int sel = held_.selected();
    int selRow = -1000;
    for (int c = 0; c < kCraftableN && c < int(craftShow_.size()); ++c)
        if (rowOf[c] != kNoRow && craftShow_[size_t(c)].tool == sel && !menuHandTool(sel)) selRow = rowOf[c];
    bool anyRow = false;
    for (int r : kPackRow) anyRow = anyRow || !rowTools(r).empty();
    if (selRow != kNoRow) gHandRow = selRow;
    else if (sel != bare || bare < 0 || !anyRow) {
        held_.cycle(d);
        return;
    }
    if (rowTools(gHandRow).empty())
        for (int r : kPackRow)
            if (!rowTools(r).empty()) { gHandRow = r; break; }
    std::vector<int> row = rowTools(gHandRow);
    if (bare >= 0) {
        held_.give(bare);   // (its slot is always there to go to)
        row.push_back(bare);
    }
    const int n = int(row.size());
    if (n < 2) return;
    const int p = int(std::find(row.begin(), row.end(), sel) - row.begin());
    held_.select(row[size_t(((p < n ? p : 0) + d) % n + n) % n]);
}

// THE HAND OVER THE SHOWCASE: the hammer (featherTool_) over the crafting, the feather (invHandTool_) over the
// inventory (user 2026-10-28: "when pressing x for crafting, place a hammer in the right hand as before. when pressing e
// for inventory, place the feather" -- the inventory had the bare arm since 10-25, the crafting the pencil since 10-12);
// the other one put away. No feather loaded: the bare arm, as it was
void ForestApp::showcaseHand() {
    if (!held_.ready()) return;
    // NO FEATHER OVER THE INVENTORY (user 2026-11-29: "remove the feather when in the inventory"): the empty hand there now
    // (below) -- the feather's slot kept, stowed; kInvFeather brings it back
    constexpr bool kInvFeather = false;
    const int want = invMode_ ? (kInvFeather ? invHandTool_ : -1) : featherTool_, other = invMode_ ? featherTool_ : invHandTool_;
    if (other >= 0) held_.stow(other);
    if (invMode_ && !kInvFeather && invHandTool_ >= 0) held_.stow(invHandTool_);
    if (want >= 0) {
        held_.give(want), held_.select(want);
        return;
    }
    if (!invMode_) return;
    for (int i = 0; i < held_.count(); ++i)
        if (held_.tool(i).bare >= 0) {
            held_.give(i);
            held_.select(i);
            break;
        }
}

// X (crafting) / E (the inventory): opened in that mode; the other's key over it switches it; its own key puts it away
void ForestApp::openShowcase(bool inventory) {
    // NOT IN fps.bat (user 2026-11-09: "remove the crafting and inventoy ui's from fps.bat"): its kit is the two guns,
    // handed over and never crafted -- X and E open nothing in a level
    // ...NOR IN A VEHICLE (user 2026-11-14: "remove crafting and inventory menus when in a vehicle" + "keep esc ui for
    // now"): at the wheel or the stick, X and E open nothing -- the Esc menu is its own path and stays
    // ...BUT THE INVENTORY IN THE CANOE (user 2026-11-28: "also let me open the inventory while on the boat by pressing e"):
    // you sit in it with your things in hand (the rod, the oar) -- E opens what you carry there; crafting stays shut
    const bool canoeInv = inventory && car_.on && carSpec_.name == "canoe";
    if (world_.levelOn() || (car_.on && !canoeInv)) {
        if (craftOpen_) setCraftOpen(false);
        return;
    }
    if (craftOpen_ && invMode_ == inventory) {
        setCraftOpen(false);
        return;
    }
    // UI.BAT'S KIT (user 2026-11-20: "put the hunting rifle, pick, and carrot in the inventory"): the first inventory of a
    // ui.bat session (its start: "--cmd-at 60 ypanel") hands over the three -- a file static, so once a session (a live
    // reload of this file would hand them again; carried ones are left as they are)
    {
        static bool uiKitGiven = false;
        const wchar_t *cl = ::GetCommandLineW();
        if (inventory && !uiKitGiven && cl && std::wcsstr(cl, L"--cmd-at 60 ypanel")) {
            uiKitGiven = true;
            for (const char *want : {"hunting rifle", "stone pick", "carrot", "stone axe", "apple"})   // (the axe -- "add an axe to the inventory", 2026-11-20)
                for (int i = 0; i < held_.count(); ++i)
                    if (held_.tool(i).name && std::string(held_.tool(i).name) == want && !held_.tool(i).carried) {
                        held_.give(i);
                        std::printf("v2: ui.bat kit -- %s into the inventory\n", want);
                    }
            std::fflush(stdout);
        }
    }
    const bool was = craftOpen_;
    invMode_ = inventory;
    gSelRow = kNoRow;   // (choose the row again, for this menu -- refreshInv)
    // THE ONE IN THE HAND AT THE TOP (user 2026-11-20: "when scrolling through items in hand... make sure that the item is
    // at the top of the inventory when the item is also in hand"): the inventory opens chosen on what the hand holds --
    // refreshInv then takes its row and its place, the ring's top; a bare hand keeps the last one chosen
    if (inventory && held_.ready())
        for (int c = 0; c < kCraftableN && c < int(craftShow_.size()); ++c)
            if (craftShow_[size_t(c)].tool == held_.selected() && carriedItem(c)) {
                craftItem_ = c;
                break;
            }
    refreshInv();
    craftItemSlide_ = 0.0f, gCraftRowSlide = 0.0f, craftDenyMs_ = -1e9;
    if (!was) setCraftOpen(true);
    else showcaseHand(), toolSfx_.menuOpened(), tickCraft(0.0f);   // (the hammer or the feather, for the mode it is now)
}

// A LEFT CLICK OVER THE INVENTORY: the one in the middle into the hand, and the menu away (setCraftOpen gives the hand
// craftPrevTool_ back as it closes -- this one now)
void ForestApp::invTake() {
    refreshInv();
    // AN EMPTY PLACE TAKES THE EMPTY HAND (user 2026-11-24: "let the player be able to select an empty slot on the inventory
    // and it changes to the empty hand"): the bare arm into the hand and the menu away, as an item's landing does
    if (craftOpen_ && invMode_ && barrelOpen_ < 0 && craftItem_ < 0 && held_.ready() &&
        simMs_ - gCraftAbsorb.t0 >= kCraftAbsorbMs + 60.0) {
        int bare = -1;
        for (int i = 0; i < held_.count() && bare < 0; ++i)
            if (held_.tool(i).bare >= 0) bare = i;
        if (bare >= 0) {
            held_.give(bare);
            craftPrevTool_ = bare;
            std::printf("v2: inventory -- an empty place: the empty hand%c", 10);
            std::fflush(stdout);
            setCraftOpen(false);
            return;
        }
    }
    // (-1000: not carried -- the bottom row is -1 since packRows, and its things were refused: "I cant left click on
    //  everything in the inventory like the feather", user 2026-10-26)
    if (!craftOpen_ || !invMode_ || craftItem_ < 0 || craftItem_ >= int(craftShow_.size()) || gInvRow[craftItem_] <= -1000) {
        toolSfx_.craftDenied();
        return;
    }
    const int t = craftShow_[size_t(craftItem_)].tool;
    if (t < 0) return;
    if (simMs_ - gCraftAbsorb.t0 < kCraftAbsorbMs + 60.0) return;   // (one already on its way)
    // IT FLIES TO THE HAND (see gCraftAbsorb.toHand): from where it floats, spinning up, into the hand's place -- and
    // as it arrives the hand takes it and the menu goes (tickCraft, gInvHandDone)
    gCraftAbsorb.t0 = simMs_, gCraftAbsorb.item = craftItem_, gCraftAbsorb.from = gCraftItemAt, gCraftAbsorb.landed = false;
    gCraftAbsorb.toHand = true, gCraftAbsorb.tool = t;
    gAbsorbBarrel = false;
    std::printf("v2: inventory -- %s on its way to the hand%c", kCraftables[craftItem_].tool, 10);
    std::fflush(stdout);
}

// ...AND OVER A BARREL'S STORAGE: the one in the middle out of the barrel, the whole pile back in the kit, and it flies
// to the hand as the inventory's does (the menu going as it lands). False: nothing in the middle (the click puts the
// storage away -- app_input)
bool ForestApp::barrelTake() {
    if (barrelOpen_ < 0 || barrelOpen_ >= int(barrels_.size()) || !craftOpen_ || !invMode_) return false;
    refreshInv();
    if (craftItem_ < 0 || craftItem_ >= int(craftShow_.size()) || gInvRow[craftItem_] <= -1000) return false;
    const int t = craftShow_[size_t(craftItem_)].tool;
    if (t < 0) return false;
    if (simMs_ - gCraftAbsorb.t0 < kCraftAbsorbMs + 60.0) return true;   // (one already on its way)
    // ...THE RIGHT CLICK ON THE ITEM ITSELF (user 2026-12-02: "instead of left click, make it right click on the item itself to
    // drag into inventory"): the crosshair's ray through the item's ball -- half its longest side, and a hand's width
    // more; off it, false (app_input: the right click puts the storage away)
    {
        const CraftShow &s = craftShow_[size_t(craftItem_)];
        const float rad = 0.5f * float(std::max(s.sx, std::max(s.sy, s.sz))) * VOXEL_M + 0.1f;
        const Vec3 eye = player_.eyePosition(), dir = forward(), to = gCraftItemAt - eye;
        const float along = dot(to, dir);
        if (along <= 0.0f || dot(to, to) - along * along > rad * rad) return false;
    }
    auto &items = barrels_[size_t(barrelOpen_)].items;
    const auto it = std::find_if(items.begin(), items.end(), [&](const std::pair<int, int> &p) { return p.first == craftItem_; });
    if (it == items.end() || it->second <= 0) return false;
    const int n = it->second;
    items.erase(it);
    if (held_.pendingStack_.size() < size_t(held_.count())) held_.pendingStack_.resize(size_t(held_.count()), 0);
    held_.pendingStack_[size_t(t)] = n;   // (give() restores the pile)
    // (NOT IN THE HAND YET -- user 2026-12-02: "the apple for example, appears insteantly in my hand, while the apple from
    //  the barrel comes to the hand": give() puts a new thing straight into an empty hand. The hand keeps what it had till
    //  the flight lands -- tickCraft's gInvHandDone, selectNow there)
    const int selWas = held_.ready() ? held_.selected() : -1;
    const bool shownWas = held_.shown;
    held_.give(t);
    if (selWas >= 0 && held_.selected() != selWas) held_.selectNow(selWas), held_.shown = shownWas;
    saveBarrels();
    gCraftAbsorb.t0 = simMs_, gCraftAbsorb.item = craftItem_, gCraftAbsorb.from = gCraftItemAt, gCraftAbsorb.landed = false;
    gCraftAbsorb.toHand = true, gCraftAbsorb.tool = t;
    gAbsorbBarrel = true;   // (eased to the hand -- drawFlight)
    std::printf("v2: %d x %s out of the barrel, on its way to the hand%c", n, kCraftables[craftItem_].tool, 10);
    std::fflush(stdout);
    return true;
}

// ENTER: the bits taken, the item in the inventory -- a tool you already carry is not made twice (a steak stacks);
// without the bits it flashes red (tickCraft)
// THE MADE ITEM FLIES INTO YOU (user 2026-10-12: "when I craft something, bring the item into the player like the
// player is absorbing it"): from where it floated to your chest over kCraftAbsorbMs, quickening and spinning up, gone
// as it arrives (with the pick-up sound) -- then the showcase puts its item back. File-level, not members: the game
// takes it live (a new member is a restart).

bool ForestApp::craftMake() {
    if (!craftOpen_ || craftItem_ < 0 || craftItem_ >= int(craftShow_.size())) return false;
    const Craftable &c = kCraftables[craftItem_];
    const CraftShow &s = craftShow_[size_t(craftItem_)];
    if (s.tool < 0) return false;
    if (simMs_ - gCraftAbsorb.t0 < kCraftAbsorbMs) return false;   // one at a time: the last is still on its way
    if (held_.tool(s.tool).carried && !held_.stacks(s.tool)) {
        parrotNote_ = std::string("you already have the ") + c.tool;
        parrotNoteAtMs_ = simMs_;
        return false;
    }
    // A FULL PILE TAKES NO MORE (user 2026-10-17: "if the hand held items is maxed at 10, dont let the player craft
    // anymore. apply the same red cancel thing that you play when theres not enough bits") -- the same refusal as below
    const bool full = held_.tool(s.tool).carried && held_.stacks(s.tool) && held_.tool(s.tool).stack >= HeldItem::kStackMax;
    const bool free = tabHeld() && opt_.background;   // (TAB held, a developer: free -- see craftAffordable)
    if (full || !craftAffordable(world_, c, free)) {
        craftDenyMs_ = simMs_;
        toolSfx_.craftDenied();   // (the tool flashes red with it)
        return false;
    }
    for (int j = 0; j < 3 && !free; ++j)
        if (c.kind[j] >= 0) world_.takeVox(c.kind[j], c.bits[j]);
    held_.give(s.tool);
    toolSfx_.uiHover();
    // (no "crafted: ..." note -- user 2026-10-12: "remove the crafted "steak" text when crafting something": the item
    //  flying into you says it)
    gCraftAbsorb.t0 = simMs_, gCraftAbsorb.item = craftItem_, gCraftAbsorb.from = gCraftItemAt, gCraftAbsorb.landed = false;
    // (to the chest: made, not taken -- but A TOOL INTO THE HAND, user 2026-11-01: "the hammer doesnt go smoothly to the hand
    //  when crafted": one that does not stack lands in the hand as the inventory's take does, the menu closing on it)
    gCraftAbsorb.toHand = !held_.stacks(s.tool);
    gAbsorbBarrel = false;
    gCraftAbsorb.tool = gCraftAbsorb.toHand ? s.tool : -1;
    std::printf("v2: crafted a %s\n", c.tool);
    std::fflush(stdout);
    // THE FIRST STONE TOOL IS A DISCOVERY (user 2026-10-13: "when the player makes a stone tool/weapon, give the
    // discovery advancement with the 8bit jingle and call it stone age"): anything made with stone in it -- the
    // banner and v1's jingle (unlockAch), once
    for (int j = 0; j < 3; ++j)
        if (c.kind[j] == kVkStone) {
            unlockAch("stone_age", "stone age");
            break;
        }
    saveVoxMem();
    return true;
}

// THE VOXEL MEMORY KEPT BETWEEN LAUNCHES -- beside the settings, every ~10 s and at exit; never from a test
static std::string voxMemFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-voxels.txt" : std::string();
}

void ForestApp::loadVoxMem() {
    const std::string path = voxMemFile();
    if (path.empty()) return;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    char name[32] = {};
    unsigned long long n = 0;
    while (std::fscanf(f, "%31s %llu", name, &n) == 2)
        for (int k = 0; k < kVoxKinds; ++k)
            if (std::string(name) == voxKindName(k) || (k == kVkLeaves && std::string(name) == "leaves"))   // (its old name)
                world_.setVoxMem(k, uint64_t(n));
    std::fclose(f);
}

void ForestApp::saveVoxMem() const {
    if (opt_.background || !opt_.shotPath.empty() || freshEachLaunch()) return;
    const std::string path = voxMemFile();
    if (path.empty()) return;
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        for (int k = 0; k < kVoxKinds; ++k) {
            const uint64_t n = world_.voxMem(k);
            std::fprintf(f, "%s %llu\n", voxKindName(k), (unsigned long long)n);
        }
        std::fclose(f);
    }
}

void ForestApp::tickCraft(float dt) {
    // THE HAND STEPS ASIDE FOR WHAT FLIES INTO IT (user 2026-12-03: "have the hand smoothly retract from the screen instead
    // of instatnly dissapearing"): while an item is on its way to the hand, the menu's own hand (the empty arm over the
    // inventory and a barrel, the hammer over the crafting) sinks out of frame on the flight's own smoothstep, gone by the
    // time the item lands -- and held down through the swap's drop after it (xform), let go once it is no longer drawn
    if (craftOpen_ && gCraftAbsorb.toHand && !gCraftAbsorb.landed && held_.ready()) {
        const int sel = held_.selected();
        if (gHeldRetractTool < 0 && (menuHandTool(sel) || held_.tool(sel).bare >= 0)) gHeldRetractTool = sel;
        if (gHeldRetractTool >= 0) {
            const float u = std::clamp(float((simMs_ - gCraftAbsorb.t0) / kCraftAbsorbMs), 0.0f, 1.0f);
            gHeldRetractK = u * u * (3.0f - 2.0f * u);
        }
    } else if (gHeldRetractTool >= 0) {
        if (!held_.ready() || held_.drawnTool() != gHeldRetractTool) {
            gHeldRetractTool = -1, gHeldRetractK = 0.0f;
        } else if (held_.selected() == gHeldRetractTool) {
            // (no item took its place -- the menu shut mid-flight on the hand it opened with: it comes back up, smoothly)
            gHeldRetractK = std::max(0.0f, gHeldRetractK - dt / 0.25f);
            if (gHeldRetractK <= 0.0f) gHeldRetractTool = -1;
        }
    }
    craftBowBaseLive(world_, held_, craftShow_);
    if (!gCraftBowTabled) {   // the running game's bow, swapped in before its table was given (see craftBowBaseLive)
        gCraftBowTabled = true;
        world_.assignModelTables();
    }
    if (!gCraftFramesMade && !craftShow_.empty()) {   // a running game's torch and compass frames, lost with a reload's statics
        craftFrameModels(world_, craftShow_);
        world_.assignModelTables();
        std::printf("live: the showcase's torch burns and its compass swings again (%zu flame frames)\n", gCraftTorchModels.size());
        std::fflush(stdout);
    }
    if (!gSlotMade) {   // a running game's square (lost with a reload's statics, or an older colour): made again, gold
        slotSquareModel(world_);
        world_.assignModelTables();   // (its colour's table -- the bow's lesson: a model born after the load reads reds without)
        std::printf("live: the menus' empty squares are solid white now\n");
        std::fflush(stdout);
    }
    if (craftOpen_ && pauseOpen_) setCraftOpen(false);   // the ESC menu takes the space in front of you
    {   // (A TEST: V2_CRAFT_SHOT=1 opens the inventory once, for a --shot-ui of its empty slots -- 2026-11-07)
        // (...ITS NUMBER THE SECOND IT OPENS AT -- 2026-11-28, the canoe's centred ring: after a --cmd-at "canoe" boards it)
        static const char *kCraftShotE = std::getenv("V2_CRAFT_SHOT");
        static const bool kCraftShot = kCraftShotE != nullptr;
        static const double kCraftShotMs = kCraftShot ? std::max(0.0, std::atof(kCraftShotE)) * 1000.0 : 0.0;
        static bool shotOpened = false;
        if (kCraftShot && !shotOpened && !pauseOpen_ && (kCraftShotMs <= 1000.0 || simMs_ >= kCraftShotMs)) { shotOpened = true; setCraftOpen(true); }
    }
    craftClock_ += dt;
    knifeUpright(held_);   // (the diamond knife's pitch -- see knifeUpright)
    // A NEW ITEM ON THE TABLE, IN A RUNNING GAME (see kCraftCap): its showcase model made now, as loadCraftItems makes them
    if (!craftShow_.empty() && int(craftShow_.size()) < kCraftableN && world_.flyersLoaded()) {
        const int from = staleShowFrom(craftShow_, held_);   // (entries reordered live are made again too)
        (void)(!opt_.playerSaves && addMetalTools(world_, held_));   // (the metal tools, in the hand's list first -- the developer's only)
        craftShow_.resize(size_t(kCraftableN));
        int made = 0;
        for (int c = from; c < kCraftableN; ++c) {
            CraftShow &s = craftShow_[size_t(c)];
            for (int i = 0; i < held_.count(); ++i)
                if (held_.tool(i).name && std::string(held_.tool(i).name) == kCraftables[c].tool) s.tool = i;
            if (s.tool < 0) continue;
            VoxModel vm;
            std::string err;
            if (!craftShowVox(kCraftables[c], held_.tool(s.tool).path, &vm, &err)) continue;
            const size_t forcedWas = world_.forcedColour_.size();
            s.model = world_.addFlyerModel(vm, std::string("craft ") + kCraftables[c].tool, &s.sx, &s.sy, &s.sz, false, 0);
            world_.forcedColour_.resize(forcedWas);
            made += s.model >= 0;
        }
        world_.assignModelTables();
        std::printf("live: %d new item(s) on the inventory's table, %d shown\n", kCraftableN - from, made);
        std::fflush(stdout);
    }
    // ...EXCEPT A BARREL'S STORAGE, WHICH STANDS OVER THE BARREL (user 2026-11-02: "have the ui be placed above the barrel
    // in the world itself. not the players ui" + "the players ui navigation tools still work here"): pinned there, turned
    // to face you as you walk round it -- the wheel, Shift + the wheel and the clicks work on it as on the inventory (they
    // only ever moved the selection, never asked where it stood). Walked away from, it puts itself away.
    // ...AT THE INVENTORY'S SIZE ON SCREEN (user 2026-11-02: "make the storage ui the same size as the other uis. its a
    // bit too big"): the E menu stands 3.75 m out (`reach` below) and a barrel is opened from much closer, so the
    // panel is scaled -- everything, round its own middle -- by how far it stands over the reach, fixed as it comes up
    // (a panel that shrank as you walked up to it would not read as a thing in the world)
    static int barrelMenuFor = -1;
    static float barrelMenuK = 1.0f;
    bool overBarrel = false;
    Vec3 barrelMenu{0.0f, 0.0f, 0.0f};
    float barrelMouthY = 0.0f;   // (the barrel's top, world y -- where its things come out of, below)
    // THE THINGS SHOOT OUT OF THE BARREL (user 2026-12-02: "when the user right clicks on the barrel, the items shoot out of
    // the barrel, similar to the hammer animation shooting out the materials"): as the bench's hammer column does
    // (app_mapedit.cpp, gKindsTau: 0.4 s, smoothstep), each place starts in the barrel's mouth, small, and rises to where it
    // stands -- the further ones further, so the column fans up out of it. From 0 each time a barrel's screen comes up
    static float barrelEmergeTau = 1.0f;
    if (craftOpen_ && invMode_ && barrelOpen_ >= 0 && barrelOpen_ < int(barrels_.size())) {
        // the row over the barrel's top -- ONE row (user 2026-11-02: "only have the barrel open up one row"), clear of the lid
        constexpr float kBarrelMenuLiftM = 1.0f;
        constexpr float kBarrelMenuAwayM = 12.0f;
        const PlacedBarrel &b = barrels_[size_t(barrelOpen_)];
        const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
        const float top = b.y - VOXEL_M + float(barrelSy_[b.kind]) * VOXEL_M;
        const Vec3 eye = player_.eyePosition();
        if (barrelMenuFor != barrelOpen_) {
            const Vec3 at(float(b.wx - ox), top + kBarrelMenuLiftM, float(b.wz - oz));
            barrelMenuK = std::clamp(length(at - eye) / 3.75f, 0.3f, 1.0f);
            barrelMenuFor = barrelOpen_;
            barrelEmergeTau = 0.0f;   // (its things come out of it again -- see barrelEmergeTau)
            gBarrelBuildTau = 0.0f;   // (...built voxel by voxel since -- see gBarrelBuildTau)
        }
        // (a column since -- user 2026-12-02: "have the items align vertically" -- of ONE shown: kBarrelHalfShown; it
        //  stands where the row did)
        // (...THREE VOXELS LOWER -- user 2026-12-02, a picture of the white place over the open barrel: "move the barrel
        //  object down 3 voxels")
        // (ONE HEIGHT, HOWEVER FAR YOU OPENED IT FROM -- user 2026-12-12: "the single voxel when the barrel is empty open to
        //  different heights which is odd. keep the height consistent": the lift was scaled by barrelMenuK, the opening
        //  distance; now its value at ~2 m, always -- the size alone still follows the distance)
        constexpr float kBarrelMenuLiftK = 0.55f;
        barrelMenu = Vec3(float(b.wx - ox), top + 0.15f + (kBarrelMenuLiftM - 0.15f) * kBarrelMenuLiftK - 3.0f * VOXEL_M, float(b.wz - oz));
        barrelMouthY = top + 0.05f;
        const float dx = barrelMenu.x - eye.x, dz = barrelMenu.z - eye.z, l = sqrtf(dx * dx + dz * dz);
        if (l > kBarrelMenuAwayM) {
            setCraftOpen(false);   // (tickBarrels lets barrelOpen_ go with it)
        } else {
            overBarrel = true;
            if (l > 0.2f) craftFlat_ = Vec3{dx / l, 0.0f, dz / l}, craftRight_ = Vec3{-craftFlat_.z, 0.0f, craftFlat_.x};
        }
    }
    // ...AND BACK DOWN INTO IT AS IT CLOSES (user 2026-12-02: "when the barrel closes, the object in the barrel dissapears,
    // when it should lower back into the barrel animation"): asked for by the right click (kBarrelCloseAsk), the rise run
    // backwards over kBarrelCloseMs -- each thing down to the mouth and small -- then the storage closes, the barrel
    // squashing as they land (shakeMs -- tickBarrels); the lid shuts with it (gBarrelCloseT0 -- tickBarrels)
    // (...TAKEN APART VOXEL BY VOXEL since -- see gBarrelBuildTau: an item's voxels, made the first time it shows here)
    const auto barrelVoxOf = [&](int item) -> const std::vector<BarrelVox> * {
        if (item < 0 || item >= kCraftableN || item >= int(craftShow_.size())) return nullptr;
        if (gBarrelVox.size() < size_t(kCraftableN) || !gBarrelVoxTried[size_t(item)]) {
            // (a live reload forgot the load's: every item's made again at once, not one per new item -- barrelVoxBuild)
            const auto t0 = std::chrono::steady_clock::now();
            for (int c = 0; c < kCraftableN && c < int(craftShow_.size()); ++c) {
                const CraftShow &s = craftShow_[size_t(c)];
                barrelVoxBuild(world_, s, c, s.tool >= 0 ? held_.tool(s.tool).path : std::string());
            }
            world_.assignModelTables();   // (the new colours' table)
            std::printf("live: the barrels' builds made for every item (%.1f ms)%c",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), 10);
            std::fflush(stdout);
        }
        const std::vector<BarrelVox> &out = gBarrelVox[size_t(item)];
        return out.empty() ? nullptr : &out;
    };
    const int barrelItem = craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) && craftShow_[size_t(craftItem_)].model >= 0 &&
                                   itemRow(craftItem_) > -1000
                               ? craftItem_
                               : -1;
    const std::vector<BarrelVox> *barrelVox = overBarrel ? barrelVoxOf(barrelItem) : nullptr;
    const float barrelLen = barrelVox ? barrelBuildLen(barrelVox->size()) : kBarrelVoxFly;
    // A NEW ITEM BUILDS ITSELF TOO (user 2026-12-02: "everytime I scroll to a new item, have a new item build iteself. the
    // blueprint does this already"): the wheel's next item over a barrel starts its build from nothing, in its place (no
    // slide across -- it is made where it stands)
    static int barrelBuiltItem = -2;
    if (overBarrel) {
        craftItemSlide_ = 0.0f;
        if (barrelItem != barrelBuiltItem && barrelOpenAtMs_ > -1.5e9 && barrelBuiltItem != -2) gBarrelBuildTau = 0.0f;
        barrelBuiltItem = barrelItem;
    } else {
        barrelBuiltItem = -2;
    }
    int barrelVoxN = 0;   // (flight slots drawn this frame -- the rest put out below)
    bool barrelClosing = false;
    if (overBarrel && barrelOpenAtMs_ < -1.5e9) {
        if (gBarrelCloseT0 < 0.0) {
            gBarrelCloseT0 = simMs_;
            gBarrelBuildTau = std::min(gBarrelBuildTau, barrelLen);   // (apart from where it stands -- even part built)
            gBarrelCloseMs = std::max(kBarrelCloseMs, 1000.0 * double(gBarrelBuildTau) / double(kBarrelTakeK));
        }
        gBarrelBuildTau = std::max(0.0f, gBarrelBuildTau - kBarrelTakeK * std::clamp(dt, 0.0f, 0.05f));
        const float u = std::clamp(float((simMs_ - gBarrelCloseT0) / gBarrelCloseMs), 0.0f, 1.0f);
        barrelClosing = true;
        barrelEmergeTau = std::min(barrelEmergeTau, 1.0f - u);   // (down from where it stands -- even part way up)
        if (u >= 1.0f || gBarrelBuildTau <= 0.0f) {
            if (barrelOpen_ < int(barrels_.size())) barrels_[size_t(barrelOpen_)].shakeMs = simMs_;
            toolSfx_.knock();
            barrelDirty_ = true;
            closeBarrel();
            overBarrel = false, barrelClosing = false;
        }
    }
    if (!overBarrel) barrelMenuFor = -1;
    if (!barrelClosing) barrelEmergeTau = std::min(1.0f, barrelEmergeTau + std::clamp(dt, 0.0f, 0.05f) / 0.4f);
    if (!barrelClosing) gBarrelBuildTau = std::min(1e3f, gBarrelBuildTau + std::clamp(dt, 0.0f, 0.05f));
    barrelBuildPops(overBarrel && !barrelClosing && barrelVox, gBarrelBuildTau, barrelVox ? barrelVox->size() : 0);   // (see barrelBuildPops)
    // (the places themselves no longer rise -- the voxels fly there instead: gBarrelBuildTau)
    const float emS = 1.0f;
    // THE SHOWCASE GOES WITH THE CAMERA, as the voxel bar under it does -- always: NO SHIFT pin (user 2026-10-13:
    // "remove the shift mechanic from the e menu")
    if (craftOpen_ && !overBarrel) {
        craftFlat_ = forward();
        craftRight_ = camRight();
    }
    if (++voxSaveTick_ >= 600) voxSaveTick_ = 0, saveVoxMem();   // ~10 s: a crash keeps the memory too
    // ENTER HELD CRAFTS ONE AFTER ANOTHER (user 2026-10-12: "implement a mechanic where the player can hold down the
    // enter key to continously craft the item in a row"): the next as the last one lands in you (see gCraftAbsorb),
    // while you have the bits -- a held key does not flash red at you over and over
    // ...AND NOT ONTO A FULL PILE (user 2026-10-18: "when trying to craft something and the item is maxed out on the stack
    // count, the sound effect stutters if the user holds the left click down"): affordable but full, the held button
    // asked craftMake every frame and every frame it refused with the cancel sound. The click's own refusal still plays
    // once (the mouse handler); holding adds nothing.
    const auto pileFull = [&]() {
        const int t = craftShow_[size_t(craftItem_)].tool;
        // (and a one-of-a-kind tool already carried: the held click re-said "you already have the ..." every frame)
        return t >= 0 && held_.tool(t).carried && (!held_.stacks(t) || held_.tool(t).stack >= HeldItem::kStackMax);
    };
    refreshInv();   // (what the hand carries, this frame -- the inventory's rows)
    if (craftOpen_ && !invMode_ && !consoleOpen_ && craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) &&
        simMs_ - gCraftAbsorb.t0 >= kCraftAbsorbMs + 60.0 && !pileFull() &&
        craftAffordable(world_, kCraftables[craftItem_], tabHeld() && opt_.background)) {
        // (LEFT CLICK HELD now -- user 2026-10-17: "replace it with left click"; was the Enter key)
        const Falcor::InputState &in = getInputState();
        if (looking_ && !menuOpen_ && in.isMouseButtonDown(Input::MouseButton::Left)) craftMake();
    }
    const Vec3 up = normalize(cross(craftRight_, craftFlat_));   // the camera's up (or world up on a flat open)
    // the grid's glass is gone with it
    for (int i = kGlassCraft0; i < kGlassBoxes; ++i) tracer_.glass[i] = V2Glass{};   // (the tone map's -- kGlassBoxes; the empty slots below)
    const bool has = craftOpen_ && craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) &&
                     craftShow_[size_t(craftItem_)].model >= 0 && itemRow(craftItem_) > -1000;   // (the inventory: carried)
    const Craftable *cr = has ? &kCraftables[craftItem_] : nullptr;
    // -- THE VOXEL BAR: what the item costs, a voxel of each kind with what you have of what it needs under it ----
    Vec3 at[kCraftVoxSlots];
    int kind[kCraftVoxSlots];
    for (int i = 0; i < kCraftVoxSlots; ++i) at[i] = Vec3(0.0f, 0.0f, 0.0f), kind[i] = -1;
    int bar[3] = {-1, -1, -1};
    int nb = 0;
    if (cr && !invMode_)   // (no costs over the inventory: it is what you have)
        for (int j = 0; j < 3; ++j)
            if (cr->kind[j] >= 0) bar[nb++] = j;
    // (in the showcase's own frame -- the camera's: the row goes with the item)
    const Vec3 F = craftOpen_ ? craftFlat_ : forward(), R = craftOpen_ ? craftRight_ : camRight(), U = craftOpen_ ? up : camUp();
    const Vec3 barMid = pos_ + F * kVoxBarReachM - U * kVoxBarDropM;
    for (int j = 0; j < nb; ++j) {
        at[kCraftSlots + j] = barMid + R * ((float(j) - 0.5f * float(nb - 1)) * 1.6f * kVoxBarPitchM);
        kind[kCraftSlots + j] = cr->kind[bar[j]];
    }
    // ...EACH VOXEL TURNING SLOWLY ABOUT ITS MIDDLE, as the item does (user 2026-10-12: "make the single voxels on the
    // bottom row rotate slowly as well, like the tools")
    const float spin = kCraftSpinRad * craftClock_;
    world_.publishCraftVoxels(kind, at, R * cosf(spin) + F * sinf(spin), U, F * cosf(spin) - R * sinf(spin));
    // -- THE ITEMS: TWO ROWS OF THREE (user 2026-10-25: "have 3 items total on display instead of 1. one item on either
    //    side of the main item. make the items 50% transparent on either side. make the main item in front of the
    //    player 100% solid" + "add another row on top of the current row" -- the tools dead ahead, the food, the seeds
    //    and the fire over them). The main item dead ahead, its row's neighbours either side and the other row's three
    //    above or below it at kCraftSideFade (V6Instance::fade); each bobbing, turning slowly about the view's up, the
    //    row sliding in from the side the wheel turned and the rows from the one the right click left. Each in one of
    //    the old grid's nine cells, an item kept on its cell while it stays in view (a cell that changes hands has a
    //    frame of wrong motion -- the ghost the grid's middle cell once had)
    if (gMoveItem >= 0 && (!craftOpen_ || invMode_ != gMoveInv)) gMoveItem = -1;   // (the menu went or changed: put back)
    gNearK += ((gMoveItem >= 0 ? 1.0f : 0.0f) - gNearK) * (1.0f - expf(-12.0f * dt));
    if (gMoveItem < 0 && gNearK < 0.002f) gNearItem = -1, gNearK = 0.0f;
    craftItemSlide_ *= expf(-9.0f * std::max(1.0f, fabsf(craftItemSlide_)) * dt);   // (faster when further -- cycleCraftItem)
    if (fabsf(craftItemSlide_) < 0.002f) craftItemSlide_ = 0.0f;
    gCraftRowSlide *= expf(-9.0f * dt);
    if (fabsf(gCraftRowSlide) < 0.002f) gCraftRowSlide = 0.0f;
    for (int c = 0; c < kCraftableN; ++c) {   // (the swapped item's glide -- gGlideArm)
        gGlideX[c] *= expf(-10.0f * dt), gGlideY[c] *= expf(-10.0f * dt);
        if (fabsf(gGlideX[c]) < 0.002f && fabsf(gGlideY[c]) < 0.002f) gGlideX[c] = gGlideY[c] = 0.0f;
    }
    bool drawnNow[kCraftableN] = {};
    Vec3 itemTop = pos_ + craftFlat_ * 3.0f;
    float menuTopM = 0.55f;   // the showcase's top over its middle row's: the row over it, if one shows, and half an item
    // EVERY ITEM AT ONE DISTANCE (user 2026-10-12: "make sure all items are the same distance from the player in the
    // crafting menu") -- 3.75 m (user 2026-10-25: "move the crafting menu items 25% further away from the player"; was 3)
    constexpr float reach = 3.75f;
    // WHERE A PLACE IN THE SHOWCASE STANDS: `fwd` out from the eye, `x` across, `y` up -- or, over a barrel, the same
    // offsets from the place over it (fwd - reach), scaled by menuK round it
    const float menuK = overBarrel ? barrelMenuK : 1.0f;
    // (ROUND THE CAMERA IN THE CANOE -- user 2026-11-28: "when sitting in a canoe in first person, I need you to make the
    //  inventory wheel centered on the persons screen": seated, the camera is the seat's eye (tickBoat: the canoe's middle,
    //  0.97 m up), not where player_ stands -- the ring was laid out round player_ and sat off to one side of the view)
    const Vec3 menuEye = (car_.on && carSpec_.name == "canoe") ? pos_ : player_.eyePosition();
    const auto menuAt = [&](float fwd, float x, float y) {
        const Vec3 off = craftRight_ * x + up * y;
        return overBarrel ? barrelMenu + (craftFlat_ * (fwd - reach) + off) * menuK
                          : menuEye + craftFlat_ * fwd + off;
    };
    constexpr float kCraftItemPitchM = 1.45f;   // across: the widest item (the rod, 1.1 m) turning clear of the next
    constexpr float kCraftRowPitchM = 1.6f;     // up: the tallest (1.1 m) and the main item's name over it
    // THE INVENTORY'S RING (see drLo below): its radius -- five places round it 1.6 m apart, the widest item clear of the
    // next -- and a place's spot on it, `o` places round from the top (fractions while it turns), the ring's middle
    // dropped so its top place stands where the grid's middle one did; a row change lifts or drops it (gCraftRowSlide)
    const bool ring = craftOpen_ && invMode_ && !overBarrel;
    // (CENTRED ON THE SCREEN, EIGHT ROUND IT -- user 2026-11-20: "the circle isnt centered on the screen... center it.
    //  make it 8 slots": its middle is the view's middle; 2 m round at the showcase's 3.75 m keeps eight places 1.5 m apart)
    constexpr float kRingR = 2.0f;
    const auto ringPlace = [&](float o, float *x, float *y) {
        const float t = o * 6.2831853f / float(kInvRing);
        *x = kRingR * sinf(t);
        *y = kRingR * cosf(t) + gCraftRowSlide * 0.6f;
    };
    // A BARREL'S PLACES IN A COLUMN (user 2026-12-02: "have the items align vertically, not horizontally"): the row's
    // across (`o` and the wheel's slide) is down the column -- the next one under, a row's pitch apart -- and the row
    // change's slide across. Then out of the barrel (emS -- see barrelEmergeTau): from its mouth to the place
    const float mouthY = overBarrel ? (barrelMouthY - barrelMenu.y) / std::max(0.05f, menuK) : 0.0f;
    // (FULL SIZE ALL THE WAY -- user 2026-12-02: "dont have the voxel start tiny and grow. keep the voxel size consistent. for
    //  the barrel ui": they still rise out of the mouth, emS, but never shrunk; was 0.15 + 0.85 emS)
    const float emK = 1.0f;
    // (THE ITEMS AT THE WORLD'S OWN 10 cm -- user 2026-12-02: "make sure the barrel items are using 10cm voxels, they look a
    //  little smaller": menuK shrank them with the panel -- 0.72 at 2.7 m. The places still close in by menuK, the items
    //  and the white voxel never: a voxel over a barrel is a voxel of the world)
    const float itemK = emK;
    const auto barrelPlace = [&](float *x, float *y) {
        const float along = *x / kCraftItemPitchM;
        *x = *y * emS;
        *y = mouthY + (-along * kCraftRowPitchM - mouthY) * emS;
    };
    // ...SOLID SINCE (user 2026-10-25: "make all the items fully solid and not transparent at all in all the menus")
    constexpr float kCraftSideFade = 0.0f;      // (was 0.25: "25% transparent")
    static int cellItem[kCraftSlots];   // what each cell drew last frame (-1 hidden, -2 an empty slot's square)
    // ...AND WHERE, in the grid's metres (across, up) -- see the cells below
    static float cellX[kCraftSlots] = {}, cellY[kCraftSlots] = {};
    static bool cellInit = false;
    if (!cellInit) cellInit = true, std::fill(cellItem, cellItem + kCraftSlots, -1);
    int nowItem[kCraftSlots];
    for (int k = 0; k < kCraftSlots; ++k) nowItem[k] = -1;
    bool slotFull[3][kRowMax] = {};   // the inventory's 3 x 5 on screen (its ring: 1 x 8), which hold an item (the rest: squares, below)
    int nSlot = 0, slotCell[3 * kRowMax];   // the empty places' squares: their cells and where they stand
    float slotX[3 * kRowMax], slotY[3 * kRowMax];
    if (craftOpen_) {   // (the rows even on an empty middle row -- see gSelRow)
        struct Shown {
            int item;
            float x, y;
            bool main;
            bool lifted = false;   // the item being moved, in front of the middle place ([caps])
        };
        Shown vis[kCraftSlots];
        int nv = 0;
        const int selRow = gSelRow;
        // (the row in the middle and the one over and under it: three rows of three is the nine cells)
        // (one row on screen for part of the day, 2026-10-25, and a solid-to-clear fade on the others for an hour)
        // ...A 3 x 3 GRID (user 2026-10-25: "create a 3x3 grid of items in the e menu. keep the current controls. have all
        // of the items to be the current opac and keep the one in the middle 100%"): the selected row in the middle and
        // the rows over and under it ROUND THE ROWS THERE ARE -- over the top row is the bottom one, as right click goes
        // round them -- each three across; every one at kCraftSideFade but the middle one, solid
        // ...ROUND EVERY ROW, THE EMPTY ONES TOO (user 2026-10-28): the middle row is gSelRow, the ones over and under it
        // its neighbours round rowLo()..rowHi() -- an empty one's places are its glass (below)
        const int span = rowHi() - rowLo() + 1;
        // (a barrel's storage: the middle row only -- see overBarrel)
        // ...AND THE INVENTORY: ITS ROW IN A RING (user 2026-11-20: "set it up like the original inventory... just in a
        // circular pattern instead of a grid"): the selected row's kInvShown places round a circle kRingR across from its
        // middle -- the chosen one at the TOP, the rest round from it -- and the wheel turns the circle (the row's slide is
        // a turn now: no place wraps from one end to the other, they go round). Right click / Shift + the wheel still change
        // the row (the ring rises or drops a little as it does). The crafting and a barrel keep the grid
        const int drLo = overBarrel || ring ? 0 : -1, drHi = overBarrel || ring ? 0 : 1;
        menuTopM = overBarrel ? 0.55f : ring ? kRingR + 0.55f : kCraftRowPitchM + 0.55f;
        for (int dr = drLo; dr <= drHi && selRow != kNoRow; ++dr) {
            const int row = ((selRow + dr - rowLo()) % span + span) % span + rowLo();
            const std::vector<int> items = craftRowItems(craftShow_, row);
            const int W = ring ? kInvRing : kInvShown;
            const int n = std::min(int(items.size()), W);
            if (!n) continue;
            // (no item twice in a short row) -- three across, the inventory too: its row still HOLDS seven, the wheel
            //  turns through them, but only the three round the middle show (user 2026-10-25: "make the inventory
            //  consist of a 3x3 grid. currently keep the tools on one line but only show 3 tools at a time")
            // ...FIVE ACROSS since, both menus (user 2026-10-25: "make the inventory and crafting rows 5 long"): a short
            //  row all of it, round the middle one
            // ...FIVE SHOWN OF A ROW'S SEVEN (user 2026-10-26: "only have the rows show 5 slots, not 7. theres 7 available
            //  slots, but it only shows 5 at a time"): the wheel turns the other two in
            // ...BY SLOT SINCE (user 2026-10-28 -- see rowCol): slot s of each row at its place round that ROW'S column,
            //  round the five (a row's items fill its first slots, the rest are the glass below); only the middle row
            //  slides as the wheel turns it
            for (const int it : items) {
                const int s = itemSlot(it);
                if (s < 0 || s >= W || nv >= kCraftSlots || it == gMoveItem) continue;   // (lifted: its place is empty)
                const int o = ((s - rowCol(row) + W / 2) % W + W) % W - W / 2;
                // (A BARREL'S STORAGE THREE ACROSS -- user 2026-12-02: "have it 3 wide instead of 5": its row still holds and
                //  turns through all five, only the middle three show -- one past a place and a half from the middle is not drawn)
                if (overBarrel && fabsf(float(o) + (row == selRow ? craftItemSlide_ : 0.0f)) > kBarrelHalfShown) continue;
                slotFull[dr + 1][o + W / 2] = true;
                float x = (float(o) + (row == selRow ? craftItemSlide_ : 0.0f)) * kCraftItemPitchM;   // (the inventory too -- user 2026-10-25: "have the inventory spacing match the same spacing as the crafting menu")
                float y = (float(dr) + gCraftRowSlide) * kCraftRowPitchM;
                if (ring) ringPlace(float(o) + craftItemSlide_, &x, &y);
                if (overBarrel) barrelPlace(&x, &y);   // (a column, out of the barrel)
                if (gGlideArm[it]) {   // (swapped: from where it was drawn last -- see gGlideArm)
                    gGlideArm[it] = false;
                    if (gDrawn[it]) gGlideX[it] = gDrawnX[it] - x, gGlideY[it] = gDrawnY[it] - y;
                }
                vis[nv++] = {it, x + gGlideX[it], y + gGlideY[it], row == selRow && o == 0};
            }
        }
        // ...AND THE LIFTED ONE, held in front of the middle place (it follows the middle, not the rows' slide)
        if (gMoveItem >= 0 && gMoveItem < int(craftShow_.size()) && craftShow_[size_t(gMoveItem)].model >= 0 && nv < kCraftSlots)
            vis[nv++] = {gMoveItem, 0.0f, 0.0f, false, true};
        // THE EMPTY PLACES (gSlotModel's squares), placed with the items so both keep their cells
        // ...BUT NOT UNDER THE LIFTED ITEM (user 2026-11-07, the hammer held over an empty ring: "when Im swapping an item,
        // the empty slot doesnt get replaced by the object like it should"): the middle place a lifted item hovers over
        // is that item's, not an empty one's -- the 2 x 2 square hid behind it, the 4 x 4 ring (empty.vox) does not
        const bool liftedShown = nv > 0 && vis[nv - 1].lifted;
        // (A BARREL THAT HOLDS ANYTHING: NO EMPTY PLACES DRAWN -- user 2026-12-02: "if there are items in the barrel, dont show
        //  the empty voxel at all"; the wheel only stops on its things -- cycleCraftItem. An empty one keeps its white voxel)
        bool barrelHasAny = false;
        if (overBarrel)
            for (const auto &it : barrels_[size_t(barrelOpen_)].items) barrelHasAny |= it.second > 0;
        for (int rr = drLo + 1; rr <= drHi + 1 && gSlotModel >= 0 && !barrelHasAny; ++rr)
            for (int o = 0; o < (ring ? kInvRing : kInvShown); ++o) {
                const int half = (ring ? kInvRing : kInvShown) / 2;
                if (overBarrel && fabsf(float(o - half) + (rr == 1 ? craftItemSlide_ : 0.0f)) > kBarrelHalfShown) continue;   // (three across)
                if (!slotFull[rr][o] && !(liftedShown && rr == 1 && o == half)) {
                    slotX[nSlot] = (float(o - half) + (rr == 1 ? craftItemSlide_ : 0.0f)) * kCraftItemPitchM;
                    slotY[nSlot] = (float(rr - 1) + gCraftRowSlide) * kCraftRowPitchM;
                    if (ring) ringPlace(float(o - half) + craftItemSlide_, &slotX[nSlot], &slotY[nSlot]);
                    if (overBarrel) barrelPlace(&slotX[nSlot], &slotY[nSlot]);   // (a column, out of the barrel)
                    slotCell[nSlot++] = -1;
                }
            }
        // -- CLEAN TRANSITIONS (user 2026-10-28: "the items are not transitioning cleanrly when scrolling and scrolling
        //    and shift. they are appearing breifly in the middle where they shouldnt"): a cell is one traced instance,
        //    and Ray Reconstruction follows it from where it was last frame -- so an item that WRAPPED (off one end of
        //    its row onto the other, or a row off the top onto the bottom) and kept its cell was a jump right across the
        //    view, smeared through the middle; and the squares, handed whatever cell was free each frame, hopped between
        //    cells the same way. Now a cell is kept only by the same thing NEAR where it was (within a place and a half),
        //    and a newcomer or a jump takes one that was hidden last frame -- no history to drag in
        int cellOf[kCraftSlots];
        bool used[kCraftSlots] = {};
        // ...AND A FLIGHT KEEPS ITS ONE CELL, START TO LANDING (user 2026-12-05: "when an object flies from the barrel to the
        // players hand its very laggy, the object stutters through the air"): out of a barrel the item is no longer one of
        // the barrel's, so it flew in "a cell of its own" -- freshCell's, which takes one HIDDEN last frame, and the flight's
        // own was not hidden: every frame it changed cells, every change a new instance with no last place, so its motion
        // vectors were zero and frame generation / Ray Reconstruction held it still between rendered frames -- the stutter.
        // Now its cell is held for the flight; a barrel's starts in the cell the item stood in there (its history at the
        // flight's first place)
        static int gFlightCell = -1;
        static double gFlightCellT0 = -1e18;
        const bool flyingEarly = (simMs_ - gCraftAbsorb.t0) >= 0.0 && (simMs_ - gCraftAbsorb.t0) < kCraftAbsorbMs &&
                                 gCraftAbsorb.item >= 0 && gCraftAbsorb.item < int(craftShow_.size()) &&
                                 craftShow_[size_t(gCraftAbsorb.item)].model >= 0;
        const bool ownFlightCell = flyingEarly && gAbsorbBarrel && gCraftAbsorb.toHand;
        int flightCell = -1;
        if (flyingEarly && gFlightCellT0 == gCraftAbsorb.t0 && gFlightCell >= 0 && gFlightCell < kCraftSlots)
            flightCell = gFlightCell;
        else if (ownFlightCell) {
            for (int k = 0; k < kCraftSlots && flightCell < 0; ++k)
                if (cellItem[k] == gCraftAbsorb.item) flightCell = k;   // (where it stood in the barrel)
            for (int k = 0; k < kCraftSlots && flightCell < 0; ++k)
                if (cellItem[k] == -1) flightCell = k;
        }
        if (flightCell >= 0) used[flightCell] = true, gFlightCell = flightCell, gFlightCellT0 = gCraftAbsorb.t0;
        const auto nearPlace = [&](int k, float x, float y) {
            return fabsf(cellX[k] - x) < 1.5f * kCraftItemPitchM && fabsf(cellY[k] - y) < 1.5f * kCraftRowPitchM;
        };
        for (int v = 0; v < nv; ++v) {
            cellOf[v] = -1;
            for (int k = 0; k < kCraftSlots; ++k)
                if (!used[k] && cellItem[k] == vis[v].item && nearPlace(k, vis[v].x, vis[v].y)) {
                    cellOf[v] = k, used[k] = true;
                    break;
                }
        }
        for (int j = 0; j < nSlot; ++j) {   // (a square: the nearest square's cell that was close)
            float best = 1e9f;
            for (int k = 0; k < kCraftSlots; ++k) {
                if (used[k] || cellItem[k] != -2 || !nearPlace(k, slotX[j], slotY[j])) continue;
                const float d = fabsf(cellX[k] - slotX[j]) + fabsf(cellY[k] - slotY[j]);
                if (d < best) best = d, slotCell[j] = k;
            }
            if (slotCell[j] >= 0) used[size_t(slotCell[j])] = true;
        }
        const auto freshCell = [&]() {   // one hidden last frame, else any left
            for (int k = 0; k < kCraftSlots; ++k)
                if (!used[k] && cellItem[k] == -1) return used[k] = true, k;
            for (int k = 0; k < kCraftSlots; ++k)
                if (!used[k]) return used[k] = true, k;
            return -1;
        };
        for (int v = 0; v < nv; ++v)
            if (cellOf[v] < 0) cellOf[v] = freshCell();
        for (int j = 0; j < nSlot; ++j)
            if (slotCell[j] < 0) slotCell[j] = freshCell();
        for (int v = 0; v < nv; ++v)
            if (cellOf[v] >= 0) cellX[cellOf[v]] = vis[v].x, cellY[cellOf[v]] = vis[v].y;
        for (int v = 0; v < nv; ++v)
            if (!vis[v].lifted && vis[v].item >= 0 && vis[v].item < kCraftableN)
                drawnNow[vis[v].item] = true, gDrawnX[vis[v].item] = vis[v].x, gDrawnY[vis[v].item] = vis[v].y;
        std::copy(drawnNow, drawnNow + kCraftableN, gDrawn);
        for (int j = 0; j < nSlot; ++j)
            if (slotCell[j] >= 0) cellX[slotCell[j]] = slotX[j], cellY[slotCell[j]] = slotY[j];
        const float a = (ring ? kRingSpinRad : kCraftSpinRad) * craftClock_;   // slowly round (the inventory's ring -- kRingSpinRad)
        const double fly = (simMs_ - gCraftAbsorb.t0) / kCraftAbsorbMs;
        int mainCell = -1;
        Vec3 mainAt = itemTop;
        // THE ONE JUST MADE, ON ITS WAY (see gCraftAbsorb) -- drawn in the middle one's cell, or in a cell of its own when
        // the row has no middle one now (user 2026-11-01: "the hammer doesnt go smoothly to the hand when crafted": a tool
        // made leaves the crafting -- one carried is not shown -- and when nothing else on its row could be made there was
        // no middle cell, so its flight was never drawn and it never landed)
        const bool flying = fly >= 0.0 && fly < 1.0 && gCraftAbsorb.item >= 0 && gCraftAbsorb.item < int(craftShow_.size()) &&
                            craftShow_[size_t(gCraftAbsorb.item)].model >= 0;
        bool flightDrawn = false;
        const auto drawFlight = [&](int cell) {
            const CraftShow &fs = craftShow_[size_t(gCraftAbsorb.item)];
            const float u = float(fly), e = u * u;   // quickening
            const Vec3 to = gCraftAbsorb.toHand   // (the hand, low on the right -- or the chest)
                                ? menuEye + craftFlat_ * 0.9f + craftRight_ * 0.45f - up * 0.5f
                                : menuEye - up * 0.45f;
            if (gAbsorbBarrel && gCraftAbsorb.toHand) {
                // OUT OF A BARREL, SMOOTHLY INTO THE HAND (user 2026-12-02: "have the hand off from the barrel and to the hand be
                // smooth"): eased in and out (not quickening), a little arc up, the spin settling and the item turning to the
                // view's own frame as it shrinks a little -- and to where the hand IS now (the camera moves over a barrel's
                // storage: craftFlat_'s heading is the one it opened with)
                const float s = u * u * (3.0f - 2.0f * u);
                // ...TO WHERE THE HAND HOLDS THAT VERY THING (user 2026-12-02, again: "make the hand off clean from the barrel
                // to the hand"): the held pose's anchor, its three axes and its size -- HeldItem::xform at rest, as the bench's
                // /bench take (app_mapedit gTake*) -- so the copy that lands IS the one the hand then holds, no jump
                Vec3 hand = player_.eyePosition() + forward() * 0.9f + camRight() * 0.45f - camUp() * 0.5f;
                Vec3 toR = camRight(), toU = camUp(), toI = forward();
                float toK = 0.65f;
                if (gCraftAbsorb.tool >= 0 && gCraftAbsorb.tool < held_.count()) {
                    const auto &ht = held_.tool(gCraftAbsorb.tool);
                    const auto &ps = ht.pose;
                    const float cy = std::cos(ps.yaw), sy = std::sin(ps.yaw), cp = std::cos(ps.pitch), sp = std::sin(ps.pitch);
                    const float cr = std::cos(ps.roll), sr = std::sin(ps.roll);
                    const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
                    const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
                    const Vec3 az(sy, -cy * sp, cy * cp);
                    const Vec3 cu = camRight(), cv = camUp(), cw = forward();
                    const auto toWorld = [&](const Vec3 &v) { return cu * v.x + cv * v.y + cw * v.z; };
                    const Vec3 hx = toWorld(ax), hy = toWorld(az), hz = toWorld(ay);   // (width, height, depth)
                    const float vox = ps.scale * VOXEL_M;
                    const Vec3 anchorW = pos_ + toWorld(Vec3(ps.x, ps.y, ps.z) * VOXEL_M);
                    const float a0 = ht.anchor[0] >= 0.0f ? ht.anchor[0] : 0.5f * float(ht.sx);
                    const float a1 = ht.anchor[1] >= 0.0f ? ht.anchor[1] : 0.5f * float(ht.sy);
                    const float a2 = ht.anchor[2] >= 0.0f ? ht.anchor[2] : 0.5f * float(ht.sz);
                    const Vec3 cornerH = anchorW - (hx * a0 + hy * a1 + hz * a2) * vox;
                    hand = cornerH + (hx * (0.5f * float(ht.sx)) + hy * (0.5f * float(ht.sy)) + hz * (0.5f * float(ht.sz))) * vox;
                    toR = hx, toU = hy, toI = hz, toK = ps.scale;
                }
                const Vec3 at = gCraftAbsorb.from + (hand - gCraftAbsorb.from) * s + up * (0.25f * sinf(3.1415927f * u));
                const Vec3 r0 = craftRight_ * cosf(a) + craftFlat_ * sinf(a);
                const auto unit = [](const Vec3 &v) {
                    const float l = length(v);
                    return l > 1e-6f ? v * (1.0f / l) : Vec3(1.0f, 0.0f, 0.0f);
                };
                // (the axes blended and squared up again -- both frames right-handed, nothing flips on the way)
                const Vec3 rr = unit(r0 * (1.0f - s) + toR * s);
                const Vec3 uw = up * (1.0f - s) + toU * s;
                const Vec3 uu = unit(uw - rr * dot(rr, uw));
                const Vec3 ii = cross(rr, uu);
                const float k = 1.0f + (toK - 1.0f) * s;
                (void)toI;
                world_.publishCraftItem(true, fs.model, fs.sx, fs.sy, fs.sz, at, rr * k, uu * k, ii * k, cell, 0.0f);
                flightDrawn = true;
                return;
            }
            const Vec3 flyAt = gCraftAbsorb.from + (to - gCraftAbsorb.from) * e;
            const float sa = a + 9.0f * e;            // and spinning up
            const Vec3 fr = craftRight_ * cosf(sa) + craftFlat_ * sinf(sa), fi = craftFlat_ * cosf(sa) - craftRight_ * sinf(sa);
            world_.publishCraftItem(true, fs.model, fs.sx, fs.sy, fs.sz, flyAt, fr, up, fi, cell, 0.0f);
            flightDrawn = true;
        };
        for (int v = 0; v < nv; ++v) {
            const int cell = cellOf[v];
            if (cell < 0) continue;
            nowItem[cell] = vis[v].item;
            const CraftShow &s = craftShow_[size_t(vis[v].item)];
            const Craftable &ci = kCraftables[vis[v].item];
            // (the item being moved, or just put down, nearer by kMoveNearM x gNearK)
            const float itemReach = reach - (vis[v].item == gNearItem ? kMoveNearM * gNearK : 0.0f);
            // (over a barrel, lifted by what its full size added under it -- user 2026-12-02: "the items in the barrel are
            //  clipping through the barrel": itemK keeps the item at 10 cm voxels while the places close in by menuK, so its
            //  foot came down into the barrel's top by half its height x (1 - menuK))
            const float footLift = overBarrel ? 0.5f * float(std::max(s.sy, s.sz)) * VOXEL_M * (itemK - menuK) : 0.0f;
            const Vec3 c = menuAt(itemReach, vis[v].x, vis[v].y + 0.04f * reach * sinf(1.6f * craftClock_)) + up * footLift;
            Vec3 r = craftRight_ * cosf(a) + craftFlat_ * sinf(a);
            Vec3 in = craftFlat_ * cosf(a) - craftRight_ * sinf(a);
            Vec3 iu = up;
            // THE STEAK LIES TILTED TOWARDS YOU, 45 degrees about the view's right, its top coming at you (user
            // 2026-10-12: "can you also tilt the steak towards the player at a 45 degree angle"): the turned frame, turned
            // again
            if (std::string(ci.tool) == "steak") {
                const float t = 0.78539816f, ct = cosf(t), st = sinf(t);
                const Vec3 k = craftRight_;
                const auto tilt = [&](const Vec3 &w) { return w * ct + cross(k, w) * st + k * (dot(k, w) * (1.0f - ct)); };
                r = tilt(r), iu = tilt(iu), in = tilt(in);
            }
            // THE COMPASS FACES YOU, AS ON THE ESC MENU (user 2026-10-25: "rotate the compass in the inventory to match the
            // orientation of the compass on the esc menu"): World::publishButtons' frame -- its mesh y (the needle's +z) at
            // the eye, its z (the dial's +y) up -- and still, not turning round with the rest
            if (std::string(ci.tool) == "compass") r = craftRight_, iu = -craftFlat_, in = up;
            if (vis[v].main) mainCell = cell, mainAt = c, gCraftItemAt = c;
            // ...THE MAIN ONE UNLESS THE LAST ONE MADE IS STILL FLYING IN (see gCraftAbsorb): that one is drawn in its
            // cell instead
            if (vis[v].main && flying) {
                if (ownFlightCell) {   // (hidden while it flies, as before -- the flight in its own cell, below)
                    nowItem[cell] = -1;
                    continue;
                }
                drawFlight(cell);
                continue;
            }
            // THE CAMPFIRE BURNS ON THE SHOWCASE TOO (user 2026-10-13: "also make the campfire animate in the e menu"): its
            // ten flame frames (campfireModels_, one box with the item's) at a placed one's pace
            int shown = s.model;
            if (std::string(ci.tool) == "campfire" && !campfireModels_.empty() && campSx_ == s.sx && campSy_ == s.sy && campSz_ == s.sz)
                shown = campfireModels_[size_t(int(std::fmod(simMs_ / kCampFrameMs, double(campfireModels_.size()))))];
            if (std::string(ci.tool) == "compass" && !gCraftCompassSeq.empty()) {   // (its needle swinging -- see gCraftCompassSeq)
                const size_t f = gCraftCompassSeq[size_t(static_cast<long long>(simMs_ * 0.001 * kCraftCompassFps) %
                                                         static_cast<long long>(gCraftCompassSeq.size()))];
                if (f < gCraftCompassModels.size() && gCraftCompassModels[f] >= 0) shown = gCraftCompassModels[f];
            }
            if (std::string(ci.tool) == "torch" && !gCraftTorchModels.empty()) {   // (its flame -- see gCraftTorchModels)
                const int m = gCraftTorchModels[size_t(int(std::fmod(simMs_ / kTorchFrameMs, double(gCraftTorchModels.size()))))];
                if (m >= 0) shown = m;
            }
            // BUILT VOXEL BY VOXEL OUT OF THE BARREL (see gBarrelBuildTau): voxel k leaves the mouth at k x the step and is
            // home kBarrelVoxFly later -- its place in the item as it will stand (c, r, iu, in); till the last is home the
            // item itself is not drawn
            if (overBarrel && vis[v].main && barrelVox && vis[v].item == barrelItem && gBarrelBuildTau < barrelLen) {
                const float step = barrelVoxStep(barrelVox->size());
                const Vec3 mouth(barrelMenu.x, barrelMouthY - 0.05f, barrelMenu.z);
                for (size_t k = 0; k < barrelVox->size() && barrelVoxN < kBarrelVoxMax; ++k) {
                    const float e0 = std::clamp((gBarrelBuildTau - float(k) * step) / kBarrelVoxFly, 0.0f, 1.0f);
                    if (e0 <= 0.0f) continue;
                    const BarrelVox &bv = (*barrelVox)[k];
                    const Vec3 home = c + r * ((float(bv.x) + 0.5f - 0.5f * float(s.sx)) * VOXEL_M * itemK) +
                                      iu * ((float(bv.z) + 0.5f - 0.5f * float(s.sy)) * VOXEL_M * itemK) +
                                      in * ((float(bv.y) + 0.5f - 0.5f * float(s.sz)) * VOXEL_M * itemK);
                    const float hx = std::sin(float(k) * 12.9898f + 1.0f) * 43758.5453f, hz = std::sin(float(k) * 78.233f + 2.0f) * 12345.6789f;
                    const float ox = (hx - std::floor(hx) - 0.5f) * 0.3f, oz = (hz - std::floor(hz) - 0.5f) * 0.3f;
                    const Vec3 from = mouth + craftRight_ * ox + craftFlat_ * oz;   // (scattered over the mouth)
                    const float e = 1.0f - (1.0f - e0) * (1.0f - e0) * (1.0f - e0);   // (ease out)
                    const Vec3 vat = from * (1.0f - e) + home * e + up * (0.12f * std::sin(3.1415927f * e));
                    world_.publishProp(kBarrelVoxSlot0 + barrelVoxN, true, bv.model, 1, 1, 1, vat, r * itemK, iu * itemK, in * itemK, false);
                    ++barrelVoxN;
                }
                world_.publishCraftItem(false, -1, 0, 0, 0, pos_, R, U, F, cell);   // (the whole one, not yet)
                continue;
            }
            static bool campSaid = false;   // (once: whether it burns there, or why not)
            if (!campSaid && std::string(ci.tool) == "campfire") {
                campSaid = true;
                std::printf("v2: campfire on the showcase: %s (%zu frames, %dx%dx%d vs %dx%dx%d)%c",
                            shown != s.model ? "burning" : "STILL", campfireModels_.size(), campSx_, campSy_, campSz_, s.sx, s.sy, s.sz, 10);
            }
            world_.publishCraftItem(true, shown, s.sx, s.sy, s.sz, c, r * itemK, iu * itemK, in * itemK, cell,
                                    vis[v].main ? 0.0f : kCraftSideFade);
        }
        if (flying && !flightDrawn) {   // (no middle one to stand in for: a cell of its own -- the same one all the way)
            const int cell = flightCell >= 0 ? flightCell : freshCell();
            if (cell >= 0) gFlightCell = cell, gFlightCellT0 = gCraftAbsorb.t0;
            if (cell >= 0) {
                nowItem[cell] = gCraftAbsorb.item;
                cellX[cell] = 0.0f, cellY[cell] = 0.0f;
                drawFlight(cell);
            }
        }
        if (!gCraftAbsorb.landed && fly >= 1.0) {
            gCraftAbsorb.landed = true;
            toolSfx_.pickedUp();   // the pick-up's sound, as it reaches you
            if (gCraftAbsorb.toHand) gInvHandDone = true;   // (the hand takes it -- below, once the frame is drawn)
        }
        // ...AND RED, BRIEFLY, WITHOUT THE BITS (user 2026-10-12: "if the player does not have the right amount of
        // bits, the item will flash a solid red brefly") -- the main item only
        const double since = simMs_ - craftDenyMs_;
        const float red = since < 350.0 ? 0.02f : 0.0f;
        for (int k = 0; k < kCraftSlots; ++k)
            world_.setCraftItemHurt(k == mainCell ? red : 0.0f, k);   // (any hurt is the red surface; this little is no glow)
        // ...AND THE VOXEL UNDER IT THAT IS SHORT, red with it (user 2026-10-13: "if the voxel store at the bottom doesnt
        // have enough voxels, make it turn red like the object itself. but only for the voxel that doesnt have enough")
        for (int j = 0; j < kCraftVoxSlots - kCraftSlots; ++j) {
            const bool short_ = j < nb && world_.voxMem(cr->kind[bar[j]]) < cr->bits[bar[j]];
            world_.setCraftBarHurt(j, short_ ? red : 0.0f);
        }
        // (the steak's words over its TILTED top -- its long side leans up by the 45 degrees, user 2026-10-12: "raise
        //  the steak text up a little")
        if (has) {   // (an item in the middle -- not an empty row)
            const CraftShow &s = craftShow_[size_t(craftItem_)];
            const bool steak = std::string(cr->tool) == "steak";
            const float halfUp = steak ? 0.5f * VOXEL_M * (float(s.sy) * 0.7071f + float(std::max(s.sx, s.sz)) * 0.7071f)
                                 : std::string(cr->tool) == "compass" ? 0.5f * float(s.sz) * VOXEL_M   // (its z is up -- above)
                                                                      : 0.5f * float(s.sy) * VOXEL_M;
            itemTop = mainAt + up * ((halfUp + (steak ? 0.04f : 0.06f) * 3.0f) * menuK);   // ("bring it down a little" -- the 3 m gap)
            // (THE RING'S: in its middle -- the chosen one is at its top, and the title over that)
            if (ring) itemTop = menuAt(reach, 0.0f, gCraftRowSlide * 0.6f - 0.1f);
        }
    }
    // -- THE INVENTORY'S EMPTY SLOTS (user 2026-10-28: "represent empty slots as 1 transparent voxel. use the same voxel
    //    on the slider bar thats transparent. actually make it 2x2 squares"): every one of the 3 x 5 places on screen
    //    with no item in it is a 2 x 2 square, one voxel deep, of the sliders' grey glass (the tone map's, after the
    //    denoiser -- see V2Glass), facing you, bobbing with the items
    // ...AND THE CRAFTING'S TOO (user 2026-10-28: "put the same empty boxes on the crafting menu as well")
    // ...TRACED WITH THE WORLD since (gSlotModel): each in the cell the items' placing gave it (nowItem -2), sliding with
    // the rows as they change, as the items do -- stood still, an empty menu looked as if Shift + the wheel did nothing
    for (int j = 0; j < nSlot; ++j) {
        const int k = slotCell[j];
        if (k < 0) continue;
        Vec3 c = menuAt(reach, slotX[j], slotY[j] + 0.04f * reach * sinf(1.6f * craftClock_)) +
                 up * (overBarrel && gRingWhite >= 0 ? 0.5f * float(gRingWhiteS[1]) * VOXEL_M * (itemK - menuK) : 0.0f);   // (as the items' footLift)
        if (overBarrel) {   // (an empty place's one voxel: out of the mouth as an item's first -- see gBarrelBuildTau)
            const float e0 = std::clamp(gBarrelBuildTau / kBarrelVoxFly, 0.0f, 1.0f);
            const float e = 1.0f - (1.0f - e0) * (1.0f - e0) * (1.0f - e0);
            const Vec3 mouth(barrelMenu.x, barrelMouthY - 0.05f, barrelMenu.z);
            if (e0 <= 0.0f) continue;   // (in the barrel still: hidden -- nowItem stays -1)
            c = mouth * (1.0f - e) + c * e + up * (0.12f * std::sin(3.1415927f * e));
        }
        // ...TURNING SLOWLY ABOUT THE VIEW'S UP, AS THE ITEMS DO (user 2026-10-28: "have the empty squares spin like the
        // other items in the ui")
        const float sa = kCraftSpinRad * craftClock_;
        // ...DRAWN AFTER THE DENOISER (user 2026-11-02: "when scrolling in the UIs.... the white empty squares are
        // glitching out"): traced with the world, a square sliding off a place left the ground it uncovered to Ray
        // Reconstruction with no history -- a blocky smear trailing every square on each scroll (a 5-frame capture:
        // both old places smeared 3 frames on, gone by 12). A fade above 0 puts it on MASK_GLASS, the E menu glass's own
        // unjittered pass laid over the picture after the denoiser (World::setFlyerFade, Trace.cs.slang): 0.001 is solid
        // to the eye, and the world behind it keeps its history because the camera never met it
        // ...25% TRANSPARENT since 2026-11-07 (user: "make the empty slots 25% transparent"): the glass pass lays a face
        // at (1 - fade) of its colour over the world -- 0.25 lets a quarter of what is behind it through
        constexpr float kSquareGlass = 0.25f;
        // (...AND A BARREL'S STORAGE -- user 2026-12-02: "update the slots to single voxels": its empty places the ring's one
        //  white voxel too, not empty.vox's ring -- the crafting keeps that)
        if ((ring || overBarrel) && gRingWhite >= 0) {   // (the inventory's ring: one white voxel, solid -- 0.001 keeps it on the glass pass)
            const float ws = kRingSpinRad * craftClock_;   // (turning, as the items -- kRingSpinRad)
            world_.publishCraftItem(true, gRingWhite, gRingWhiteS[0], gRingWhiteS[1], gRingWhiteS[2], c,
                                    (craftRight_ * cosf(ws) + craftFlat_ * sinf(ws)) * itemK, up * itemK,
                                    (craftFlat_ * cosf(ws) - craftRight_ * sinf(ws)) * itemK, k, 0.001f);
            nowItem[k] = -2;
            continue;
        }
        world_.publishCraftItem(true, gSlotModel, gSlotSx, gSlotSy, gSlotSz, c,
                                (craftRight_ * cosf(sa) + craftFlat_ * sinf(sa)) * menuK, up * menuK,
                                (craftFlat_ * cosf(sa) - craftRight_ * sinf(sa)) * menuK, k, kSquareGlass);
        nowItem[k] = -2;   // (a slot's square, not an item -- solid white, 2026-10-28)
    }
    for (int k = 0; k < kCraftSlots; ++k)   // every cell nothing is drawn in, hidden
        if (nowItem[k] == -1) world_.publishCraftItem(false, -1, 0, 0, 0, pos_, R, U, F, k);
    // (a barrel build's flight slots not drawn this frame, put out -- see gBarrelBuildTau)
    for (int j = barrelVoxN; j < gBarrelVoxShown; ++j)
        world_.publishProp(kBarrelVoxSlot0 + j, false, 0, 1, 1, 1, pos_, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    if (barrelVoxN > 0 || gBarrelVoxShown > 0) world_.flushFlyerInstances();
    gBarrelVoxShown = barrelVoxN;
    // (the glass pass -- MASK_GLASS: the empty squares and the sliders' glass, 2026-10-28)
    tracer_.glassItems = craftOpen_ || volShown_;
    for (int k = 0; k < kCraftSlots; ++k) cellItem[k] = nowItem[k];
    // ...AND ITS WORDS: the item's name over it (gold when you can make it, with how), under each cost voxel what you
    // have of what it needs -- in the 3D settings' knob slots (free while it is up: the ESC menu puts it away first)
    if (craftOpen_) {
        const float3 r3(R.x, R.y, R.z), u3(U.x, U.y, U.z);
        // WHITE, NOT GOLD (user 2026-10-25: "make the text in the e crafting menu white not gold"): the gold ink's
        // brightness, no colour -- the name white when you can make it, a dim white when not; the counts' green and the
        // short-by red keep their colours (at the same level, below)
        const float3 gold = goldInk();
        const float inkL = std::max(gold.x, std::max(gold.y, gold.z));
        const float3 ink(inkL, inkL, inkL), pale = ink * 0.55f;
        // THE ESC MENU'S "back" GREEN (user 2026-10-18: "make the voxel text turn green (same green text as back in the esc
        // menu). make the text turn green when the player has enough voxels to craft the item") -- World::kBtnRgb[1]
        // linearised and normalised on its brightest channel, as setRoomLabel does, at the gold ink's level
        float3 enough = gold;
        {
            float lin[3], mx = 0.0f;
            for (int q = 0; q < 3; ++q) lin[q] = srgbToLinearF(float(World::kBtnRgb[1][q]) / 255.0f), mx = maxf(mx, lin[q]);
            const float gb = maxf(gold.x, maxf(gold.y, gold.z));
            if (mx > 0.0f) enough = float3(lin[0], lin[1], lin[2]) * (gb / mx);
        }
        const bool can = cr && craftAffordable(world_, *cr, tabHeld() && opt_.background);
        for (int j = 0; j < 3; ++j) {
            V2Holo &h = tracer_.holo[kHoloMenu0 + 1 + j];
            V2Holo &hn = tracer_.holo[kHoloMenu0 + 5 + j];   // its need, over it
            if (j >= nb) {
                h = V2Holo{};
                hn = V2Holo{};
                continue;
            }
            const int k = bar[j];
            const uint64_t have = world_.voxMem(cr->kind[k]), need = cr->bits[k];
            // UNDER IT, WHAT YOU HAVE -- it goes down as you craft (user 2026-10-12: "make sure when crafting something, it
            // takes away to voxel count from the bottom row"), gold when it is enough; OVER IT, what the item needs
            const Vec3 lab = at[kCraftSlots + j] - U * (0.5f * VOXEL_M + 0.06f * kVoxBarFar);
            const Vec3 top = at[kCraftSlots + j] + U * (0.5f * VOXEL_M + 0.05f * kVoxBarFar);
            // ...WHAT IT IS, over it (user 2026-10-12: "at the top of the voxel in the crafting menu, display what the voxel
            // is, like wood for example instead of the deduction")
            holoSetWord(hn, voxKindName(cr->kind[k]), float3(top.x, top.y, top.z), r3, u3, kVoxBarCellM, pale);
            // -- ...AND, REFUSED, WHAT IT IS SHORT BY (user 2026-10-18: "...display a -(number) displaying the voxels
            //    needed to get the item") -- a red "-N" for kDenyTextMs, N the bits still wanted, rounded UP (short by 1500
            //    reads "-2 kb", never a "-1 kb" that would still not be enough). IN PLACE OF WHAT YOU HAVE, not floating
            //    over the name (user 2026-10-19: "instead of the text popping up, have it replace the amount of voxel text
            //    instead breifly") -- then your count again.
            constexpr double kDenyTextMs = 1200.0;
            const double since = simMs_ - craftDenyMs_;
            if (have < need && since >= 0.0 && since < kDenyTextMs) {
                uint64_t n = need - have;
                static const char *kUnit[7] = {"b", "kb", "mb", "gb", "tb", "pb", "eb"};
                int u = 0;
                while (n >= 1000u && u < 6) n = (n + 999u) / 1000u, ++u;
                const float lit = std::max(gold.x, std::max(gold.y, gold.z)) * 1.25f;
                holoSetWord(h, "-" + std::to_string(n) + " " + kUnit[u], float3(lab.x, lab.y, lab.z), r3, u3, kVoxBarCellM,
                            float3(1.0f, 0.07f, 0.06f) * lit);
            } else {
                // (green when there is enough of it -- was gold)
                holoSetWord(h, craftBitsLabel(have), float3(lab.x, lab.y, lab.z), r3, u3, kVoxBarCellM, have >= need ? enough : pale);
            }
            tracer_.holo[kHoloMenu0 + 9 + j] = V2Holo{};   // (slots 9..11 held the old floating "-N": unused now)
        }
        for (int j = nb; j < 3; ++j) tracer_.holo[kHoloMenu0 + 9 + j] = V2Holo{};
        // (NO "press enter" over the cost row -- user 2026-10-14: "remove the press enter text from the e menu"; its slot
        //  kept empty)
        tracer_.holo[kHoloMenu0 + 8] = V2Holo{};
        V2Holo &nm = tracer_.holo[kHoloMenu0 + 4];
        gRingName[0] = 0;
        if (ring) {   // THE RING'S: in the UI pass, the panel's face (gRingName) -- no holo words
            std::string w = "empty";
            if (cr) {
                const int t = craftShow_[size_t(craftItem_)].tool;
                w = cr->label;
                const int pile = t >= 0 ? held_.tool(t).stack : 0;
                if (t >= 0 && held_.stacks(t) && pile > 1) w += " x" + std::to_string(pile);
            }
            std::snprintf(gRingName, sizeof gRingName, "%s", w.c_str());
            nm = V2Holo{};
            tracer_.holo[kHoloMenu0 + 9] = V2Holo{};
        } else if (cr && invMode_ && barrelOpen_ >= 0) {
            // (NO NAME OVER A BARREL'S ITEM -- user 2026-12-02, "stone pick" over it: "remove the text"; the item says it.
            //  The inventory's and the crafting's keep theirs)
            nm = V2Holo{};
            tracer_.holo[kHoloMenu0 + 9] = V2Holo{};
        } else if (cr && invMode_) {   // THE INVENTORY: the name, and how many on a pile ("steak x3")
            const int t = craftShow_[size_t(craftItem_)].tool;
            std::string w = cr->label;
            // (a barrel's storage: how many IT holds -- see barrelOpen_)
            const int pile = barrelOpen_ >= 0 ? barrelHolds(barrelOpen_, craftItem_) : t >= 0 ? held_.tool(t).stack : 0;
            if (t >= 0 && held_.stacks(t) && pile > 1) w += " x" + std::to_string(pile);
            // (a name past twelve glyphs runs on into slot 9 -- free since the cost row's numbers left it; holoSetWord2)
            holoSetWord2(nm, tracer_.holo[kHoloMenu0 + 9], w, float3(itemTop.x, itemTop.y, itemTop.z), r3, u3,
                         kVoxBarCellM * 1.6f * menuK, ink);
        } else if (cr) {
            const float cell = kVoxBarCellM * 1.6f;
            holoSetWord2(nm, tracer_.holo[kHoloMenu0 + 9], cr->label, float3(itemTop.x, itemTop.y, itemTop.z), r3, u3, cell,
                         can ? ink : pale);
        } else {
            // NOTHING TO SHOW: "empty" where the item would stand, the middle of the view, at a name's size (user
            // 2026-10-26: "have the empty text appear more in the middle of the screen on the inventory menu. also have the
            // empty text in the crafting menu as well" -- it sat low, on the voxel bar's row; the crafting showed nothing)
            // ...AND NO WORD AT ALL NOW (user 2026-10-28: "remove the empty text") -- the empty slots' glass says it
            // ...AND "empty" OVER THE MIDDLE SQUARE since (user 2026-10-28: "also label them with empty"): the selected
            // place is an empty one -- its word where an item's name would be, just over its square
            // ...RIDING WITH IT (user 2026-10-28: "the empty text should transition like the regular text above items. it
            // just stays still"): the middle square's own slide along the row and between rows, as an item's name does
            float ex = craftItemSlide_ * kCraftItemPitchM, ey = gCraftRowSlide * kCraftRowPitchM;
            if (ring) ex = 0.0f, ey = gCraftRowSlide * 0.6f - 0.1f - (VOXEL_M + 0.18f);   // (the ring's middle, as a name)
            const Vec3 sqTop = menuAt(reach, ex, ey + 0.04f * reach * sinf(1.6f * craftClock_) + VOXEL_M + 0.18f);
            // (...BUT NONE OVER A BARREL'S STORAGE -- user 2026-12-02, its picture open: "remove the empty text"; the white
            //  voxel says it. The inventory and the crafting keep theirs)
            if (barrelOpen_ >= 0 && invMode_) nm = V2Holo{};
            else holoSetWord(nm, "empty", float3(sqTop.x, sqTop.y, sqTop.z), r3, u3, kVoxBarCellM * 1.6f * menuK, pale);
        }
        // THE MENU'S NAME, TOP MIDDLE (user 2026-10-25: "have inventory in 3x text sizr at the top middle of the ui. have
        // crafting text over on the crafting menu"): three times the item's name, at the items' distance, near the top
        // of the view (the lens's own half height there)
        {
            // ...HALF AS FAR OVER THE MENU'S TOP (user 2026-10-25: "bring the big text words closer down to the top of the
            //  menu. halve the distance on both menus")
            const float viewTopM = reach * tanf(0.5f * viewFov() * 3.14159265f / 180.0f) * 0.86f;
            // ...AT ONE HEIGHT FOR BOTH MENUS (user 2026-10-26: "put the crafting text as high up as the inventory text on
            //  the screen"): measured from the grid's top with its rows over the middle one up (kCraftRowPitchM), not from
            //  what this menu shows -- the crafting's fewer rows had put its title lower
            const float fullTopM = overBarrel ? menuTopM : std::max(menuTopM, kCraftRowPitchM + 0.55f);
            // (over a barrel: just over the grid -- the view's top means nothing to a panel pinned in the world)
            const float topM = overBarrel ? fullTopM + 0.45f : fullTopM + std::max(0.25f, 0.5f * (viewTopM - fullTopM));
            const Vec3 tAt = overBarrel ? menuAt(reach, 0.0f, topM) : pos_ + craftFlat_ * reach + up * topM;
            // (a barrel's screen is "storage" -- user 2026-11-02: "it says the inventory screen, but make the text at the top
            //  say storage"; see barrelOpen_)
            // (NO TITLE OVER THE INVENTORY -- user 2026-11-20: "remove the inventory text at the top"; the crafting's and a
            //  barrel's storage keep theirs)
            // (...AND NONE OVER A BARREL NOW -- user 2026-12-02: "remove the storage text")
            if (ring || (barrelOpen_ >= 0 && invMode_)) tracer_.holo[kHoloMenu0 + 13] = V2Holo{};
            else
                holoSetWord(tracer_.holo[kHoloMenu0 + 13], barrelOpen_ >= 0 && invMode_ ? "storage" : invMode_ ? "inventory" : "crafting",
                            float3(tAt.x, tAt.y, tAt.z), r3,
                            u3, kVoxBarCellM * 1.6f * 3.0f * menuK, ink);
        }
        craftShown_ = true;
    } else if (craftShown_) {
        gRingName[0] = 0;
        for (int j = 1; j <= 13; ++j) tracer_.holo[kHoloMenu0 + j] = V2Holo{};   // (9..11: the short-by numbers, 12 the keys, 13 the title)
        craftShown_ = false;
    }
    // THE INVENTORY'S ITEM REACHED THE HAND (see gCraftAbsorb.toHand): the hand takes it as the menu goes (setCraftOpen
    // gives the hand craftPrevTool_ back as it closes -- this one now)
    if (gInvHandDone) {
        gInvHandDone = false;
        gCraftAbsorb.toHand = false;
        if (craftOpen_ && gCraftAbsorb.tool >= 0) {
            craftPrevTool_ = gCraftAbsorb.tool;
            // (out of a barrel: the flight ended at the hand, so it is simply there -- no drop and bounce of a swap, as the
            //  bench's /bench tool -- HeldItem::selectNow; setCraftOpen's select() then finds it already in the hand)
            if (gAbsorbBarrel && held_.ready()) held_.selectNow(gCraftAbsorb.tool);
            std::printf("v2: inventory -- %s into the hand%c", held_.tool(gCraftAbsorb.tool).name, 10);
            std::fflush(stdout);
            setCraftOpen(false);
        }
    }
}

void ForestApp::pressButton(int b) {
    if (b == 0) {
        beginQuit();
    } else if (b == 1) {
        leaveRoom();
    } else if (b == 2) {
        openDiscord();
    } else if (b == 3) {
        // -- THE COMPASS TAKES YOU SOMEWHERE ELSE IN THE PINE FOREST (user 2026-10-13: "when the player clicks on the
        //    compass, instead of the ui menu, just teleport them somewhere else in the pine forest") -- it opened the 3D
        //    teleport list (tickTeleport3d, user 2026-10-07) until now. The menu goes, as the green button puts it away;
        //    the spot is beside a lidar tree well into the wood (pickForestSpawn), kTravelMinM from here at least, and the
        //    jump is tickTravel's: dark, loaded, put down, light.
        if (hopPending() || travelT0_ >= 0.0 || deathAtMs_ >= 0.0 || !clip_.ok || world_.levelOn()) return;
        if (menuOpen_) setMenuOpen(false);
        leaveRoom();
        // -- ...UNLESS THERE ARE PLACES (--places, earth.bat -- user 2026-11-13: "when I press the navigation icon in the
        //    esc menu, bring up the locations. should just be north cascades and smokies"): the gold 3D list
        //    (tickTeleport3d) with the maps; a pick goes there (respawnToBiome -> switchPlace), ESC back to the menu
        if (!opt_.places.empty()) {
            setCapture(true);
            biomeMenu_ = true;
            return;
        }
        respawnUsed_ = true;
        const float keepX = opt_.camX, keepZ = opt_.camZ, keepYaw = opt_.yaw;   // (the spawn's own: pickForestSpawn writes them)
        const double hereX = clip_.originX + double(player_.pos.x), hereZ = clip_.originZ + double(player_.pos.z);
        bool got = false;
        for (int tries = 0; tries < 8 && !got; ++tries) {
            if (!pickForestSpawn()) break;
            const double wx = clip_.originX + double(opt_.camX), wz = clip_.originZ + double(opt_.camZ);
            if ((wx - hereX) * (wx - hereX) + (wz - hereZ) * (wz - hereZ) < kTravelMinM * kTravelMinM) continue;
            travelWX_ = wx, travelWZ_ = wz, travelYaw_ = opt_.yaw, travelPitch_ = 0.0f;
            got = true;
        }
        opt_.camX = keepX, opt_.camZ = keepZ, opt_.yaw = keepYaw;
        if (!got) return;
        travelT0_ = simMs_;
        travelDoneMs_ = -1.0;
        travelMoved_ = false;
        travelSettled_ = 0;
        travelWasFlying_ = player_.fly;
        std::printf("v2: compass -- off to the wood at (%.0f, %.0f)\n", travelWX_, travelWZ_);
        std::fflush(stdout);
    } else if (b == 4) {
        // -- THE GLOBE IS THE INTERNET (user 2026-11-01: "make it link to the internet") -- the menu goes and the game's
        //    own browser comes up in front of you (F6's); a build with no Chromium, or the players', opens the system's
        leaveRoom();
        // (the players' build's own panel too since 2026-11-01 -- user: "the internet window doesnt work correctly like
        //  run.bat does": it opened the system's browser)
        if (WebPanel::available()) {
            openWeb(std::string());
        } else {
#if defined(_WIN32)
            ShellExecuteA(nullptr, "open", "https://www.google.com", nullptr, nullptr, SW_SHOWNORMAL);
#endif
        }
        std::printf("  room     globe -- the internet\n");
        std::fflush(stdout);
    } else if (b == 5) {
        // -- THE BOOK OPENS THE CREDITS (user 2026-11-01) -- the menu goes, as the green button puts it away, and the
        //    names stand in front of you (tickCredits3d)
        leaveRoom();
        creditsOpen_ = true;
    }
}

// -- THE CREDITS AS 3D TEXT (user 2026-11-01: "when left clicking on the book, this shows the credits. I want you to list
//    me at the top. have my section be called creator - blake. then theres a developer - neutron. then mizohi - artist.
//    list the name first actually") ----------------------------------------------------------------------------------
// The teleport list's block (Tonemap.cs.slang pad0 = 5, gKeyText) in the menus' gold, 3 m out and centred on the view,
// a line a name -- the settings' first slot carries it, idle with the settings closed. A left click or ESC puts it away
// (ESC carries on to the menu, as the teleport list's does -- app_input.cpp).
static bool gCreditsShown = false;
static Vec3 gCreditsFlat{0.0f, 0.0f, -1.0f};

void ForestApp::tickCredits3d() {
    static const bool kCreditsTest = std::getenv("V2_CREDITS_TEST") != nullptr;   // holds it open for a --shot
    if (kCreditsTest && shotFrames_ >= 200 && !pauseOpen_) creditsOpen_ = true;
    V2Holo &k = tracer_.holo[kHoloMenu0];
    auto hide = [&] {
        if (gCreditsShown) {
            k = V2Holo{};
            std::memset(tracer_.keyText, 0, sizeof(tracer_.keyText));
        }
        gCreditsShown = false;
    };
    if (creditsOpen_ && (menuOpen_ || pauseOpen_ || biomeMenu_ || deathAtMs_ >= 0.0)) creditsOpen_ = false;
    if (!creditsOpen_) {
        hide();
        return;
    }
    // ...A CLICK PUTS IT AWAY, and is not a swing (the button's release re-arms it -- app_capture.cpp)
    if (gCreditsShown && getInputState().isMouseButtonClicked(Input::MouseButton::Left)) {
        creditsOpen_ = false;
        swingArmed_ = false;
        hide();
        return;
    }
    // THE HEADING, taken flat as it appears and kept (the teleport list's way)
    if (!gCreditsShown) {
        const Vec3 f = forward();
        const float fl = sqrtf(f.x * f.x + f.z * f.z);
        gCreditsFlat = fl > 1e-3f ? Vec3(f.x / fl, 0.0f, f.z / fl) : Vec3(0.0f, 0.0f, -1.0f);
    }
    gCreditsShown = true;

    // THE LINES, the name first and the creator at the top, each centred across the block's whole width
    static const char *kLines[] = {"credits", "", "blake - creator", "neutron - developer", "mizohi - artist"};
    constexpr int kLineCount = int(sizeof(kLines) / sizeof(kLines[0]));
    std::memset(tracer_.keyText, 0, sizeof(tracer_.keyText));
    for (int l = 0; l < kLineCount; ++l) {
        const int len = mini(int(std::strlen(kLines[l])), kKeyRowChars);
        const int at = (kKeyRowChars - len) / 2;
        for (int c = 0; c < len; ++c) {
            const uint32_t i = uint32_t(l * kKeyRowChars + at + c);
            tracer_.keyText[i >> 2] |= uint32_t(keyCharCode(kLines[l][c])) << (8 * (i & 3));
        }
    }

    // THE BLOCK: 3 m out, its middle on the view, the lines' middle at eye level
    const Vec3 F = gCreditsFlat, U(0.0f, 1.0f, 0.0f);
    const Vec3 R = normalize(cross(F, U));
    constexpr float kCellM = 0.014f, kPitch = 9.0f;
    const float colMid = 0.5f * float(kKeyRowChars) * float(kHoloAdvance) * kCellM;
    const float tall = float(kLineCount) * kPitch * kCellM;
    const Vec3 o = player_.eyePosition() + F * 3.0f - R * colMid + U * (0.5f * tall);
    k = V2Holo{};
    k.org = float3(o.x, o.y, o.z);
    k.cell = kCellM;
    k.right = float3(R.x, R.y, R.z);
    k.up = float3(U.x, U.y, U.z);
    k.count = uint32_t(kLineCount);
    k.pad0 = 5.0f;
    k.pad1 = kPitch;
    k.tint = goldInk();   // the menu's gold
}

// THE BOOT'S 3D FINISH (see bootLoading_): the view held over the spawn while the models go in, then the travel down
void ForestApp::tickBootLoad() {
    if (!bootLoading_) return;
    if (bootLoadT0_ < 0.0) {   // the spawn, as the load left it
        bootLoadT0_ = simMs_;
        bootSpawnWX_ = clip_.originX + double(player_.pos.x), bootSpawnWZ_ = clip_.originZ + double(player_.pos.z);
        bootSpawnYaw_ = yaw_, bootSpawnPitch_ = pitch_, bootViewYaw_ = yaw_;
        bootWasFly_ = player_.fly;
        std::printf("v2: boot -- the 3D finish: the models go in over the spawn (%.0f, %.0f)\n", bootSpawnWX_, bootSpawnWZ_);
        std::fflush(stdout);
    }
    const double age = (simMs_ - bootLoadT0_) * 0.001;
    const float lx = float(bootSpawnWX_ - clip_.originX), lz = float(bootSpawnWZ_ - clip_.originZ);
    const float gy = clip_.topAt(lx, lz);
    player_.fly = true;
    player_.vy = 0.0f;
    player_.pos = Vec3(lx, (gy > -1e29f ? gy : player_.pos.y) + kBootUpM, lz);
    pos_ = player_.eyePosition();
    yaw_ = bootViewYaw_ + float(age) * kBootTurnDegS, pitch_ = kBootPitchDeg;
    if (!trees_.stepModels(world_, kBootBudgetMs)) return;
    // ALL IN: the tables for the models born after the load's (the bow's lesson -- see craftBowBaseLive), and the
    // compass's travel down to the spawn
    world_.assignModelTables();
    // ...AND THE FIRST REGIONS NOW, as the load did straight after the models: the band is made here, before the
    // grass's blades are put in it (grassUpdate runs later this frame -- without the band they went nowhere)
    trees_.update(clip_, pos_, world_);
    trees_.reserveSnowRoom(world_);   // (the snow's copies' triangles, kept now -- no growth when it snows)
    bootLoading_ = false;
    travelWX_ = bootSpawnWX_, travelWZ_ = bootSpawnWZ_, travelYaw_ = bootSpawnYaw_, travelPitch_ = bootSpawnPitch_;
    travelWasFlying_ = bootWasFly_;
    travelT0_ = simMs_, travelDoneMs_ = -1.0, travelMoved_ = false, travelSettled_ = 0;
    std::printf("v2: boot -- the models went in over %.1f s; down to the spawn\n", age);
    std::fflush(stdout);
}

float ForestApp::travelFade() const {
    if (travelT0_ < 0.0) return 0.0f;
    if (travelDoneMs_ >= 0.0) return float(std::clamp(1.0 - (simMs_ - travelDoneMs_) / kTravelFadeMs, 0.0, 1.0));
    return float(std::clamp((simMs_ - travelT0_) / kTravelFadeMs, 0.0, 1.0));
}

void ForestApp::tickTravel() {
    if (travelT0_ < 0.0) return;
    const double age = simMs_ - travelT0_;
    const float lx = float(travelWX_ - clip_.originX), lz = float(travelWZ_ - clip_.originZ);
    if (travelDoneMs_ < 0.0) {
        if (!travelMoved_ && age >= kTravelFadeMs) {   // dark now: the view goes ahead, and the wood streams in round it
            travelMoved_ = true;
            tracer_.resetHistory();
        }
        if (travelMoved_) {   // ...held there, in the air over the spot, until it has loaded (no walking off into nothing)
            const float gy = clip_.topAt(lx, lz);
            player_.fly = true;
            player_.pos = Vec3(lx, gy > -1e29f ? gy + 0.5f : player_.pos.y, lz);
            player_.vy = 0.0f;
            pos_ = player_.eyePosition();
            yaw_ = travelYaw_, pitch_ = travelPitch_;
            // ...and the grass round the eye picked off the new ground (TreeStream::grassReady): the curtain
            // lifted on a bare disc that filled in at the first step
            const bool settled = clip_.settled && gmesh_.queued == 0 && trees_.pendingRegions == 0 && trees_.grassReady();
            travelSettled_ = settled ? travelSettled_ + 1 : 0;
            if (travelSettled_ >= 10 || age >= kTravelFadeMs + kRespawnCapMs) {
                player_.fly = travelWasFlying_;
                if (!player_.fly) player_.placeOnGround(walkWorld(), lx, lz);
                pos_ = player_.eyePosition();
                if (physics_.available()) rebuildGroundPatch();
                tracer_.resetHistory();
                travelDoneMs_ = simMs_;
                std::printf("v2: compass -- arrived, the wood loaded in %.1f s (%s)\n", age * 0.001,
                            travelSettled_ >= 10 ? "settled" : "gave up waiting");
                std::fflush(stdout);
            }
        }
    } else if (simMs_ - travelDoneMs_ >= kTravelFadeMs) {
        travelT0_ = travelDoneMs_ = -1.0;   // the curtain is up again
    }
}

// THE FAMILIES ON ONE ENTRY (user 2026-11-18: "put the adult bear with the cubs on one thing... put the chicken family on
// one thing"): the wood's rows by name -- the first in the middle, the rest at (right, toward the camera) metres
struct DeckFamilyMember { const char *name; float right, toward, up; };   // (up: metres over the first -- a school's depths)
struct DeckFamily { const char *label; DeckFamilyMember members[12]; };
// A MEMBER IS: a wood row by its name ("bear"), or by its dir ("dir:gen_greengecko" -- two rows called "gecko"), a field
// Birds species ("bird:3"), or a life folder ("file:blue_bird" -- the user's own .vox strips)
static const DeckFamily kDeckFamilies[] = {
    {"bear family", {{"bear", 0.0f, 0.0f}, {"cub", -1.6f, 2.6f}, {"cub", 1.4f, 2.9f}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (two BABY CHICKS -- the row named "chick" is the arctic's penguin chick, penguin_gen/chick: user 2026-11-18, "theres a
    //  baby penguin with the chicken family, remove it")
    {"chicken family", {{"chicken", 0.0f, 0.0f}, {"rooster", 1.3f, -1.2f}, {"baby chick", -0.6f, 1.0f}, {"baby chick", 0.5f, 1.2f},
                        {nullptr, 0, 0}}},
    // (user 2026-11-18: "put the grass snake on the same slot as the cobra") -- the row named "snake" is the grass snake
    {"snake", {{"cobra", 0.0f, 0.0f}, {"snake", 0.0f, 1.6f}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-12-08: the deck's bunny is earth.bat's grown rabbit now -- "rabbit", Bunnies::deckRabbitStrip, not the old
    //  hand-made life/bunny folder -- and "put the snow bunny and the regular bunny on the same slot, next to one another")
    // (...THE WILDMESH PAIR ONLY, the snow one BESIDE the tan -- user 2026-12-08: "put it to the side of the tan bunny, not
    //  behind it" / "remove the old bunnies from the platform": the deck's life stands side-on, so beside is toward the
    //  camera, as the lizards and the snakes; the grown rabbit and the grown snow bunny come off the deck, see below)
    // (...THE TAN ONE 10 VOXELS AHEAD -- user 2026-12-08: "move the tan bunny forward by 10 voxels": the deck life faces
    //  +right, and the lead stands at the middle, so the snow one steps 1 m back along it)
    // (...THE SNOW BUNNY OFF THE DECK -- user 2026-12-08: "on the asset editor, remove the snow bunny completely as well as in
    //  earth.bat": the tan one alone; it was {"file:snowrabbit_wm", -1.0f, 1.4f} beside it)
    // (...AND THE MOUSE BESIDE IT -- user 2026-12-08: "in asset.bat I want you to put a mouse next to it": the game's mouse
    //  row (life/rat_wm), beside the rabbit toward the camera, as the snow bunny stood)
    // (...THE MOUSE OFF IT AGAIN -- user 2026-12-08: "remove the mouse on the bunny tab": the tan rabbit alone; it was
    //  {"mouse", 0.0f, 1.1f}. The mouse keeps its own entry on the list)
    {"bunny", {{"file:rabbit_wm", 0.0f, 0.0f}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "put the desert and green lizard on one slot") -- both rows are named "gecko"
    {"lizards", {{"dir:gen_gecko", 0.0f, 0.0f}, {"dir:gen_greengecko", 0.0f, 1.4f}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "put the gorilla family on one slot")
    {"gorilla family", {{"silverback", 0.0f, 0.0f}, {"gorilla", -1.8f, 1.6f}, {"baby gorilla", 1.2f, 2.2f}, {nullptr, 0, 0},
                        {nullptr, 0, 0}}},
    // (user 2026-11-18: "put the baby penguin with the penguin") -- the row named "chick" is the penguin's (penguin_gen/chick)
    {"penguins", {{"penguin", 0.0f, 0.0f}, {"chick", -0.9f, 1.0f}, {"chick", 0.8f, 1.2f}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "put all the song birds in one slot" / "pull my .vox song birds. the pink one is good"): the user's
    //  own hand-made blue bird, robin, cardinal and pink bird (life/<name>: rotate + flight) -- the field's pink bird (bird:3)
    //  stood still: its perched cycle is ONE model turned at draw time ("the pink bird isnt moving like the other song birds")
    // ...EACH ON ITS OWN TAB AGAIN, FIRST IN THE LINE-UP (user 2026-11-20: "put each song bird on its own tab.." / "make song
    //  birds the first life in the line up... 1... 2....3"): one-member families, so each is still the user's own .vox
    //  strips (file:<name>), and `rank` below puts them 1-4
    {"blue bird", {{"file:blue_bird", 0.0f, 0.0f}, {nullptr, 0, 0}}},
    {"robin", {{"file:robin", 0.0f, 0.0f}, {nullptr, 0, 0}}},
    {"cardinal", {{"file:cardinal", 0.0f, 0.0f}, {nullptr, 0, 0}}},
    {"pink bird", {{"file:pink_bird", 0.0f, 0.0f}, {nullptr, 0, 0}}},
    // (user 2026-11-23: "make a yellow version of the song birds" -- the blue bird turned yellow; then "call the yellow bird
    //  wren", repainted brown by the user, life/wren; its own tab, fifth in the line-up, singing the user's wren)
    {"wren", {{"file:wren", 0.0f, 0.0f}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "put the wolf and wolf pup on one")
    {"wolves", {{"wolf", 0.0f, 0.0f}, {"wolf pup", -1.3f, 1.8f}, {"wolf pup", 1.2f, 2.1f}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "generate a calf next to the cow. high quality based off the mother") -- life/cow (the WildMesh cow,
    //  out of the wood since 10-04) and life/calf, the same model baked at a calf's size (bake_animals.py 'calf')
    {"cow and calf", {{"file:cow", 0.0f, 0.0f}, {"file:calf", 0.6f, 2.6f}, {nullptr, 0, 0}, {nullptr, 0, 0}, {nullptr, 0, 0}}},
    // (user 2026-11-18: "find me a high quality salmon and cod and voxelize it ... replace our current cod and salmon ... put
    //  the salmon and cod on one slot") -- life/cod_hq and life/salmon_hq (Sketchfab CC-BY scans, tools/fish_swim.py's swim)
    // (...apart: two 2 m fish side on, 1.8 m toward the camera, read as one through the other -- "the cod and salmon dont look
    //  right"; now 3 m apart and the salmon a metre higher)
    // (...the THIRD cod and salmon, 2026-11-18 "find me new cod and salmon models. these look terrible": the WildMesh trout in
    //  each one's coat -- bake_animals cod_wm / salmon_wm, paint_fish)
    {"cod and salmon", {{"file:cod_wm", 0.0f, 0.0f}, {"file:salmon_wm", 0.0f, 1.2f, 0.4f}}},   // (real size, 0.8 m: closer)
    // (user 2026-11-18: "put all the small tropical fish on one slot") -- the reef's six (swim) and the tropics' six (dory
    //  among them), a school of twelve in a 4 x 3 block, floating with the first
    // (...one of each, spread out at different depths -- user 2026-11-18: "spread out the tropical fish much more.... different
    //  heights... I also see duplicates. clean it up": the tropics' set repeated the reef's five; its dory stays)
    // (THE TROPICAL FISH SLOT TAKEN APART AGAIN -- user 2026-11-18: "do the same for the small tropical fish" (each on its
    //  own slot, no group): the reef's six are their own entries, as their folders)
    // (...and "put the fly and bee and dragon fly with the other insects")
    // (...spread out -- user 2026-11-18, "spread out the insects slot more": 1.8 m apart, the fliers in the air)
    // (spread AWAY from the camera, not toward it -- user 2026-11-18: "zoom me out more on the insects panel... its sits too
    //  close to face": the back rows stood 4.6 m toward a player stood 5 m off, in his face)
    // (THE INSECTS SLOT TAKEN APART -- user 2026-11-18: "put the insects on seperate slots. remove them as a group": each its
    //  own entry again, as its life folder)
    // (user 2026-11-18: "put the fox and arctic fox in one slot")
    // (the "foxes" slot is THE REFINED RED FOX alone now -- user 2026-11-18: "instead of the foxes on 25.... replace it with the
    //  45 redfox.... no arctic fox yet": life/redfox, its own entry taken off by this one; both rows hidden, kDeckHiddenRows)
    {"red fox", {{"file:redfox", 0.0f, 0.0f}}},
    // (user 2026-11-18: "put the buck and doe in one slot") -- the couple of the wood's rows (deer_buck + deer_doe; the
    //  whitetail buck keeps its own slot)
    {"buck and doe", {{"dir:deer_buck", 0.0f, 0.0f}, {"dir:deer_doe", 0.0f, 2.2f}}},
    // (user 2026-11-18: "create jaguar cubs and black panther cubs" / "create a baby camel") -- the wood's adults and the
    //  parents' models baked small (life/jaguar_cub, panther_cub, camel_calf)
    {"polar bears", {{"polar bear", 0.0f, 0.0f}, {"file:polarbear_cub", -1.6f, 2.6f}, {"file:polarbear_cub", 1.4f, 2.9f}}},
    {"jaguar and cubs", {{"jaguar", 0.0f, 0.0f}, {"file:jaguar_cub", -1.4f, 2.4f}, {"file:jaguar_cub", 1.3f, 2.7f}}},
    {"black panther and cubs", {{"panther", 0.0f, 0.0f}, {"file:panther_cub", -1.4f, 2.4f}, {"file:panther_cub", 1.3f, 2.7f}}},
    {"camel and calf", {{"camel", 0.0f, 0.0f}, {"file:camel_calf", 0.8f, 3.0f}}},
    // (user 2026-12-03: "make sure the new duck is in the asset.bat") -- the baked mallards, the drake and the hen together
    {"mallards", {{"file:mallard_drake", 0.0f, 0.0f}, {"file:mallard_hen", 1.4f, 0.4f},   // ...and their ducklings (12-03)
                  {"file:mallard_duckling", 0.3f, 1.7f}, {"file:mallard_duckling", 0.9f, 2.1f}, {"file:mallard_duckling", 1.5f, 1.8f}}},
    // (THE PARROTS TAKEN OFF -- user 2026-11-19: "remove the parrots from the asset editor"; they were one slot, user
    //  2026-11-18 "put the parrots on one slot": {"parrots", bird:5 6 7 8} -- the field's macaws and cockatoo, still in the game)
    // THE THREE HORSES (user 2026-11-18: "put the black horse and the white horse on the same level as the horse. put the
    // other 2 on either side of the brown one and slightly behind"): the bay in the middle, the game's own white and black
    // coats of it (Bunnies::addCoats -- "coat:<row>:<0 white | 1 black>") a horse's width and more to each side, a little back
    // (IN A LINE, nose to tail as they stand side-on, a metre and more between -- user 2026-11-18: "put the 3 horses in a
    //  line next to each other. make sure theres enough space")
    // (...THE BROWN ONE ALONE -- user 2026-11-18: "on the horses tab... just show the brown one"; the white and black coats
    //  were {"coat:horse:0", 6.5f, 0.0f}, {"coat:horse:1", -6.5f, 0.0f})
    {"horses", {{"horse", 0.0f, 0.0f}}},   // (a horse is 4.1-5.4 m nose to tail at its run)
};
// the wood row a member names (-1: none, or not a row)
static int deckMemberKind(const Bunnies &b, const char *nm) {
    if (!nm || std::strncmp(nm, "bird:", 5) == 0 || std::strncmp(nm, "file:", 5) == 0) return -1;
    std::string coatRow;   // ("coat:horse:1" -> the row "horse")
    if (std::strncmp(nm, "coat:", 5) == 0) {
        coatRow = nm + 5;
        coatRow = coatRow.substr(0, coatRow.find(':'));
        nm = coatRow.c_str();
    }
    const bool byDir = std::strncmp(nm, "dir:", 4) == 0;
    for (int k = 0; k < kMarchKinds; ++k) {
        if (!b.deckHasClips(k)) continue;
        if (byDir) {
            const std::string d = kMarchSpec[k].dir;
            if (d.substr(0, d.find('/')) == nm + 4) return k;
        } else if (std::strcmp(kMarchSpec[k].name, nm) == 0) {
            return k;
        }
    }
    return -1;
}
static constexpr int kDeckFamilyN = int(sizeof kDeckFamilies / sizeof kDeckFamilies[0]);
static constexpr int kDeckFrogKind = -900000;   // (the woods frog's entry -- publishDeckCow; checked before the birds' <= -1000)

// THE ANIMAL ON THE COVE'S FLOOR (--deck-cow, asseteditor.bat -- user 2026-11-18: "import the cow into the asset editor.
// nothing else in the asset editor ... the cow we imported before", then "put the bear on the asseteditor.bat too. let me
// cycle through different animals with the keys , and .", then "let the life go through all of their animations.... but
// let them do it stationary. when it comes to fish... make them float and go through their animations"): ALL of the
// game's baked life under game/assets/life -- a folder is an animal when it, or a folder in it, holds a 00.vox strip
// (the WildMesh cow first, the black bear next, the rest by path: the marchers' clip folders, the critters' and fish's
// loose strips, the birds' flight/rotate, the reef's and the tropics' own folders). Its clips play one after another IN
// PLACE -- idle, walk, run, graze, drink, alert, swim, then any others -- each for at least kDeckClipSec in whole loops,
// at its clips.json rate (10 a second without one). A swimmer (a swim clip, a fish's folder, the reef, the tropical fish)
// floats kDeckFloatM over the floor. Loaded as it comes up, the one before let go.
// THE TAKE THE DECK'S ANIMAL JUST CALLED WITH, ON SCREEN (user 2026-11-20: "label out each sound snippet in order on screen
// so I can see which sound is which"): "call 2 / 4:  jay" -- drawn by app_gui.cpp under the animal's name for kDeckCallShowS
char gDeckCallSaid[96] = {};
double gDeckCallAt = -1.0;
// THE VOICE AN ENTRY OF THE DECK SPEAKS WITH (user 2026-11-18: "can you also add all the life sounds to the asset editor"):
// its label (a row's name, a family's, a life folder's) to the census name its calls are filed under in LifeSound --
// nullptr for the silent (the cats, the fish, most of the rest)
static const char *deckVoiceFor(std::string l) {
    for (char &ch : l) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    const auto has = [&](const char *w) { return l.find(w) != std::string::npos; };
    if (has("jaguar") || has("panther") || has("lion") || has("leopard")) return nullptr;   // (the cats are silent)
    if (has("rooster")) return "rooster";
    if (has("chick") && !has("chicken")) return "baby chick";
    if (has("chicken") || has("hen")) return "chicken";
    if (has("turkey")) return "turkey";
    if (has("goat")) return "goat";   // (the mountain goat, 2026-11-20)
    if (has("mouse") || has("rat_wm") || l == "rat") return "mouse";   // (the user's own mouse.mp3, cut in four -- 2026-11-22)
    if (has("beaver")) return "beaver";   // (its tail slap, 2026-11-20)
    // (the Sonniss bundles' voices, 2026-11-20 -- LifeSound's table)
    if (has("horse")) return "horse";
    if (has("cow") || has("calf")) return "cow";
    if (has("eagle")) return "eagle";
    if (has("boar") || has("pig")) return "wild boar";
    if (has("camel")) return nullptr;   // (silent -- user 2026-11-22: "remove the camel sounds")
    if (has("cobra") || has("cottonmouth") || has("snake")) return "cobra";
    if (has("walrus") || has("seal")) return "walrus";
    if (has("flamingo")) return "flamingo";
    if (has("dolphin")) return "dolphin";
    if (has("raccoon")) return "raccoon";
    if (has("fox")) return "red fox";
    if (has("wolf") || has("wolves")) return "wolf";   // ("wolves" -- the family's label -- holds no "wolf": it was silent, 2026-11-20)
    if (has("gorilla") || has("silverback")) return "silverback";
    if (has("orangutan")) return "orangutan";
    if (has("monkey")) return "monkey";
    if (has("cub")) return "cub";
    if (has("bear")) return "bear";
    if (has("moose") || has("elk")) return "moose";
    if (has("buck")) return "buck";   // (the buck and the doe each their own call, 2026-11-21 -- "dir:deer_buck" first)
    if (has("deer") || has("doe") || has("whitetail")) return "deer";
    if (has("squirrel")) return "squirrel";
    if (has("loon")) return "loon";
    if (has("duck") || has("mallard")) return "duck";   // (the mallards' quacks -- 2026-11-23; ducklings too)
    if (has("owl")) return "owl";
    if (has("toucan")) return "toucan";
    if (has("macaw") || has("parrot")) return "macaw";
    if (has("cockatoo")) return "cockatoo";
    if (has("frog")) return "frog";
    if (has("alligator") || has("gator")) return "alligator";
    if (has("raven")) return "raven";
    // (each songbird its own song -- user 2026-11-20; the pink bird and the flocks the shared songbird calls)
    if (has("cardinal")) return "cardinal";
    if (has("robin")) return "robin";
    if (has("blue bird") || has("bluebird")) return "blue bird";
    if (has("wren")) return "wren";   // (the yellow bird renamed the wren, repainted by the user -- 2026-11-23)
    if (has("songbird") || has("pink bird")) return "songbird";
    if (l == "bee" || l == "file:bee" || (l.size() > 4 && l.compare(l.size() - 4, 4, "/bee") == 0)) return "bee";
    if (l == "fly" || l == "file:fly" || (l.size() > 4 && l.compare(l.size() - 4, 4, "/fly") == 0)) return "fly";
    return nullptr;
}

void ForestApp::publishDeckCow() {
    namespace fs = std::filesystem;
    static constexpr double kDeckClipSec = 3.0;
    static constexpr float kDeckFloatM = 1.0f;
    const fs::path root = fs::path(asset("game/assets/life"));
    const auto hasStrip = [](const fs::path &d) { std::error_code e; return fs::exists(d / "00.vox", e); };
    const auto subdirs = [](const fs::path &d) {
        std::vector<fs::path> v;
        std::error_code e;
        for (const auto &s : fs::directory_iterator(d, e)) {
            std::error_code e2;
            if (s.is_directory(e2)) v.push_back(s.path());
        }
        std::sort(v.begin(), v.end());
        return v;
    };
    if (!deckCowTried_) {
        deckCowTried_ = true;
        // EVERY STRIP READ ONCE, OFF THE FRAME (user 2026-11-18: "game freezing when switching life"): a switch reads its
        // animal's .vox files on the frame, and the FIRST read of a folder waits on the disk -- the beaver's 132 small
        // files (557 KB) took 21.6 s while a map bake was reading lidar off the same drive, and 66 ms the second time. A
        // thread reads the whole life folder (~60 MB, ~7000 files) once as the editor opens, so the switch finds them in
        // the system's cache; nothing is kept here
        std::thread([root]() {
            const auto t0 = std::chrono::steady_clock::now();
            std::error_code e;
            size_t files = 0, bytes = 0;
            std::vector<char> buf(1 << 16);
            for (fs::recursive_directory_iterator it(root, e), end; it != end; it.increment(e)) {
                if (e) break;
                std::error_code e2;
                if (!it->is_regular_file(e2)) continue;
                if (FILE *f = std::fopen(it->path().string().c_str(), "rb")) {
                    for (size_t r; (r = std::fread(buf.data(), 1, buf.size(), f)) > 0;) bytes += r;
                    std::fclose(f);
                    ++files;
                }
            }
            std::printf("v2: asset editor -- %zu life files (%.0f MB) read ahead in %.1f s\n", files, double(bytes) / 1048576.0,
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            std::fflush(stdout);
        }).detach();
        std::function<void(const fs::path &, int)> scan = [&](const fs::path &d, int depth) {
            const std::vector<fs::path> subs = subdirs(d);
            // A COLLECTION, NOT AN ANIMAL: each folder in it is one (tropical_life's coconut, crab, flamingo and starfish
            // were played as one animal's clips -- user 2026-11-18, "remove the coconut")
            static const char *kCollections[] = {"tropical_life", "reef"};
            for (const char *col : kCollections)
                if (d.filename().string() == col) {
                    for (const fs::path &s2 : subs) scan(s2, depth + 1);
                    return;
                }
            bool clips = hasStrip(d);
            for (const fs::path &s : subs) clips = clips || hasStrip(s);
            std::error_code e;
            if (clips) {
                deckAnimals_.push_back(fs::relative(d, root, e).generic_string());
                return;
            }
            if (depth < 3)
                for (const fs::path &s : subs) scan(s, depth + 1);
        };
        for (const fs::path &d : subdirs(root)) scan(d, 1);
        // THE WOOD'S OWN SPECIES ARE SHOWN AS THE WOOD DRAWS THEM (user 2026-11-18: "the rooster doesnt match the rooster in
        // the earth.bat" -- its row is rooster_gen, GENERATED at load, and life/rooster a bake no row reads; the turtle the
        // same, gen_turtle): every marcher kind with clips loaded is an entry of its own, its frames the wood's (Bunnies::
        // deckClip). A life folder that is a row's own (its dir) or carries a row's name is dropped -- the row stands for it
        std::vector<std::pair<std::string, int>> all;
        std::vector<std::string> taken;
        std::vector<int> seenModels;
        std::vector<std::string> seenDirs;
        for (int k = 0; k < kMarchKinds; ++k) {
            if (!bunnies_.deckHasClips(k)) continue;
            const std::string dir = kMarchSpec[k].dir;
            // ...BUT A ROW THE WOOD NEVER LOADED ITS BAKE FOR (count 0 -- the cow, out of the game since 10-04 -- keeps only
            // the generator's stand-in, a caribou: user 2026-11-18 "the cow in game is showing a deer like animal"): its
            // folder stands for it, as baked
            if (!bunnies_.deckBaked(k) && hasStrip(root / fs::path(dir))) continue;
            // ...AND ONE ENTRY A MODEL (user 2026-11-18: "32 and 33 are the same animal" -- two rows, "deer", wear the doe's
            // one strip): a row whose first idle frame is a model already listed is the same animal
            {
                const int m0 = bunnies_.deckFirstModel(k);
                if (std::find(seenModels.begin(), seenModels.end(), m0) != seenModels.end()) continue;
                if (std::find(seenDirs.begin(), seenDirs.end(), dir) != seenDirs.end()) continue;
                seenModels.push_back(m0);
                seenDirs.push_back(dir);
            }
            taken.push_back(dir.substr(0, dir.find('/')));
            taken.push_back(kMarchSpec[k].name);
            bool dup = false;
            for (const auto &a : all) dup = dup || a.first == kMarchSpec[k].name;
            // (the row named "chick" is the penguin's -- penguin_gen/chick -- said so on the list)
            const std::string nm = std::strcmp(kMarchSpec[k].name, "chick") == 0 && dir.rfind("penguin", 0) == 0 ? std::string("penguin chick")
                                                                                                                  : std::string(kMarchSpec[k].name);
            all.push_back({dup ? nm + " (" + dir.substr(0, dir.find('/')) + ")" : nm, k});
        }
        // THE FIELD'S BIRDS AS THE FIELD WEARS THEM (Birds::deckPerched): the songbirds (0-3) on one entry (kDeckFamilies),
        // the rest each on their own; their life folders off the list
        for (int s = 0; s < kBirdSpecies; ++s) {
            if (birds_.deckPerched(s) <= 0) continue;
            if (s >= 5 && s <= 8) continue;   // (the parrots -- the macaws and the cockatoo: off the deck, user 2026-11-19)
            if (s >= 4) all.push_back({Birds::deckName(s), -1000 - s});   // (the owl too: user 2026-11-18, "bring me back the original owl" -- owl_hq hidden)
        }
        // THE WOODS FROG (user 2026-11-18: "add the frog to the asset editor"): the game's own -- Critters' hop, ribbet and
        // tongue out of life/frog.vox (one file of shapes, so no folder of strips for the scan above to find)
        {
            if (!critters_.deckFrogStrip(0).empty()) all.push_back({"frog", kDeckFrogKind});
        }
        static const char *kBirdDirs[] = {"blue_bird", "robin", "cardinal", "pink_bird", "toucan", "scarlet_macaw", "blue_macaw",
                                          "green_macaw", "cockatoo"};
        for (const char *b : kBirdDirs) taken.push_back(b);
        // (...AND THE ONES TAKEN OFF THE DECK BY NAME -- user 2026-11-18, "remove 60": penguin_baby, an old hand-made strip;
        //  grass_snake and gecko: the field's own stand for them, "snake" and "gecko". Off the list only; the files stay)
        static const char *kDeckHidden[] = {"penguin_baby", "grass_snake", "gecko", "tropical_life/coconut", "cod", "salmon",
                                            "crab_wm", "bass", "cod_hq", "salmon_hq", "trout_wm", "desert_mouse", "betta", "flamingo", "tropical_life/flamingo", "tropical_life/seagull", "owl_hq", "catfish", "flamingo_greater", "flamingo_lesser", "tropical_life/pelican", "pelican_hq"};   // (+ pelican_hq: "just remove the pelican from the asset editor", 2026-11-19 -- files kept)   // (flamingo_hq is the one kept -- its neck grown, 2026-11-18)   // (+ owl_hq: the original owl back; catfish: catfish_hq stands for it)   // (+ the old seagull: seagull_hq stands for it, 2026-11-18)   // (+ the old flamingos: flamingo_hq stands for them)   // (+ "remove 22": desert_mouse; "remove 7": betta)
        for (const char *h : kDeckHidden) taken.push_back(h);
        taken.push_back("tropical_life/crab");   // (user 2026-11-22: "remove 69 the crab from the asset list" -- the 4-frame
                                                 //  tropics crab; the game's own crab, 27, stays. A line, not the array:
                                                 //  blink can't grow a static in a running game)
        for (const std::string &f : deckAnimals_) {
            const std::string top = f.substr(0, f.find('/'));
            // (and the tropics' small fish one by one -- user 2026-11-18: "remove the independent small tropical fish.... leave
            //  the grouped one": the "tropical fish" school stands for them)
            if (f.rfind("tropical_life/tropical_fish", 0) == 0) continue;
            if (std::find(taken.begin(), taken.end(), top) == taken.end() && std::find(taken.begin(), taken.end(), f) == taken.end())
                all.push_back({f, -1});
        }
        // (the wood's rows taken off by name: the game's moose -- user 2026-11-18, "take the mooses color on 51 and apply those
        //  colors to the new moose on 52. then remove the 51 moose": moose_wm wears its coat now)
        static const char *kDeckHiddenRows[] = {"caribou", "-mouse", "horse", "red fox", "arctic fox", "walrus"};   // (walrus: walrus_hq, 2026-11-18)   // (horse: the "horses" family)   // (beaver: beaver_wm stands for it)   // (+ "remove 21 mouse", 2026-11-18)
        // (THE MOUSE BACK ON THE LIST -- user 2026-11-22: "replace the current mouse with the wildmesh rat ... update assets.bat
        //  as well": its row is the rat now, life/rat_wm; "-mouse" matches no row, the array kept its size for blink)
        for (const char *h : kDeckHiddenRows)
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].second >= 0 && all[i].first == h) {
                    all.erase(all.begin() + std::ptrdiff_t(i));
                    break;
                }
        // THE FAMILIES (kDeckFamilies): an entry of their own, their members' single entries off the list
        for (int g = 0; g < kDeckFamilyN; ++g) {
            bool any = false;
            for (const DeckFamilyMember &mb : kDeckFamilies[g].members) {
                if (!mb.name) continue;
                if (std::strncmp(mb.name, "bird:", 5) == 0) {
                    const int sp = std::atoi(mb.name + 5);
                    any = any || birds_.deckPerched(sp) > 0;
                    for (size_t i = 0; i < all.size(); ++i)   // (its own entry off -- the field's bird)
                        if (all[i].second == -1000 - sp) {
                            all.erase(all.begin() + std::ptrdiff_t(i));
                            break;
                        }
                } else if (std::strcmp(mb.name, "rabbit") == 0) {   // (the grown rabbit: the old folder's entry off)
                    any = any || !bunnies_.deckRabbitStrip(0).empty();
                    for (size_t i = 0; i < all.size(); ++i)
                        if (all[i].second == -1 && all[i].first == "bunny") {
                            all.erase(all.begin() + std::ptrdiff_t(i));
                            break;
                        }
                } else if (std::strncmp(mb.name, "file:", 5) == 0) {
                    any = any || hasStrip(root / fs::path(mb.name + 5)) || !subdirs(root / fs::path(mb.name + 5)).empty();
                    for (size_t i = 0; i < all.size(); ++i)   // (its folder's own entry off)
                        if (all[i].second == -1 && all[i].first == mb.name + 5) {
                            all.erase(all.begin() + std::ptrdiff_t(i));
                            break;
                        }
                } else {
                    const int k = deckMemberKind(bunnies_, mb.name);
                    if (k < 0) continue;
                    any = true;
                    for (size_t i = 0; i < all.size(); ++i)
                        if (all[i].second == k) {
                            all.erase(all.begin() + std::ptrdiff_t(i));
                            break;
                        }
                }
            }
            if (any) all.push_back({kDeckFamilies[g].label, -2 - g});
        }
        // (THE OLD BUNNIES OFF THE DECK -- user 2026-12-08: "remove the old bunnies from the platform": the hand-made folder
        //  "bunny" and the grown snow bunny's own entry; the WildMesh pair stands for them on the "bunny" slot)
        for (size_t i = 0; i < all.size();)
            if ((all[i].first == "bunny" && all[i].second == -1) ||
                (all[i].first == "snow bunny" && all[i].second >= 0))
                all.erase(all.begin() + std::ptrdiff_t(i));
            else
                ++i;
        // (the polar bears right after the bear -- user 2026-11-18)
        // (the songbirds first, 1-4 -- user 2026-11-20 -- then the cow, the bears, the rest by name)
        // (...THEN THE SMALL MAMMALS AND THE FISH, EACH TOGETHER -- user 2026-11-22: "put the rodents next to each other... next to
        //  each other in the line up like the song birds are.... the armadillo... skunk... squirrel... mouse... porcupine, racoon,
        //  fox, bunny, beaver... do the same thing for the fish": in that order, the chipmunk by the squirrel and the hare and
        //  snow bunny by the bunny; the fish after them -- each still its own entry)
        static const char *kGrouped[] = {"armadillo", "skunk", "squirrel", "chipmunk", "mouse", "porcupine", "raccoon", "red fox", "bunny",
                                         "hare", "snow bunny", "beaver",
                                         "cod and salmon", "bass_hq", "blue_gill", "catfish_hq", "koi_hq", "minnow", "reef/blue_tang",
                                         "reef/butterflyfish", "reef/clownfish", "reef/moorish_idol", "reef/red_snapper", "reef/royal_gramma",
                                         "shark"};
        const auto rank = [](const std::string &s) {
            if (s == "blue bird") return 0;
            if (s == "robin") return 1;
            if (s == "cardinal") return 2;
            if (s == "pink bird") return 3;
            if (s == "wren") return 4;   // (the fifth songbird, 2026-11-23)
            if (s == "cow and calf") return 5;
            if (s == "bear family") return 6;
            if (s == "polar bears") return 7;
            for (int g = 0; g < int(sizeof(kGrouped) / sizeof(kGrouped[0])); ++g)
                if (s == kGrouped[g]) return 8 + g;
            return 1000;
        };
        std::stable_sort(all.begin(), all.end(), [&](const auto &a, const auto &b) {
            return rank(a.first) != rank(b.first) ? rank(a.first) < rank(b.first) : a.first < b.first;
        });
        deckAnimals_.clear();
        deckKinds_.clear();
        for (const auto &a : all) deckAnimals_.push_back(a.first), deckKinds_.push_back(a.second);
        orderDeckAnimals();   // (A-Z, one entry a name -- user 2026-12-02)
        if (const char *e = std::getenv("V2_DECK_ANIMAL"))   // (a headless look at one: its name, or its path under life/)
            for (size_t i = 0; i < deckAnimals_.size(); ++i)
                if (deckAnimals_[i] == e) deckAnimal_ = int(i);
        std::printf("v2: asset editor -- %zu animals on the deck (, and . to step)\n", deckAnimals_.size());
        {   // (the whole lineup, in order, on one line -- "1 blue bird | 2 robin | ...")
            std::string line;
            for (size_t i = 0; i < deckAnimals_.size(); ++i) line += (i ? " | " : "") + std::to_string(i + 1) + " " + deckAnimals_[i];
            std::printf("v2: asset editor lineup: %s\n", line.c_str());
        }
        std::fflush(stdout);
    }
    if (!deckAnimals_.empty()) deckAnimal_ = ((deckAnimal_ % int(deckAnimals_.size())) + int(deckAnimals_.size())) % int(deckAnimals_.size());
    const double now = simMs_ * 0.001;
    if (deckAnimalShown_ != deckAnimal_ && !deckAnimals_.empty()) {
        // ...THE ONE BEFORE LET GO, this one loaded -- every clip
        world_.setFlyerInstance(kBunnySlot0, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
        for (const DeckClip &cl : deckClips_)
            if (cl.owned)
                for (const VrDeerFrame &fr : cl.fr)
                    if (fr.model >= 0) world_.releaseFlyerModel(fr.model);
        for (const DeckMember &mb : deckExtra_)
            for (const DeckClip &cl : mb.clips)
                if (cl.owned)
                    for (const VrDeerFrame &fr : cl.fr)
                        if (fr.model >= 0) world_.releaseFlyerModel(fr.model);
        deckClips_.clear();
        deckExtra_.clear();
        deckClip_ = 0;
        deckClipT0_ = now;
        deckCowH_ = deckCowL_ = 0.0f;
        deckAnimalShown_ = deckAnimal_;
        const std::string rel = deckAnimals_[size_t(deckAnimal_)];
        const int kind = size_t(deckAnimal_) < deckKinds_.size() ? deckKinds_[size_t(deckAnimal_)] : -1;
        const fs::path dir = root / fs::path(kind != -1 ? std::string("-") : rel);
        int frames = 0;
        // A LIFE FOLDER'S STRIPS: the folder's own, then each folder in it with one -- in the marchers' order, at its
        // clips.json rates (10 a second without). Loaded in ONE batch a switch (batchOn), ended without a wait (below)
        bool batchOn = false;
        double tLoad = 0.0;
        const auto folderClips = [&](const fs::path &fd, std::vector<DeckClip> &out) {
            const auto tf = std::chrono::steady_clock::now();
            std::string js;
            if (FILE *f = std::fopen((fd / "clips.json").string().c_str(), "rb")) {
                char buf[4096];
                for (size_t r; (r = std::fread(buf, 1, sizeof buf, f)) > 0;) js.append(buf, r);
                std::fclose(f);
            }
            // (THE INSECTS AT 24 A SECOND -- user 2026-11-18: "make sure the insects play at 24 fps": their strips have no
            //  clips.json, and 10 was the default)
            // (...AND THE USER'S SONGBIRDS -- "make sure the song birds are showing 24 fps": their rotate / flight strips too)
            // (...AND THE REEF'S SMALL FISH -- "make sure the small tropical fish play at 24 fps": reef/<fish>, by its folder's parent)
            static const char *kInsects[] = {"ant", "spider", "worm", "fly", "bee", "dragonfly", "firefly", "ladybug", "butterfly",
                                             "blue_bird", "robin", "cardinal", "pink_bird", "reef"};
            float dflt = 10.0f;
            for (const char *in : kInsects)
                if (fd.filename().string() == in || fd.parent_path().filename().string() == in) dflt = 24.0f;
            const auto fpsOf = [&](const std::string &clip) {
                const size_t at = js.find("\"" + clip + "\"");
                if (at == std::string::npos) return dflt;
                const size_t fp = js.find("\"fps\"", at), end = js.find('}', at);
                if (fp == std::string::npos || fp > end) return 10.0f;
                return std::clamp(float(std::atof(js.c_str() + js.find(':', fp) + 1)), 0.1f, 60.0f);
            };
            std::vector<std::pair<std::string, fs::path>> want;
            if (hasStrip(fd)) want.push_back({"frames", fd});
            for (const fs::path &sd : subdirs(fd))
                if (hasStrip(sd)) want.push_back({sd.filename().string(), sd});
            static const char *kOrder[] = {"idle", "walk", "run", "graze", "drink", "alert", "swim", "rotate", "flight", "frames"};
            const auto order = [](const std::string &n) {
                for (int i = 0; i < int(sizeof kOrder / sizeof kOrder[0]); ++i)
                    if (n == kOrder[i]) return i;
                return 100;
            };
            std::stable_sort(want.begin(), want.end(), [&](const auto &a, const auto &b) {
                return order(a.first) != order(b.first) ? order(a.first) < order(b.first) : a.first < b.first;
            });
            if (!want.empty() && !batchOn) world_.beginFlyerBatch(), batchOn = true;
            for (const auto &w : want) {
                DeckClip cl;
                cl.name = w.first;
                cl.fps = fpsOf(w.first);
                for (int i = 0; i < 256; ++i) {
                    char nm[16];
                    std::snprintf(nm, sizeof nm, "%02d.vox", i);
                    VoxModel v;
                    std::string err;
                    if (!voxLoad((w.second / nm).string(), &v, &err)) break;   // (the clip's end)
                    VrDeerFrame fr;
                    fr.model = world_.addFlyerModel(v, "deck animal", &fr.sx, &fr.sy, &fr.sz, false, World::kLifeMatch, false);
                    if (fr.model < 0) continue;
                    deckCowH_ = std::max(deckCowH_, float(fr.sy) * VOXEL_M);
                    deckCowL_ = std::max(deckCowL_, float(std::max(fr.sx, fr.sz)) * VOXEL_M);
                    cl.fr.push_back(fr);
                }
                // THE EAGLE'S STRIP IS TWO CLIPS (ai/eagles.h; user 2026-11-18: "the eagle doesnt seem to cycle its flying
                // animation smoothly"): 00-15 one wing beat, flown at 1.35 a second; 16-19 the glide's flex, swayed 16 17 00
                // 18 19 and back -- played as one 20-frame clip at 10 a second it lurched from the beat into the glide
                if (cl.name == "frames" && fd.filename().string() == "eagle" && cl.fr.size() >= 20) {
                    DeckClip flap, glide;
                    flap.name = "flap", flap.fps = 1.35f * 16.0f;
                    flap.fr.assign(cl.fr.begin(), cl.fr.begin() + 16);
                    glide.name = "glide", glide.fps = 2.3f;
                    for (const int k : {16, 17, 0, 18, 19, 18, 0, 17}) glide.fr.push_back(cl.fr[size_t(k)]);
                    frames += int(cl.fr.size());
                    out.push_back(std::move(flap));
                    out.push_back(std::move(glide));
                    continue;
                }
                frames += int(cl.fr.size());
                if (!cl.fr.empty()) out.push_back(std::move(cl));
            }
            tLoad += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tf).count();
        };
        // THE WOOD'S OWN: a kind's clips in the marchers' order, the frames it draws, its rates
        const auto woodClips = [&](int k, std::vector<DeckClip> &out) {
            static const int kWood[] = {kClipIdle, kClipWalk, kClipRun, kClipGraze, kClipDrink, kClipAlert, kClipClimb, kClipSwing};
            for (const int c : kWood) {
                // (the walk is the row's own strip, kept apart from the clips -- Bunnies::deckWalk)
                const bool walk = c == kClipWalk && bunnies_.deckClip(k, c).empty();
                const auto &src = walk ? bunnies_.deckWalk(k) : bunnies_.deckClip(k, c);
                if (src.empty()) continue;
                DeckClip cl;
                cl.name = Bunnies::deckClipName(c);
                cl.fps = std::clamp(walk ? bunnies_.deckWalkFps(k) : bunnies_.deckClipFps(k, c), 0.1f, 60.0f);
                cl.owned = false;
                for (size_t fi = 0; fi < src.size(); ++fi) {
                    const auto &f = src[fi];
                    if (f.model < 0) continue;
                    VrDeerFrame fr;
                    fr.model = f.model, fr.sx = f.sx, fr.sy = f.sy, fr.sz = f.sz;
                    fr.up += walk ? 0.0f : bunnies_.runLiftM(k, c, float(fi));   // (the mouse's bound, as the wood draws it)
                    deckCowH_ = std::max(deckCowH_, float(fr.sy) * VOXEL_M);
                    deckCowL_ = std::max(deckCowL_, float(std::max(fr.sx, fr.sz)) * VOXEL_M);
                    cl.fr.push_back(fr);
                }
                frames += int(cl.fr.size());
                if (!cl.fr.empty()) out.push_back(std::move(cl));
            }
            // ...AND THE IN-BETWEENS (Bunnies::deckTrans) between each clip and the next, round the list, played once each
            std::vector<DeckClip> withTr;
            const auto ci = [&](const std::string &nm) {
                for (int c = 0; c < kClipCount; ++c)
                    if (nm == Bunnies::deckClipName(c)) return c;
                return -1;
            };
            for (size_t i = 0; i < out.size(); ++i) {
                withTr.push_back(out[i]);
                const int a = ci(out[i].name), b = ci(out[(i + 1) % out.size()].name);
                if (a < 0 || b < 0 || a == b) continue;
                const auto &tr = bunnies_.deckTrans(k, a, b);
                if (tr.empty()) continue;
                DeckClip t;
                t.name = std::string("to ") + out[(i + 1) % out.size()].name;
                t.fps = Bunnies::kTransFps, t.owned = false, t.once = true;
                for (const auto &f : tr) {
                    VrDeerFrame fr;
                    fr.model = f.model, fr.sx = f.sx, fr.sy = f.sy, fr.sz = f.sz;
                    t.fr.push_back(fr);
                }
                withTr.push_back(std::move(t));
            }
            if (withTr.size() > out.size()) out.swap(withTr);
        };
        const auto birdClips = [&](int sp, std::vector<DeckClip> &out) {
            for (int part = 0; part < 2; ++part) {
                const int n = part == 0 ? birds_.deckPerched(sp) : birds_.deckAir(sp);
                DeckClip cl;
                cl.name = part == 0 ? "perched" : "flight";
                cl.fps = part == 0 ? 24.0f : 12.0f;
                cl.owned = false;
                cl.scale = birds_.deckScale(sp);
                for (int f = 0; f < n; ++f) {
                    VrDeerFrame fr;
                    fr.model = part == 0 ? birds_.deckPerchedModel(sp, f, &fr.sx, &fr.sy, &fr.sz) : birds_.deckAirModel(sp, f, &fr.sx, &fr.sy, &fr.sz);
                    if (fr.model < 0) continue;
                    deckCowH_ = std::max(deckCowH_, float(fr.sy) * VOXEL_M * cl.scale);
                    deckCowL_ = std::max(deckCowL_, float(std::max(fr.sx, fr.sz)) * VOXEL_M * cl.scale);
                    cl.fr.push_back(fr);
                }
                frames += int(cl.fr.size());
                if (!cl.fr.empty()) out.push_back(std::move(cl));
            }
        };
        const auto t0 = std::chrono::steady_clock::now();
        if (kind >= 0) {
            woodClips(kind, deckClips_);
        } else if (kind == kDeckFrogKind) {   // THE WOODS FROG -- Critters' own three cycles (before the birds: its id is lower)
            static const char *kFrogClip[3] = {"hop", "ribbet", "tongue"};
            for (int c = 0; c < 3; ++c) {
                DeckClip cl;
                cl.name = kFrogClip[c];
                cl.fps = kFrogFps;
                cl.owned = false;
                int fi = -1;
                for (const auto &f : critters_.deckFrogStrip(c)) {
                    ++fi;
                    if (f.model < 0) continue;
                    VrDeerFrame fr;
                    fr.model = f.model, fr.sx = f.sx, fr.sy = f.sy, fr.sz = f.sz;
                    // ITS HOP GOES UP (user 2026-11-22: "in asset.bat the life doesnt seem to be able to move up the y axis at
                    // all.. the frog should be able to jump in the air,,, not jump while staying still"): the wild frog's own
                    // rise, kFrogHopBake's oy, frame by frame -- as Critters::stepFrogs lifts it on a bank (the leap forward
                    // stays out: the deck keeps life in place but for the y axis)
                    if (c == 0) fr.up = float(kFrogHopBake[std::min(fi, kFrogHopFrames - 1)].oy) * VOXEL_M;
                    deckCowH_ = std::max(deckCowH_, float(fr.sy) * VOXEL_M);
                    deckCowL_ = std::max(deckCowL_, float(std::max(fr.sx, fr.sz)) * VOXEL_M);
                    cl.fr.push_back(fr);
                }
                frames += int(cl.fr.size());
                if (!cl.fr.empty()) deckClips_.push_back(std::move(cl));
            }
        } else if (kind <= -1000) {   // ONE OF THE FIELD'S BIRDS
            birdClips(-1000 - kind, deckClips_);
        } else if (kind <= -2) {   // A FAMILY: the first member in the middle, the rest round it
            bool first = true;
            for (const DeckFamilyMember &mb : kDeckFamilies[-2 - kind].members) {
                if (!mb.name) continue;
                std::vector<DeckClip> got;
                if (std::strncmp(mb.name, "bird:", 5) == 0) {
                    const int sp = std::atoi(mb.name + 5);
                    if (birds_.deckPerched(sp) > 0) birdClips(sp, got);
                } else if (std::strcmp(mb.name, "rabbit") == 0) {
                    // THE GROWN RABBIT (Bunnies::deckRabbitStrip): its hop at the strips' 24 fps, lifted as the wood's is
                    // (kBunnyHopBake's oy), then its three sittings at the wood's paces (Bunnies::put: 6.3 and 8.4 fps)
                    static const char *kRabbitClip[4] = {"hop", "sat up", "nibbling", "grooming"};
                    static const float kRabbitFps[4] = {kBunnyFps, 6.3f, 8.4f, 8.4f};
                    for (int c = 0; c < 4; ++c) {
                        DeckClip cl;
                        cl.name = kRabbitClip[c];
                        cl.fps = kRabbitFps[c];
                        cl.owned = false;
                        int fi = -1;
                        for (const auto &f : bunnies_.deckRabbitStrip(c)) {
                            ++fi;
                            if (f.model < 0) continue;
                            VrDeerFrame fr;
                            fr.model = f.model, fr.sx = f.sx, fr.sy = f.sy, fr.sz = f.sz;
                            if (c == 0) fr.up = float(kBunnyHopBake[std::min(fi, kBunnyJumpFrames - 1)].oy) * VOXEL_M;
                            deckCowH_ = std::max(deckCowH_, float(fr.sy) * VOXEL_M);
                            deckCowL_ = std::max(deckCowL_, float(std::max(fr.sx, fr.sz)) * VOXEL_M);
                            cl.fr.push_back(fr);
                        }
                        if (!cl.fr.empty()) got.push_back(std::move(cl));
                    }
                } else if (std::strncmp(mb.name, "file:", 5) == 0) {
                    folderClips(root / fs::path(mb.name + 5), got);
                } else {
                    const int k = deckMemberKind(bunnies_, mb.name);
                    if (k >= 0) woodClips(k, got);
                    // ...IN ANOTHER COAT: every frame's model swapped for its twin (a frame with none keeps the bay)
                    if (std::strncmp(mb.name, "coat:", 5) == 0) {
                        const char *w = std::strrchr(mb.name, ':');
                        const int which = w ? std::atoi(w + 1) : 0;
                        for (auto &cl : got)
                            for (auto &fr : cl.fr) {
                                const int t = bunnies_.deckCoat(fr.model, which);
                                if (t >= 0) fr.model = t;
                            }
                    }
                }
                if (got.empty()) continue;
                if (first) {
                    deckClips_ = std::move(got);
                    first = false;
                } else {
                    DeckMember m;
                    m.right = mb.right, m.toward = mb.toward, m.up = mb.up;
                    m.clips = std::move(got);
                    deckExtra_.push_back(std::move(m));
                    // THE WHOLE GROUP IN THE FRAME: its spread counts as the animal's length, so the cinema stands off
                    // for all of it (user 2026-11-18, the insects: "zoom me out more ... its sits too close to face")
                    deckCowL_ = std::max(deckCowL_, std::max(2.0f * std::fabs(mb.right) + 1.0f, std::fabs(mb.toward) + 1.0f));
                }
            }
        } else {
            folderClips(dir, deckClips_);
        }
        // THE SWITCH FROZE THE GAME (user 2026-11-18: "when switching life,,, the game freezes" -- twice): (1) every step ran
        // assignModelTables over every model and sent the whole material buffer again, for the wood's own species too,
        // which load nothing -- now only a folder's strips pay it; (2) endFlyerBatch DRAINS WITH A SYNC POINT, the frame
        // held until the GPU has compacted every new structure -- 14.8 s for the WildMesh crab's 148 frames. The lazy end
        // (the bridges' tiles') lets them draw uncompacted and the compactions land in World::update's own drain
        double tEnd = 0.0, tTables = 0.0;
        if (batchOn) {
            auto ts = std::chrono::steady_clock::now();
            world_.endFlyerBatchLazy();
            tEnd = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts).count();
            ts = std::chrono::steady_clock::now();
            world_.assignModelTables();
            world_.uploadMaterials();
            tTables = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts).count();
        }
        const double loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        // ...AND IT OPENS MOVING (user 2026-11-18: "remove the idle poses in the beginning. keep the animations rolling on
        // start of the slot"): the first clip that is not a rest -- the walk, as a rule -- and the idle comes round last
        for (size_t i = 0; i < deckClips_.size(); ++i)
            if (deckClips_[i].name != "idle" && deckClips_[i].name != "perched") {
                deckClip_ = int(i);
                break;
            }
        deckActors_.clear();   // (the roaming starts over -- see FREE ROAMING below)
        // A SWIMMER FLOATS: a swim clip, a fish's own folder, the reef's and the tropics' fish
        static const char *kFish[] = {"bass", "betta", "blue_gill", "catfish", "cod", "koi", "minnow", "salmon", "goldfish",
                                      "dolphin", "shark", "turtle"};
        deckFloat_ = kind < 0 && (rel.rfind("reef", 0) == 0 || rel.find("tropical_fish") != std::string::npos);
        for (const char *k : kFish) deckFloat_ = deckFloat_ || (kind < 0 && rel == k);
        for (const DeckClip &cl : deckClips_) deckFloat_ = deckFloat_ || cl.name == "swim";
        std::string names;
        for (const DeckClip &cl : deckClips_) names += (names.empty() ? "" : ", ") + cl.name + " " + std::to_string(cl.fr.size());
        std::printf("v2: asset editor -- animal %d/%zu %s%s: %d frames (%s), %.2f m tall, %.2f m long -- %.0f ms (files %.0f, end %.0f, "
                    "tables %.0f)\n",
                    deckAnimal_ + 1, deckAnimals_.size(), rel.c_str(), deckFloat_ ? " (floats)" : "", frames, names.c_str(),
                    double(deckCowH_), double(deckCowL_), loadMs, tLoad, tEnd, tTables);
        std::fflush(stdout);
    }
    for (int i = 0; i < kDeckKitSlots - 1; ++i)   // (no crown kit; the band's last slot is the room's cove)
        world_.setFlyerInstance(kDeckKitSlot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
    if (deckClips_.empty()) {
        world_.setFlyerInstance(kBunnySlot0, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
        world_.flushFlyerInstances();
        return;
    }
    // FREE ROAMING (user 2026-11-18: "can you let the life move through the platform.... just like how the life moves in
    // earth.bat on the terrain... let it move freely"): the shown animal and each of its family walk the floor on their own
    // -- to a spot within kRoamR of the middle, turned toward it at kRoamTurn (on the spot first when it is behind), on
    // the walk clip (else swim, run, flight) at a pace off its own length; there it stops for 2.5-6 s and plays its other
    // clips, each kDeckClipSec in whole loops, then picks the next spot. FACING IS THE ENGINE'S RULE: the nose at local -z
    // along the way it goes (Bunnies::poseOf, LakeLife::yawMat). A bird with only a flight clip rises as it goes.
    // Anything with one clip and no walk stays where it is, as before.
    static constexpr float kRoamR = 16.0f, kRoamTurn = 1.6f;
    const Vec3 c = World::stageCentre();
    const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw));
    const Vec3 camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
    const size_t nAct = 1 + std::min(deckExtra_.size(), size_t(kDeckKitSlots - 1));
    const float rdt = deckRoamT_ > 0.0 ? float(std::clamp(now - deckRoamT_, 0.0, 0.1)) : 0.0f;
    deckRoamT_ = now;
    static std::mt19937 rng(20261118u);
    const auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    const auto clipsOf = [&](size_t i) -> const std::vector<DeckClip> & { return i == 0 ? deckClips_ : deckExtra_[i - 1].clips; };
    const auto mover = [&](const std::vector<DeckClip> &cs) {
        for (const char *nm : {"walk", "swim", "run", "flight", "fly"})
            for (size_t k = 0; k < cs.size(); ++k)
                if (!cs[k].once && cs[k].name == nm && cs[k].fr.size() > 1) return int(k);
        return -1;
    };
    const auto rest = [&](const std::vector<DeckClip> &cs, int mv, int was) {   // (the next clip to stand in, round the list)
        for (size_t s = 1; s <= cs.size(); ++s) {
            const int k = int((size_t(std::max(0, was)) + s) % cs.size());
            if (k != mv && !cs[size_t(k)].once) return k;
        }
        return std::max(0, mv);
    };
    const auto spot = [&](DeckActor &a) {
        for (int t = 0; t < 12; ++t) {
            const float r = kRoamR * std::sqrt(rnd(0.0f, 1.0f)), ang = rnd(0.0f, 6.2831853f);
            a.tx = r * std::sin(ang), a.tz = r * std::cos(ang);
            if ((a.tx - a.x) * (a.tx - a.x) + (a.tz - a.z) * (a.tz - a.z) > 9.0f) break;
        }
    };
    (void)spot, (void)kRoamTurn;   // (the roaming's, unused while the life is kept in place)
    if (deckActors_.size() != nAct) {
        deckActors_.assign(nAct, DeckActor{});
        for (size_t i = 0; i < nAct; ++i) {
            DeckActor &a = deckActors_[i];
            if (i > 0) {
                const Vec3 o = camRight * deckExtra_[i - 1].right + camToward * deckExtra_[i - 1].toward;
                a.x = o.x, a.z = o.z;
            }
            a.th = std::atan2(camRight.x, camRight.z);   // (it opens side-on, as it always did)
            const int mv = mover(clipsOf(i));
            a.moving = mv >= 0;
            a.clip = mv >= 0 ? mv : std::clamp(deckClip_, 0, int(clipsOf(i).size()) - 1);
            a.clipT0 = now;
            a.waitUntil = now + double(rnd(4.0f, 7.0f));   // (it opens on its walk, in place)
        }
    }
    for (size_t i = 0; i < nAct; ++i) {
        const std::vector<DeckClip> &cs = clipsOf(i);
        DeckActor &a = deckActors_[i];
        const int mv = mover(cs);
        a.clip = std::clamp(a.clip, 0, int(cs.size()) - 1);
        if (mv < 0) {
            a.moving = false;
            const DeckClip &k = cs[size_t(a.clip)];
            const double loop = double(k.fr.size()) / double(k.fps);
            const double len = k.once ? loop : std::max(1.0, std::ceil(kDeckClipSec / std::max(1e-3, loop))) * loop;
            if (now - a.clipT0 >= len || now < a.clipT0) a.clip = (a.clip + 1) % int(cs.size()), a.clipT0 = now;
        } else if (a.moving) {
            // KEPT IN PLACE (user 2026-11-18, after the roaming went in: "actually keep all the life forms in place.. dont
            // let them move out of position. the only exception is the y axis"): the walk plays where it stands, facing as
            // it opened, for its turn (waitUntil), then it stands and plays its others -- no step across the floor and no
            // turn; only a flier still goes up while it flies (lift, below). (The roaming's spot and turn, kept unused:
            // spot, kRoamTurn, tx/tz)
            if (a.clip != mv) a.clip = mv, a.clipT0 = now;
            if (now >= a.waitUntil) {
                a.moving = false;
                a.waitUntil = now + double(rnd(2.5f, 6.0f));
                a.clip = rest(cs, mv, mv);
                a.clipT0 = now;
            }
        } else {
            const DeckClip &k = cs[size_t(a.clip)];
            const double loop = double(k.fr.size()) / double(k.fps);
            const double len = std::max(1.0, std::ceil(kDeckClipSec / std::max(1e-3, loop))) * loop;
            if (now - a.clipT0 >= len || now < a.clipT0) a.clip = rest(cs, mv, a.clip), a.clipT0 = now;
            if (now >= a.waitUntil) {
                a.moving = true;
                a.waitUntil = now + double(rnd(4.0f, 7.0f));   // (its walk's turn, in place)
                a.clip = mv, a.clipT0 = now;
            }
        }
        // (a flier with no feet goes up as it goes, and comes down to stand)
        const bool flies = a.moving && mv >= 0 && cs[size_t(mv)].name == "flight";
        a.lift += std::clamp((flies ? 1.5f : 0.0f) - a.lift, -1.2f * rdt, 1.2f * rdt);
        const DeckClip &k = cs[size_t(a.clip)];
        const VrDeerFrame &e = k.fr[size_t(int64_t(std::max(0.0, now - a.clipT0) * double(k.fps)) % int64_t(k.fr.size()))];
        const Vec3 h(std::sin(a.th), 0.0f, std::cos(a.th));
        float m[9];
        vrYaw(std::atan2(-h.x, -h.z), m);
        for (float &q : m) q *= k.scale;   // (the field's birds: their own voxel -- Birds::deckScale)
        const Vec3 at(c.x + a.x, c.y, c.z + a.z);
        const Vec3 ef = vrMul(m, Vec3(0.5f * float(e.sx) * VOXEL_M, 0.0f, 0.5f * float(e.sz) * VOXEL_M));
        const float up = (deckFloat_ ? kDeckFloatM : 0.012f) + (i > 0 ? deckExtra_[i - 1].up : 0.0f) + a.lift + e.up;   // (+ the frame's own rise)
        const float ea[3] = {at.x, at.y + up, at.z};
        world_.setFlyerInstance(i == 0 ? kBunnySlot0 : kDeckKitSlot0 + int(i) - 1, e.model, m, at.x - ef.x, at.y + up - ef.y,
                                at.z - ef.z, nullptr, true, nullptr, ea);
        if (i == 0) deckClip_ = a.clip, deckClipT0_ = a.clipT0;   // (the label's)
    }
    // ITS VOICE (user 2026-11-18: "can you also add all the life sounds to the asset editor"): its own call a moment after
    // it comes up, and again every 6-10 s while it is shown -- from where it stands (deckVoiceFor, LifeSound::deckCall)
    {
        static double callAt = 0.0;
        static int callFor = -1;
        if (callFor != deckAnimal_) {
            // (the one before falls silent first -- user 2026-11-19: "sounds should stop when I switch to a new animal")
            if (callFor >= 0) lifeVoices_.hushAll();
            callFor = deckAnimal_, callAt = now + 0.8;
        }
        if (now >= callAt && !deckAnimals_.empty()) {
            callAt = now + 6.0 + 4.0 * std::fmod(now * 7.31, 1.0);
            // A FAMILY CALLS WITH EVERY VOICE IN IT, IN TURN (user 2026-11-21: "in asset.bat... also include the cub sounds"):
            // the label alone ("bear family") gave only the bear's -- its members' distinct voices now take turns (bear,
            // cub, bear, cub...; the chicken, the rooster and the chicks)
            const std::string &lbl = deckAnimals_[size_t(deckAnimal_)];
            const char *voice = deckVoiceFor(lbl);
            {
                static int turn = 0;
                std::vector<const char *> voices;
                for (const DeckFamily &fam : kDeckFamilies) {
                    if (lbl != fam.label) continue;
                    for (const DeckFamilyMember &mem : fam.members) {
                        if (!mem.name) break;
                        const char *v = deckVoiceFor(mem.name);
                        if (v && std::find_if(voices.begin(), voices.end(), [&](const char *q) { return std::strcmp(q, v) == 0; }) ==
                                     voices.end())
                            voices.push_back(v);
                    }
                }
                if (voices.size() > 1) voice = voices[size_t(turn++) % voices.size()];
            }
            // (A SNAKE'S HISS WAITS FOR ITS TONGUE -- user 2026-11-21: "the snake should play the hissing sound as the tongue
            //  comes out": the call is held until the shown frame is the flick's first, reptilegen snTongueOut step 1 -- the
            //  cottonmouth's two later)
            if (voice && std::strcmp(voice, "cobra") == 0 && !deckActors_.empty() &&
                (int(int64_t(std::max(0.0, now - deckActors_[0].clipT0) * double(clipsOf(0)[size_t(deckActors_[0].clip)].fps)) %
                     int64_t(std::max<size_t>(1, clipsOf(0)[size_t(deckActors_[0].clip)].fr.size()))) +
                 (lbl.find("cottonmouth") != std::string::npos ? 2 : 0)) % 6 != 1)
                callAt = now, voice = nullptr;
            if (voice) {
                lifeVoices_.setListener(pos_, forward());
                const bool said = lifeVoices_.deckCall(voice, c + Vec3(0.0f, 1.0f, 0.0f), gDeckCallSaid, sizeof gDeckCallSaid);
                gDeckCallAt = said ? now : -1.0;   // (the caption -- app_gui.cpp, under the animal's name)
                std::printf("v2: asset editor -- %s calls (%s)%s\n", deckAnimals_[size_t(deckAnimal_)].c_str(), voice,
                            said ? "" : " -- no take loaded");
                std::fflush(stdout);
            }
        }
    }
    // THE CINEMA ON THE MAIN ANIMAL (user 2026-11-18: "have the cinema camera following the main adult life form"): the
    // shown animal -- a family's first member, the adult -- whatever was clicked, and again after every switch
    if (cinema_ && cineSlot_ != kBunnySlot0 && cinemaFollow(kBunnySlot0)) cineSteered_ = true;
    // THE SKUNK'S SPRAY, HERE TOO (user 2026-11-21: "play the skunks spray animation in asset.bat"): the wood's spray
    // (Bunnies::stepSkunk -> gasEvents -> gas_) never ran here -- the deck is no sim, and the staged frame skips the gas.
    // Now while the shown skunk plays its alert (the warning), each loop's last third lets the spray go from its rump at
    // you, as the wood's does at the end of its warning (28 puffs, full power); the gas is moved and drawn here.
    if (!deckAnimals_.empty() && !deckActors_.empty() && deckAnimals_[size_t(deckAnimal_)].find("skunk") != std::string::npos) {
        static double sprayedLoop = -1.0;   // (the alert loop it sprayed in: once a loop)
        const DeckActor &a = deckActors_[0];
        const DeckClip &k = clipsOf(0)[size_t(std::clamp(a.clip, 0, int(clipsOf(0).size()) - 1))];
        const int64_t nfr = int64_t(std::max<size_t>(1, k.fr.size()));
        const int64_t step = int64_t(std::max(0.0, now - a.clipT0) * double(k.fps));
        const double loop = a.clipT0 + double(step / nfr);
        if (k.name == "alert" && (step % nfr) * 3 >= nfr * 2 && loop != sprayedLoop) {
            sprayedLoop = loop;
            const VrDeerFrame &e = k.fr[size_t(step % nfr)];
            const Vec3 h(std::sin(a.th), 0.0f, std::cos(a.th));   // (the way it faces: the rump is behind)
            const float len = float(std::max(e.sx, e.sz)) * VOXEL_M * k.scale;
            const Vec3 rump = c + Vec3(a.x, 0.0f, a.z) - h * (0.45f * len) + Vec3(0.0f, 0.3f * float(e.sy) * VOXEL_M * k.scale, 0.0f);
            gas_.emit(rump, pos_.x - rump.x, pos_.z - rump.z, 28, 1.0f, simMs_);
            std::printf("v2: asset editor -- the skunk sprays\n");
            std::fflush(stdout);
        }
    }
    gas_.update(simMs_);
    gas_.publish(world_, simMs_);
    world_.flushFlyerInstances();
    return;
#if 0   // (THE OLD STATIONARY SHOW -- every clip in place, side-on: kept for reference, not compiled)
    // THE CLIP NOW: kDeckClipSec at least, in whole loops of it, then the next (round the list)
    deckClip_ = std::clamp(deckClip_, 0, int(deckClips_.size()) - 1);
    {
        const DeckClip &cl = deckClips_[size_t(deckClip_)];
        const double loop = double(cl.fr.size()) / double(cl.fps);
        const double len = cl.once ? loop : std::max(1.0, std::ceil(kDeckClipSec / std::max(1e-3, loop))) * loop;
        if (now - deckClipT0_ >= len || now < deckClipT0_) {
            deckClip_ = (deckClip_ + 1) % int(deckClips_.size());
            deckClipT0_ = now;
        }
    }
    const DeckClip &cl = deckClips_[size_t(deckClip_)];
    const VrDeerFrame &d = cl.fr[size_t(int64_t((now - deckClipT0_) * double(cl.fps)) % int64_t(cl.fr.size()))];
    const Vec3 c = World::stageCentre();
    // SIDE-ON TO THE CAMERA: the nose (local -z) along the camera's right, so the whole body is seen at the zoom it opens on
    const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw));
    float m[9];
    vrYaw(std::atan2(-camRight.x, -camRight.z), m);
    float m0[9];
    std::copy(m, m + 9, m0);
    for (float &v : m) v *= cl.scale;   // (the field's birds: their own voxel -- Birds::deckScale)
    const Vec3 foot = vrMul(m, Vec3(0.5f * float(d.sx) * VOXEL_M, 0.0f, 0.5f * float(d.sz) * VOXEL_M));
    const float lift = deckFloat_ ? kDeckFloatM : 0.012f;
    const float anchor[3] = {c.x, c.y + lift, c.z};
    world_.setFlyerInstance(kBunnySlot0, d.model, m, c.x - foot.x, c.y + lift - foot.y, c.z - foot.z, nullptr, true, nullptr,
                            anchor);
    // ...AND THE FAMILY ROUND IT (kDeckFamilies): each the clip of the same name (else its first), on the same clock, in the
    // kit's slots (none used here -- the crown kit is the trees')
    const Vec3 camToward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
    for (size_t i = 0; i < deckExtra_.size() && int(i) < kDeckKitSlots - 1; ++i) {
        const DeckMember &mb = deckExtra_[i];
        const DeckClip *mc = &mb.clips.front();
        for (const DeckClip &x : mb.clips)
            if (x.name == cl.name) mc = &x;
        const VrDeerFrame &e = mc->fr[size_t(int64_t((now - deckClipT0_) * double(mc->fps)) % int64_t(mc->fr.size()))];
        const Vec3 at = c + camRight * mb.right + camToward * mb.toward;
        float me[9];
        for (int q = 0; q < 9; ++q) me[q] = m0[q] * mc->scale;
        const Vec3 ef = vrMul(me, Vec3(0.5f * float(e.sx) * VOXEL_M, 0.0f, 0.5f * float(e.sz) * VOXEL_M));
        const float up = lift + mb.up;   // (a family of swimmers floats whole -- the cod and salmon; each member its own depth)
        const float ea[3] = {at.x, at.y + up, at.z};
        world_.setFlyerInstance(kDeckKitSlot0 + int(i), e.model, me, at.x - ef.x, at.y + up - ef.y, at.z - ef.z, nullptr, true,
                                nullptr, ea);
    }
    world_.flushFlyerInstances();
#endif
}

// ===========================================================================================================================
// APPLE.BAT'S END CARD (--deck-apple; user 2026-11-21: "create me a apple.bat that showcases the apple spinning in a white
// room... make it look similar to the loading screen... I just want it to use our engine... make a cool animation for it for
// the ending of our trailer"). In the asset editor's white cove: the loading screen's "voxelbit" (engine/assets/loading/
// title.png, read cell by cell into game/assets/decoration/voxelbit_logo.txt) stood up in 3D voxels, two voxels a cell and
// three cells thick. The take, from white: the letters drop in one by one, left to right, squash on landing and puff white
// dust; then the game's own apple (apple.vox) falls in as THE DOT OF THE i, bounces on the stem, the word hops in a ripple
// out from it, and the apple spins up and slows to the loading screen's turn, hovering. It holds, goes to white, and runs
// again (kAppleLoopS, V2_APPLE_LOOP=s) -- so any take of it can be recorded.
// ===========================================================================================================================
namespace {
constexpr float kAppleCellM = 0.2f;        // one cell of the logo (a 20 px square of title.png): two voxels
constexpr float kAppleCamDistM = 26.0f, kAppleCamRise = 0.06f;   // the camera: this far off the word's middle, this much above (m a m)
// JUST THE APPLE (user 2026-11-21: "remove the voxelbit wording... just have the apple spinning"): the word off; the apple
// alone on the floor in the middle of the room, as on the loading screen -- kAppleSoloWideM across, turning kAppleSoloTurn
// a second (the loading screen's: once in 4 s), the camera kAppleSoloDistM off, a little above
constexpr bool kAppleWord = false;
constexpr float kAppleSoloWideM = 0.6f, kAppleSoloTurn = 0.25f, kAppleSoloDistM = 9.5f, kAppleSoloRise = 0.28f;
// ...ITS CINEMATIC TAKE (user 2026-11-21: "can you add some kind of cinematic animation to it?"): the apple lands at
// kAppleSoloLand from kAppleSoloDropM up (bounce kAppleSoloE), whips round at kAppleSoloWhip turns a second, hovers
// kAppleSoloLiftM up; the camera starts kAppleSoloCam0Dist off, kAppleSoloCam0Rise up and kAppleSoloCam0Az round, and
// eases out to the framing above over kAppleSoloCamS
constexpr float kAppleSoloLand = 2.2f, kAppleSoloDropM = 7.0f, kAppleSoloE = 0.36f, kAppleSoloWhip = 2.2f, kAppleSoloLiftM = 0.14f;
constexpr float kAppleSoloCam0Dist = 3.4f, kAppleSoloCam0Rise = 0.04f, kAppleSoloCam0Az = -0.95f, kAppleSoloCamS = 0.0f;   // (0: held at the framing)
constexpr float kAppleSoloBite1 = 4.2f, kAppleSoloBite2 = 5.4f;   // apple.vox's two bitten frames, s into the take
constexpr float kAppleSoloLeafS = 1.2f;    // ...and its leaf's fall off it, the whole glide (from the second bite)
// THE FLOAT AWAY (user 2026-11-22, the loading screen: "when the apple is done with its animations.... instead of resetting
// and teleporting back to the top... make the apple and the leaf float up to the top"): from kAppleSoloRiseAt both rise
// out of the top of the frame -- gently at first, ever faster (kAppleSoloRiseA m/s^2), the apple stretching a little up
// its path, the leaf kAppleSoloLeafLag behind it, fluttering; the take's next loop then drops a whole apple in again
// (7.9, a second later -- user 2026-11-22: "let the apple spin for another second before getting beamed up"; was 6.9)
constexpr float kAppleSoloRiseAt = 7.9f, kAppleSoloRiseA = 4.0f, kAppleSoloLeafLag = 0.12f;
constexpr int kAppleDepth = 3;             // the letters' thickness, cells
constexpr float kAppleLoopS = 12.0f;       // the whole take, then again
constexpr float kAppleG = 30.0f;           // the drop's gravity, m/s^2 (snappier than the world's: a title, not a rock)
constexpr float kAppleFirstLand = 0.75f;   // the v lands...
constexpr float kAppleLetterGap = 0.16f;   // ...and each letter after it this much later
constexpr float kAppleLetterDropM = 9.0f, kAppleAppleDropM = 13.0f;
constexpr float kAppleLetterE = 0.28f, kAppleAppleE = 0.40f;   // their bounce (restitution)
constexpr float kAppleAfterWord = 0.55f;   // the apple lands this long after the t
constexpr float kAppleFlashS = 0.7f;       // from white at the start, to white at the end
constexpr float kAppleFlashGain = 40.0f;   // (the exposure times this at full white)
constexpr float kAppleDotGapM = 0.12f;     // the apple's foot over the i's stem
constexpr float kAppleSpin0 = 2.6f, kAppleSpinEnd = 0.28f, kAppleSpinK = 1.5f;   // turns a second: the whip, the loading screen's, the decay

// HOW HIGH OVER ITS REST a thing dropped from `h` to land at `tLand` is at `t`, bouncing at `e` until it is still; far above
// (hidden in the sky) before it starts. *since: since its first touch (< 0 before); *touch: since its last one
float appleDropY(float t, float tLand, float h, float e, float *since, float *touch) {
    const float tf = std::sqrt(2.0f * h / kAppleG);
    *since = *touch = -1.0f;
    if (t < tLand - tf) return h + 20.0f;   // (over the frame)
    if (t < tLand) {
        const float u = t - (tLand - tf);
        return h - 0.5f * kAppleG * u * u;
    }
    *since = t - tLand;
    float v = kAppleG * tf * e, at = tLand;
    while (v > 0.3f) {
        const float T = 2.0f * v / kAppleG;
        if (t < at + T) {
            const float u = t - at;
            *touch = u;
            return v * u - 0.5f * kAppleG * u * u;
        }
        at += T, v *= e;
    }
    *touch = t - at;
    return 0.0f;
}
// THE SQUASH of a landing (a cartoon's squash and stretch): *sy the height's scale, *sxz the width's; stretched falling
void appleSquash(float since, float touch, float *sy, float *sxz) {
    float a = 0.0f;
    if (since < 0.0f) a = -0.07f;   // (falling: stretched)
    else if (touch >= 0.0f) a = 0.24f * std::exp(-2.2f * since) * std::exp(-9.0f * touch) * std::cos(20.0f * touch);
    *sy = 1.0f - a, *sxz = 1.0f + 0.5f * a;
}
// ANOTHER FRUIT IN THE APPLE'S PLACE (user 2026-12-02, the mango icon: "use the apple bouncing scene... do 1" + "also give me
// a full bouncing take with the mango"): V2_APPLE_VOX=<a .vox> -- that model drops, bounces, squashes and spins exactly as
// the apple does, at the apple's own voxel size (so the two read alike side by side), but with no bites, no crumbs and no
// leaf (those are apple.vox's own frames). Unset (apple.bat, the loading screen, the Discord gif): the apple, as ever
const char *appleVoxOverride() {
    static const char *p = [] { const char *e = std::getenv("V2_APPLE_VOX"); return e && *e ? e : nullptr; }();
    return p;
}
// ...AND ITS SIZE (user 2026-12-16, the website's developers page: "create a new clip of the crafting bench. coming from the
// cieling and bouncing on the ground like the apple does"): V2_APPLE_SCALE=<factor> scales that model's voxels (the bench
// is 21 voxels long -- at the apple's voxel size it filled the page from the tagline to the buttons). Only with V2_APPLE_VOX;
// unset = 1, as ever
float appleVoxScale() {
    static const float s = [] { const char *e = std::getenv("V2_APPLE_SCALE"); const float v = e && *e ? float(std::atof(e)) : 1.0f;
                                return v > 0.01f && v < 100.0f ? v : 1.0f; }();
    return s;
}
bool sAppleIsOther = false;
int gAppleWithModel = -1;   // (V2_APPLE_WITH's piece -- see A SECOND PIECE THAT FALLS ON ITS OWN)
Vec3 gAppleWithOff(0.0f, 0.0f, 0.0f), gAppleWithMid(0.0f, 0.0f, 0.0f);
float gAppleWithHalfH = 0.0f;   // (half its height, m -- it tips about its middle)     // (the override loaded: buildDeckApple)
float sAppleRefWideVox = 0.0f;  // (the apple's own width, voxels -- the other fruit's scale)
// ...THEN ANOTHER FRUIT AFTER THE APPLE (user 2026-12-06, the trailer's end: "make the apple animation at the end float upwards
// and exit the screen, then have the mango fall into the screen and start spinning"): V2_APPLE_THEN=<a .vox> -- the apple's
// whole take as ever (the drop, the bites, the leaf), then the loading screen's float away (kAppleSoloRiseAt) out of the top of
// the frame, the leaf after it; kThenLandAfter s after the rise starts, that model drops in where the apple stood -- the apple's
// own drop, squash, dust and whip of a spin, at the apple's voxel size, turning on its body's middle -- and turns there till
// the white. kThenSwitchAfter: when the apple (well out of the frame by then) is swapped for it. Record with a V2_APPLE_LOOP
// long enough for it (the trailer's: 15). Unset (apple.bat, the loading screen, the Discord gif, icon.bat): as ever
const char *appleThenVox() {
    static const char *p = [] { const char *e = std::getenv("V2_APPLE_THEN"); return e && *e ? e : nullptr; }();
    return p;
}
int sThenModel = -1, sThenSx = 0, sThenSy = 0, sThenSz = 0;
float sThenBodyMid[2] = {0.0f, 0.0f};   // (its body's middle, voxels -- voxBodyMid)
// (2.3, half a second later -- user 2026-12-06: "have the mango drop in .5 seconds later"; was 1.8. Then 2.8, then 3.3: the same ask twice more)
constexpr float kThenLandAfter = 3.3f, kThenSwitchAfter = 1.5f;
// THE MIDDLE OF A .VOX'S BODY (its .vox x, y -- the flyer's x, z): the box of its widest layers, each with at least 60% of the
// fullest one's voxels -- so a leaf or a stem sticking out to one side does not pull the turn's axis off. `fallback` if unread
void voxBodyMid(const char *path, float fallbackX, float fallbackZ, float out[2]) {
    out[0] = fallbackX, out[1] = fallbackZ;
    VoxModel bv;
    std::string berr;
    if (!path || !voxLoad(path, &bv, &berr) || bv.sx <= 0 || bv.sy <= 0 || bv.sz <= 0) return;
    std::vector<int> per(size_t(bv.sz), 0);
    for (int z = 0; z < bv.sz; ++z)
        for (int yy = 0; yy < bv.sy; ++yy)
            for (int x = 0; x < bv.sx; ++x)
                per[size_t(z)] += bv.m[size_t(x) + size_t(yy) * size_t(bv.sx) + size_t(z) * size_t(bv.sx) * size_t(bv.sy)] != 0;
    const int most = *std::max_element(per.begin(), per.end());
    int x0 = bv.sx, x1 = -1, y0 = bv.sy, y1 = -1;
    for (int z = 0; z < bv.sz; ++z) {
        if (most <= 0 || float(per[size_t(z)]) < 0.6f * float(most)) continue;
        for (int yy = 0; yy < bv.sy; ++yy)
            for (int x = 0; x < bv.sx; ++x)
                if (bv.m[size_t(x) + size_t(yy) * size_t(bv.sx) + size_t(z) * size_t(bv.sx) * size_t(bv.sy)])
                    x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, yy), y1 = std::max(y1, yy);
    }
    if (x1 >= x0 && y1 >= y0) out[0] = 0.5f * float(x0 + x1 + 1), out[1] = 0.5f * float(y0 + y1 + 1);
}
// ICON.BAT'S ROOM (user 2026-12-02: "stop the animation. I want to be able to drag the screen with left click and holding"
// + "remove the voxelbit.net text"): V2_ICON_ROOM=1, set by .bat files\icon.bat only -- the take held still at
// kIconHoldAt (V2_APPLE_AT still wins), the camera dragged round the model with the left button (the room's own drag,
// mouseBody, taken into the take's camera), no "voxelbit.net" under it (app_gui). apple.bat and the loading take: as ever
bool iconRoom() {
    static const bool on = std::getenv("V2_ICON_ROOM") != nullptr;
    return on;
}
constexpr float kIconHoldAt = 8.85f;   // (settled, turned three quarters -- the mango's leaf on the right)
// (...THE WHEEL ZOOMS IT, SHIFT + THE WHEEL STEPS THE TAKE -- user 2026-12-02: "let me use the scroll wheel to zoom in and
//  out of it. also let me do shift + scroll wheel to cycle through the apples animation": sIconZoom scales the camera's
//  distance (in 12% a notch up, out down), sIconScrubS moves the held moment kIconStepS a notch, round the loop -- iconRoomWheel)
float sIconZoom = 1.0f, sIconScrubS = 0.0f;
constexpr float kIconZoomStep = 1.12f, kIconZoomMin = 0.25f, kIconZoomMax = 4.0f, kIconStepS = 0.1f;
// (the left drag's turn and tilt round the take's framing, radians -- the camera block; and the moment held, seconds --
//  what "save view" writes)
float sIconAz = 0.0f, sIconEl = 0.0f, sIconHeldS = kIconHoldAt;
// ICON.BAT'S SAVED VIEW (user 2026-12-02: "can you capture my current screen capture the settings so we can resuse the
// settings and angles"): V2_ICON_VIEW=<file> (icon.bat: source\wip\icon\icon-view.txt) -- the card's "save view" writes
// the camera's turn, tilt and zoom, the moment held, the time of day, the sun's direction and the apple's turn into it
// (iconViewSave); every launch reads it back (iconViewLoad) -- the headless shots too, with the same file
const char *iconViewPath() {
    static const char *p = [] { const char *e = std::getenv("V2_ICON_VIEW"); return e && *e ? e : nullptr; }();
    return p;
}
float sIconViewTday = -1.0f, sIconViewSunDir = -1e9f;   // (read from the file, put on the clock by publishDeckApple once)
}   // namespace

// ICON.BAT'S "APPLE TURN" SLIDER (user 2026-12-02: "give me another slider for rotating the apple on the scene, not the
// camera"): degrees added to the model's own turn -- the camera stays where it is (ui/app_gui.cpp drawVrLPanel)
float gIconAppleTurnDeg = 0.0f;
// (platform/app_input.cpp's room wheel: false = not icon.bat's room, the wheel is the room's own as ever)
bool iconRoomWheel(float notch, bool shift) {
    if (!iconRoom()) return false;
    if (notch == 0.0f) return true;
    if (shift) sIconScrubS += notch > 0.0f ? kIconStepS : -kIconStepS;
    else sIconZoom = std::clamp(notch > 0.0f ? sIconZoom / kIconZoomStep : sIconZoom * kIconZoomStep, kIconZoomMin, kIconZoomMax);
    return true;
}
// (once a run: the saved view into the statics above -- the clock's part waits in sIconViewTday / sIconViewSunDir)
static void iconViewLoad() {
    static bool done = false;
    if (done) return;
    done = true;
    const char *path = iconViewPath();
    FILE *f = path ? std::fopen(path, "r") : nullptr;
    if (!f) return;
    char key[64];
    double v = 0.0;
    float at = -1.0f;
    constexpr float kRad = 3.14159265f / 180.0f;
    while (std::fscanf(f, " %63s", key) == 1) {
        if (key[0] == '#') {   // (a comment: the rest of the line)
            int c;
            while ((c = std::fgetc(f)) != EOF && c != '\n') {}
            continue;
        }
        if (std::fscanf(f, " %lf", &v) != 1) break;
        const std::string k = key;
        if (k == "camera_turn_deg") sIconAz = float(v) * kRad;
        else if (k == "camera_tilt_deg") sIconEl = float(v) * kRad;
        else if (k == "zoom") sIconZoom = std::clamp(float(v), kIconZoomMin, kIconZoomMax);
        else if (k == "moment_s") at = float(v);
        else if (k == "time_of_day_h") sIconViewTday = std::clamp(float(v) / 24.0f, 0.0f, 0.99999f);
        else if (k == "sun_direction_deg") sIconViewSunDir = float(v);
        else if (k == "apple_turn_deg") gIconAppleTurnDeg = std::clamp(float(v), -180.0f, 180.0f);
    }
    std::fclose(f);
    if (at >= 0.0f) sIconScrubS = at - kIconHoldAt;
    std::printf("icon: the saved view read -- %s\n", path);
    std::fflush(stdout);
}
// (ui/app_gui.cpp's "save view" button: true when written)
bool iconViewSave(float tday, float sunDirDeg) {
    const char *path = iconViewPath();
    if (!path) return false;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    FILE *f = std::fopen(path, "w");
    if (!f) return false;
    constexpr float kDeg = 180.0f / 3.14159265f;
    std::fprintf(f, "# icon.bat's view -- written by the card's \"save view\"; read at every icon.bat launch\n");
    std::fprintf(f, "camera_turn_deg %.3f\ncamera_tilt_deg %.3f\nzoom %.4f\nmoment_s %.3f\n", double(sIconAz * kDeg),
                 double(sIconEl * kDeg), double(sIconZoom), double(sIconHeldS));
    std::fprintf(f, "time_of_day_h %.4f\nsun_direction_deg %.3f\napple_turn_deg %.3f\n", double(tday * 24.0f), double(sunDirDeg),
                 double(gIconAppleTurnDeg));
    std::fclose(f);
    std::printf("icon: the view saved -- %s\n", path);
    std::fflush(stdout);
    return true;
}

void ForestApp::buildDeckApple() {
    appleTried_ = true;
    appleLetters_.clear();
    if (!kAppleWord) {   // (just the apple -- no letters)
        world_.beginFlyerBatch();
        const VoxModel &ref = uservox::get(uservox::kApple);
        sAppleRefWideVox = float(std::max(ref.sx, ref.sy));   // (.vox x, y across; z up)
        VoxModel other;
        std::string err;
        const char *ov = appleVoxOverride();
        sAppleIsOther = ov && voxLoad(ov, &other, &err) && !other.m.empty();
        if (ov && !sAppleIsOther) std::printf("v2: apple -- V2_APPLE_VOX %s did not load (%s): the apple instead%c", ov, err.c_str(), 10);
        appleModel_ = world_.addFlyerModel(sAppleIsOther ? other : ref, "end card apple", &appleSx_, &appleSy_, &appleSz_,
                                           /*keepVoxels=*/false, /*matchTol=*/0, /*avoidFoliage=*/false);
        // (V2_APPLE_WITH's piece, made here with the first -- see A SECOND PIECE: made later, mid-take, its colours missed the
        //  scene's colour table and came out blue and black)
        if (const char *wv = sAppleIsOther ? std::getenv("V2_APPLE_WITH") : nullptr; wv && *wv) {
            VoxModel wm;
            std::string werr;
            if (voxLoad(wv, &wm, &werr) && !wm.m.empty()) {
                int qx = 0, qy = 0, qz = 0;
                gAppleWithModel = world_.addFlyerModel(wm, "end card apple with", &qx, &qy, &qz, false, 0, false);
                float a[3] = {0.0f, 0.0f, 0.0f};
                if (const char *at = std::getenv("V2_APPLE_WITH_AT")) std::sscanf(at, "%f,%f,%f", &a[0], &a[1], &a[2]);
                gAppleWithOff = Vec3(a[0] * VOXEL_M, a[2] * VOXEL_M, a[1] * VOXEL_M);   // (.vox x, y, z up -> the flyer's x, up, z)
                gAppleWithMid = Vec3(0.5f * float(qx) * VOXEL_M, 0.0f, 0.5f * float(qz) * VOXEL_M);
                gAppleWithHalfH = 0.5f * float(qy) * VOXEL_M;
                std::printf("v2: apple -- V2_APPLE_WITH %s (%d x %d x %d) at %.0f %.0f %.0f%c", wv, qx, qy, qz, double(a[0]),
                            double(a[1]), double(a[2]), 10);
            } else {
                std::printf("v2: apple -- V2_APPLE_WITH %s did not load (%s)%c", wv, werr.c_str(), 10);
            }
        }
        if (const char *tv = appleThenVox()) {   // (the fruit after the apple -- see appleThenVox)
            VoxModel then;
            std::string terr;
            if (voxLoad(tv, &then, &terr) && !then.m.empty()) {
                sThenModel = world_.addFlyerModel(then, "end card fruit after", &sThenSx, &sThenSy, &sThenSz, false, 0, false);
                voxBodyMid(tv, 0.5f * float(sThenSx), 0.5f * float(sThenSz), sThenBodyMid);
                std::printf("v2: apple -- then %s (%d x %d x %d voxels), turning on %.1f %.1f%c", tv, sThenSx, sThenSy, sThenSz,
                            double(sThenBodyMid[0]), double(sThenBodyMid[1]), 10);
            } else {
                std::printf("v2: apple -- V2_APPLE_THEN %s did not load (%s): the apple alone%c", tv, terr.c_str(), 10);
            }
        }
        world_.endFlyerBatch();
        world_.assignModelTables();
        world_.uploadMaterials();
        std::printf("v2: apple -- the apple alone (%d x %d x %d voxels) %s%c", appleSx_, appleSy_, appleSz_,
                    appleModel_ >= 0 ? "in" : "MISSING", 10);
        std::fflush(stdout);
        return;
    }
    // THE LOGO'S CELLS: "W H", then H rows of W tokens, "." or rrggbb
    std::ifstream f(asset("game/assets/decoration/voxelbit_logo.txt"));
    std::string line;
    int W = 0, H = 0;
    std::vector<std::vector<uint32_t>> cell;   // (0 empty, else 0x1000000 | rgb)
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        if (W == 0) {
            ss >> W >> H;
            continue;
        }
        std::vector<uint32_t> row;
        std::string tok;
        while (ss >> tok) row.push_back(tok == "." ? 0u : 0x1000000u | uint32_t(std::strtoul(tok.c_str(), nullptr, 16)));
        if (int(row.size()) == W) cell.push_back(row);
    }
    if (W <= 0 || int(cell.size()) != H) {
        std::printf("v2: apple -- the logo (game/assets/decoration/voxelbit_logo.txt) did not read: %d x %d, %zu rows\n", W, H, cell.size());
        std::fflush(stdout);
        return;
    }
    appleRows_ = H, appleCols_ = W;
    auto filled = [&](int q) {
        for (int r = 0; r < H; ++r)
            if (cell[size_t(r)][size_t(q)]) return true;
        return false;
    };
    auto rowAny = [&](int r, int s, int e) {
        for (int q = s; q < e; ++q)
            if (cell[size_t(r)][size_t(q)]) return true;
        return false;
    };
    // THE LETTERS: runs of columns with anything in them. The i's DOT (its cells over its first empty row) is left out --
    // the apple is the dot
    world_.beginFlyerBatch();
    for (int x = 0; x < W;) {
        if (!filled(x)) {
            ++x;
            continue;
        }
        const int s = x;
        while (x < W && filled(x)) ++x;
        const int e = x;
        int top = 0;
        {
            bool seen = false;
            for (int r = 0; r < H; ++r) {
                if (rowAny(r, s, e)) {
                    seen = true;
                } else if (seen) {   // (a gap under something: a dot over its stem)
                    top = r + 1;
                    while (top < H && !rowAny(top, s, e)) ++top;
                    appleDotCol2_ = s + e - 1, appleStemRow_ = top;
                    break;
                }
            }
        }
        VoxModel mo;
        mo.sx = e - s, mo.sy = kAppleDepth, mo.sz = H;
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        std::vector<uint32_t> pal;
        for (int r = top; r < H; ++r)
            for (int q = s; q < e; ++q) {
                const uint32_t v = cell[size_t(r)][size_t(q)];
                if (!v) continue;
                size_t pi = size_t(std::find(pal.begin(), pal.end(), v) - pal.begin());
                if (pi == pal.size()) {
                    if (pal.size() >= 255) pi = pal.size() - 1;
                    else pal.push_back(v);
                }
                mo.pal[pi] = {uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v), 255};
                for (int d = 0; d < kAppleDepth; ++d)
                    mo.m[size_t(q - s) + size_t(d) * size_t(mo.sx) + size_t(H - 1 - r) * size_t(mo.sx) * size_t(mo.sy)] = uint8_t(pi + 1);
            }
        AppleLetter L;
        L.col0 = s;
        L.model = world_.addFlyerModel(mo, "logo letter " + std::to_string(appleLetters_.size()), &L.sx, &L.sy, &L.sz,
                                       /*keepVoxels=*/false, /*matchTol=*/0, /*avoidFoliage=*/false);
        if (L.model >= 0) appleLetters_.push_back(L);
    }
    // ...AND THE GAME'S OWN APPLE (the one on the forest floor -- uservox kApple)
    appleModel_ = world_.addFlyerModel(uservox::get(uservox::kApple), "end card apple", &appleSx_, &appleSy_, &appleSz_,
                                       /*keepVoxels=*/false, /*matchTol=*/0, /*avoidFoliage=*/false);
    world_.endFlyerBatch();
    world_.assignModelTables();
    world_.uploadMaterials();
    std::printf("v2: apple -- the end card: %zu letters (%d x %d cells, the i's dot at column %.1f, its stem from row %d), the apple %s\n",
                appleLetters_.size(), W, H, double(appleDotCol2_) * 0.5, appleStemRow_, appleModel_ >= 0 ? "in" : "MISSING");
    std::fflush(stdout);
}

void ForestApp::publishDeckApple() {
    if (!deck1cmBooted_) return;   // (after onLoad, as the showcase's own models)
    if (!appleTried_) buildDeckApple();
    if (appleModel_ < 0) return;
    const Vec3 c = World::stageCentre();
    const Vec3 camRight(std::cos(kVrCamYaw), 0.0f, -std::sin(kVrCamYaw));
    // THE SUNBEAMS (appleRays, V2_APPLE_RAYS -- the window is buildDeckVr's): every frame the clock is put where the sun is
    // the window's sun (the hour for its height, the compass for its bearing -- DayNight::elevationAt / azimuthAt, Sky::setSun's
    // axes), and the fog is marched in the room with its cells pinned round the apple
    if (appleRays().on) {
        const AppleRays &r = appleRays();
        const Vec3 S = appleRaysSun(kVrCamYaw);
        const float elDeg = std::asin(std::clamp(S.y, -1.0f, 1.0f)) * (180.0f / 3.14159265f);
        const float azDeg = std::atan2(S.z, S.x) * (180.0f / 3.14159265f);
        const float peak = std::max(1.0f, clock_.peakElevation);
        clock_.tday = 0.25f + std::asin(std::clamp(elDeg / peak, -1.0f, 1.0f)) / 6.2831853f;
        clock_.azimuthBase = azDeg - (clock_.tday - 0.5f) * 180.0f;
        applySun(false);
        tracer_.roomFog = 2;
        tracer_.roomFogSunGain = r.gain;
        opt_.r.fogDensity = r.fog;
        opt_.r.fogHeight = 1000.0f;   // (even through the room's height)
        volfog_.anisotropy = 0.0f;
        volfog_.ambient = r.amb;
        // (how far the march goes, V2_RAYS_FAR m: the air past the window's shade is all sunlit and glares)
        static const float kFar = [] { const char *e = std::getenv("V2_RAYS_FAR"); return e && *e ? float(std::atof(e)) : 18.0f; }();
        volfog_.farD = kFar;
        static bool pinnedOnce = false;
        if (!pinnedOnce) {
            pinnedOnce = true;
            // 0.16 m cells round the apple (20 x 7.7 x 20 m, its floor just under the floor), 0.5 m out to 64 x 24 x 64
            volfog_.cell0 = 0.16f, volfog_.cell1 = 0.5f;
            volfog_.pinned = true;
            // (3 m past the apple: the beams fall behind it -- the fine cells from the camera's side of it to 13 m beyond)
            volfog_.pin = Falcor::float3(c.x - std::sin(kVrCamYaw) * 3.0f, c.y + 3.6f, c.z - std::cos(kVrCamYaw) * 3.0f);
            volfog_.invalidate();
            std::printf("v2: apple room -- sunbeams on: sun el %.1f az %.1f, fog %.3f/m, gain %.1f, dome %.2f\n", double(elDeg),
                        double(azDeg), double(r.fog), double(r.gain), double(r.amb));
        }
    }
    static const float loopS = [] {
        const char *e = std::getenv("V2_APPLE_LOOP");
        return e ? std::max(5.0f, float(std::atof(e))) : kAppleLoopS;
    }();
    // THE TAKE'S CLOCK: from a moment after the camera is set (the denoiser settled on the empty room), round every loopS
    // (V2_APPLE_AT=s: a still of the take at s -- a test's)
    static const float stillAt = std::getenv("V2_APPLE_AT") ? float(std::atof(std::getenv("V2_APPLE_AT")))
                                 : iconRoom()               ? kIconHoldAt   // (icon.bat: held still -- see iconRoom)
                                                            : -1.0f;
    if (appleT0Ms_ < 0.0 && vrCineDone_) appleT0Ms_ = simMs_ + 800.0;
    const float tAll = appleT0Ms_ < 0.0 ? -1.0f : float((simMs_ - appleT0Ms_) * 0.001);
    static const bool iconScrub = iconRoom() && !std::getenv("V2_APPLE_AT");   // (icon.bat: shift + the wheel moves the held moment)
    if (iconRoom()) iconViewLoad();   // (its saved view, once -- iconViewLoad)
    const float held = iconScrub ? std::fmod(std::fmod(stillAt + sIconScrubS, loopS) + loopS, loopS) : stillAt;
    sIconHeldS = held;
    const float t = stillAt >= 0.0f && tAll >= 0.0f ? held : tAll < 0.0f ? -1.0f : std::fmod(tAll, loopS);
    const float tWas = (appleLastT_ >= 0.0 && t >= float(appleLastT_)) ? float(appleLastT_) : -1.0f;
    appleLastT_ = t;
    // JUST THE APPLE, AS A CINEMATIC TAKE (kAppleWord off; user 2026-11-21: "can you add some kind of cinematic animation to
    // it?"), round every loopS:
    //   from white on a low, close camera and the empty floor -> the apple drops in, squashes, bounces, puffs a ring of white
    //   dust -> a whip of a spin easing to the loading screen's turn, then it lifts into a slow hover -> all the while the
    //   camera arcs round and pulls back and up to the loading screen's framing (kAppleSolo*) -> holds -> to white, again
    if (!kAppleWord) {
        constexpr float kTau = 6.2831853f;
        auto ease = [](float u) { u = std::clamp(u, 0.0f, 1.0f); return u * u * u * (u * (6.0f * u - 15.0f) + 10.0f); };   // (smootherstep)
        // FROM WHITE, TO WHITE (white before the take starts)
        // (V2_APPLE_NOFLASH=1: NONE -- the loading screen's recording, user 2026-11-21: "at the end dont show the flash but keep
        //  the apple falling over and over again": the room as it is throughout, the apple simply falling in again each loop)
        static const bool kNoFlash = std::getenv("V2_APPLE_NOFLASH") != nullptr;
        // THE DISCORD ICON'S TAKE, ITS OWN (user 2026-11-23, the Discord gif: "keep the apple intact for a full rotation. and dont
        // speed it up in the beggining... also keep the discord apple seperate from the ending apple"): V2_APPLE_DISCORD=1 --
        // the apple turns at the loading screen's steady kAppleSoloTurn the whole take (no whip on landing), at
        // kDiscordStartTurn turns at kDiscordStart (the gif's first frame, the bounces done: the angle the gif began at before),
        // and the bites, the leaf and the float away all come kDiscordShift later, so the whole apple makes one full turn
        // (1 / kAppleSoloTurn = 4 s) from the gif's start before the first bite. Record with V2_APPLE_LOOP=12.6 (the old 9.8 +
        // the shift); the gif is one loop from kDiscordStart. Unset (apple.bat's ending, the loading screen): as ever
        static const bool kDiscord = std::getenv("V2_APPLE_DISCORD") != nullptr;
        constexpr float kDiscordStart = 3.0f, kDiscordShift = 2.8f, kDiscordStartTurn = 0.022f;
        const float dShift = kDiscord ? kDiscordShift : 0.0f;
        // (THE BITES LATER BY V2_APPLE_BITE_SHIFT s -- user 2026-12-07, the website: "when I click on the download button on the
        //  website, the video resert clearly. make the transition very smooth": the site cuts from its turning apple into an eating
        //  take at the frame where the two match, so it records four, the bites a quarter turn (1 s) apart -- the nearest is never
        //  more than a second off. Only the bites (and the leaf with them) move; the drop and the turn are the take's own)
        static const float kBiteShift = [] { const char *e = std::getenv("V2_APPLE_BITE_SHIFT"); return e && *e ? float(std::atof(e)) : 0.0f; }();
        // (ONE BITE, THEN TURNING FOR EVER -- V2_APPLE_ONEBITE=1, the loading screen's recording since 2026-12-09, user: "when
        //  the apple falls down initialy, just have one bite get taken out of the apple, and thats it. then it just rotates
        //  endlessly after that": no second bite, so the leaf stays on; no float away; and from kOneBiteSteadyAt the turn
        //  exactly kAppleSoloTurn, so any 1 / kAppleSoloTurn s from there is one whole turn -- the video's loop)
        static const bool kOneBite = [] { const char *e = std::getenv("V2_APPLE_ONEBITE"); return e && *e == '1'; }();
        constexpr float kOneBiteSteadyAt = 7.0f;
        const float bite1 = kAppleSoloBite1 + dShift + kBiteShift,
                    bite2 = kOneBite ? 1e9f : kAppleSoloBite2 + dShift + kBiteShift,
                    riseAt = kOneBite ? 1e9f : kAppleSoloRiseAt + dShift;
        // THE FRUIT AFTER THE APPLE (V2_APPLE_THEN -- see appleThenVox): the apple floats away as the loading screen's does,
        // then from kThenSwitchAfter into the rise it is the other fruit, on a clock of its own (ta) that lands it as the apple
        // landed, kThenLandAfter after the rise began. The camera, the white and the words keep the take's own clock (t)
        const bool kThen = sThenModel >= 0;
        const bool rises = kNoFlash || kThen;
        const bool then2 = kThen && t >= riseAt + kThenSwitchAfter;
        const float thenShift = riseAt + kThenLandAfter - kAppleSoloLand;
        const float ta = then2 ? t - thenShift : t;
        const float taWas = then2 && tWas >= 0.0f ? tWas - thenShift : tWas;
        if (!kNoFlash) {
            float w = 1.0f;
            if (t >= 0.0f) {
                const float a = std::max(0.0f, 1.0f - t / 1.1f), b = std::max(0.0f, (t - (loopS - 0.9f)) / 0.9f);
                w = std::max(a * a, b * b);
            }
            opt_.r.exposure *= 1.0f + (kAppleFlashGain - 1.0f) * w;
        }
        const float sA = kAppleSoloWideM / std::max(0.05f, (sAppleIsOther && sAppleRefWideVox > 0.0f ? sAppleRefWideVox
                                                                                                    : float(std::max(appleSx_, appleSz_))) * VOXEL_M)
                         * (sAppleIsOther ? appleVoxScale() : 1.0f);   // (V2_APPLE_SCALE -- see appleVoxScale)
        const float hM = float(appleSy_) * VOXEL_M * sA;
        const Vec3 foot(c.x, c.y + 0.012f, c.z);
        // THE APPLE: dropped from kAppleSoloDropM to land at kAppleSoloLand -- before the take, at its rest under the white
        // (the cinema takes it to follow at frame 30 -- see publishDeckApple's note on the word's take)
        float since = -1.0f, touch = -1.0f;
        float y = ta < 0.0f ? 0.0f : appleDropY(ta, kAppleSoloLand, kAppleSoloDropM, kAppleSoloE, &since, &touch);
        float sy = 1.0f, sxz = 1.0f;
        // SQUASH AND STRETCH, PLAIN TO SEE (user 2026-11-21: "give the apple a squash and stretch animation when it drops from
        // the sky and bounces"): in the air it STRETCHES along its fall by how fast it goes (to a fifth longer); each time it
        // hits the floor it SQUASHES flat and wide by how hard it hit -- a sprung wobble that settles -- then stretches again
        // up off the bounce. Its volume kept (the width 1 / sqrt of the height), its foot always on the floor
        if (ta >= 0.0f) {
            float s2 = 0.0f, t2 = 0.0f;
            const float yAhead = appleDropY(ta + 0.01f, kAppleSoloLand, kAppleSoloDropM, kAppleSoloE, &s2, &t2);
            const bool airborne = ta >= kAppleSoloLand - std::sqrt(2.0f * kAppleSoloDropM / kAppleG) && y > 0.002f && y < kAppleSoloDropM + 1.0f;
            const float vy = (yAhead - y) / 0.01f;   // (m/s, + up)
            float k = airborne ? std::min(0.22f, 0.018f * std::fabs(vy)) : 0.0f;   // (stretch: + longer)
            if (since >= 0.0f && touch >= 0.0f) {
                // the speed it came down at, for this bounce: the first from the full drop, each after a kAppleSoloE of it
                const float vIn = std::sqrt(2.0f * kAppleG * kAppleSoloDropM);
                int bounce = 0;
                for (float v = vIn * kAppleSoloE, at = 0.0f; v > 0.3f && at + 2.0f * v / kAppleG <= since - touch + 1e-4f; v *= kAppleSoloE)
                    at += 2.0f * v / kAppleG, ++bounce;
                const float hit = std::min(1.0f, vIn * std::pow(kAppleSoloE, float(bounce)) / vIn);
                k -= 0.34f * hit * std::exp(-10.0f * touch) * std::cos(24.0f * touch);   // (squash: - shorter)
            }
            sy = std::clamp(1.0f + k, 0.55f, 1.3f);
            sxz = 1.0f / std::sqrt(sy);
            // ...AND FLOATS AWAY at the end (kAppleSoloRiseAt), stretched a little up as it speeds
            // (THE LOADING SCREEN'S ONLY -- user 2026-11-22: "on apple.bat dont let the apple float up... keep it on the
            //  ground": it rises only in the loading screen's recording, V2_APPLE_NOFLASH)
            // (...AND IN V2_APPLE_THEN'S TAKE, before the other fruit comes -- see appleThenVox)
            const float tauRise = t - riseAt;
            if (rises && !then2 && tauRise > 0.0f) {
                y += 0.5f * kAppleSoloRiseA * tauRise * tauRise;
                sy = 1.0f + std::min(0.12f, 0.025f * kAppleSoloRiseA * tauRise);
                sxz = 1.0f / std::sqrt(sy);
            }
        }
        // ...ITS SPIN: still falling; at the touch a whip easing to the loading screen's turn
        // (the Discord take: one steady turn, no whip -- see kDiscord above)
        const auto spinAt = [&](float tt) {
            if (kDiscord) return kTau * (kAppleSoloTurn * (tt - kDiscordStart) + kDiscordStartTurn);
            if (kOneBite && tt > kOneBiteSteadyAt) {   // (the whip's last of it dropped: steady -- a 0.001 turn/s step)
                const float s0 = kOneBiteSteadyAt - kAppleSoloLand;
                return kTau * (kAppleSoloTurn * (tt - kAppleSoloLand) +
                               (kAppleSoloWhip - kAppleSoloTurn) / kAppleSpinK * (1.0f - std::exp(-kAppleSpinK * s0)));
            }
            const float s = tt - kAppleSoloLand;
            return s < 0.0f ? 0.0f
                            : kTau * (kAppleSoloTurn * s + (kAppleSoloWhip - kAppleSoloTurn) / kAppleSpinK * (1.0f - std::exp(-kAppleSpinK * s)));
        };
        const float spin = (ta < 0.0f ? 0.0f : spinAt(ta)) + (iconRoom() ? gIconAppleTurnDeg * (kTau / 360.0f) : 0.0f);   // (+ icon.bat's slider)
        // (NO HOVER -- user 2026-11-21: "keep the apple on the ground. dont let it levitate off the ground": it stays where it
        //  lands)
        // ...ITS DUST: a ring of white puffs round its foot the frame it lands
        if (taWas >= 0.0f && taWas < kAppleSoloLand && ta >= kAppleSoloLand) particles_.groundDust(foot, simMs_, 10, 0.55f * kAppleSoloWideM);
        // THE EATING (user 2026-11-21: "can you play through the apples eating frames" -> "play the leaf falling frames
        // faster... the first frame where the leaf breaks away... it stops for a minute.. make the leaf animation smoother" ->
        // "can you make the leaf animation off grid?"): apple.vox's scene is the body (frame 0 whole, 1 a bite, 2.. a second
        // bite) and its LEAF, keyed to drift down off it over frames 2..12. Here they are two bodies: the apple's three
        // shapes with the leaf taken out (its three greens), and the leaf alone -- on the apple, turning with it, until the
        // second bite; then off it at once, gliding OFF THE GRID through the scene's own keyed places (kLeafKey, voxels from
        // where it grew) on a smooth curve, rocking as a falling leaf does, over kAppleSoloLeafS, and down onto the floor.
        // Each bite: a chomp (a quick squash) and a puff of crumbs where it went in. Read here the first time (file statics,
        // not members: blink reloads them in place); every apple frame turned about its body's own middle (the body stands
        // at each frame's low corner, whatever the leaf does)
        static int sEatBody[3] = {-2, -2, -2}, sEatLeaf = -2;
        static float sLeafMin[3] = {}, sLeafSize[3] = {};   // (the leaf's low corner on the body, and its size -- local voxels: x, up, z)
        if (sEatBody[0] == -2 && sAppleIsOther) {   // (V2_APPLE_VOX: no eating -- its own model all take, see appleVoxOverride)
            sEatBody[0] = sEatBody[1] = sEatBody[2] = -1, sEatLeaf = -1;
        }
        if (sEatBody[0] == -2) {
            world_.beginFlyerBatch();
            auto isLeaf = [](const std::array<uint8_t, 4> &c) {   // (apple.vox's three greens -- the leaf's alone)
                return (c[0] == 168 && c[1] == 198 && c[2] == 108) || (c[0] == 188 && c[1] == 199 && c[2] == 106) ||
                       (c[0] == 178 && c[1] == 199 && c[2] == 107);
            };
            for (int f = 0; f < 3; ++f) {
                VoxModel fm;
                std::string err;
                const bool byFrameWas = voxShapeByFrame();
                const int wantWas = voxWantFrame();
                voxShapeByFrame() = true, voxWantFrame() = f;
                const bool ok = voxLoad(asset("game/assets/decoration/apple.vox"), &fm, &err);
                voxShapeByFrame() = byFrameWas, voxWantFrame() = wantWas;
                sEatBody[f] = -1;
                if (!ok) continue;
                VoxModel body = fm, leaf;
                int lx0 = 1 << 20, ly0 = 1 << 20, lz0 = 1 << 20, lx1 = -1, ly1 = -1, lz1 = -1;
                for (int z = 0; z < fm.sz; ++z)
                    for (int yy = 0; yy < fm.sy; ++yy)
                        for (int x = 0; x < fm.sx; ++x) {
                            const uint8_t v = fm.at(x, yy, z);
                            if (!v || !isLeaf(fm.pal[size_t(v) - 1])) continue;
                            body.m[size_t(x) + size_t(yy) * size_t(fm.sx) + size_t(z) * size_t(fm.sx) * size_t(fm.sy)] = 0;
                            lx0 = std::min(lx0, x), ly0 = std::min(ly0, yy), lz0 = std::min(lz0, z);
                            lx1 = std::max(lx1, x), ly1 = std::max(ly1, yy), lz1 = std::max(lz1, z);
                        }
                int bx = 0, by = 0, bz = 0;
                sEatBody[f] = world_.addFlyerModel(body, "end card apple " + std::to_string(f), &bx, &by, &bz, false, 0, false);
                if (f == 0 && lx1 >= 0) {   // (the leaf, as it grew on the whole apple)
                    leaf.sx = lx1 - lx0 + 1, leaf.sy = ly1 - ly0 + 1, leaf.sz = lz1 - lz0 + 1;
                    leaf.pal = fm.pal;
                    leaf.m.assign(size_t(leaf.sx) * size_t(leaf.sy) * size_t(leaf.sz), 0);
                    for (int z = lz0; z <= lz1; ++z)
                        for (int yy = ly0; yy <= ly1; ++yy)
                            for (int x = lx0; x <= lx1; ++x) {
                                const uint8_t v = fm.at(x, yy, z);
                                if (v && isLeaf(fm.pal[size_t(v) - 1]))
                                    leaf.m[size_t(x - lx0) + size_t(yy - ly0) * size_t(leaf.sx) + size_t(z - lz0) * size_t(leaf.sx) * size_t(leaf.sy)] = v;
                            }
                    // (.vox x, y, z -> the flyer's x, z, up: toWorldWhole)
                    sLeafMin[0] = float(lx0), sLeafMin[1] = float(lz0), sLeafMin[2] = float(ly0);
                    sLeafSize[0] = float(leaf.sx), sLeafSize[1] = float(leaf.sz), sLeafSize[2] = float(leaf.sy);
                    int qx = 0, qy = 0, qz = 0;
                    sEatLeaf = world_.addFlyerModel(leaf, "end card apple leaf", &qx, &qy, &qz, false, 0, false);
                }
            }
            if (sEatLeaf == -2) sEatLeaf = -1;
            world_.endFlyerBatch();
            world_.assignModelTables();
            world_.uploadMaterials();
            std::printf("v2: apple -- the eating: bodies %d %d %d, the leaf %d (%.0f x %.0f x %.0f at %.0f %.0f %.0f)%c", sEatBody[0],
                        sEatBody[1], sEatBody[2], sEatLeaf, double(sLeafSize[0]), double(sLeafSize[1]), double(sLeafSize[2]),
                        double(sLeafMin[0]), double(sLeafMin[1]), double(sLeafMin[2]), 10);
            std::fflush(stdout);
        }
        // WHICH BITE, AND ITS CHOMP
        int stage = 0;
        float chomp = 0.0f;
        for (int f = 1; f < 3 && !then2; ++f) {   // (the fruit after the apple: whole -- see appleThenVox)
            const float at = f == 1 ? bite1 : bite2;
            if (t >= at && sEatBody[f] >= 0) {
                stage = f;
                const float tau = t - at;
                chomp = 0.13f * std::exp(-11.0f * tau) * std::cos(28.0f * tau);
            }
            // ...ITS CRUMBS: a few white puffs off the side toward the camera, the frame it bites
            if (tWas >= 0.0f && tWas < at && t >= at && sEatBody[f] >= 0)
                particles_.groundDust(foot + Vec3(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw)) * (0.35f * kAppleSoloWideM) +
                                          Vec3(0.0f, y + 0.55f * hM, 0.0f),
                                      simMs_, 5, 0.12f);
        }
        // (ANOTHER FRUIT SPINS ON ITS BODY'S MIDDLE -- user 2026-12-02: "the mango is not spinning on center. center the spin": it
        //  turned on its whole box's middle, and the mango's leaf reaches a voxel past its body, so the body swung round half a
        //  voxel off the axis. Now the middle of its body: the box of its widest layers -- each layer with at least 60% of the
        //  fullest one's voxels -- across its .vox x and y (the flyer's x and z). Read once from the file)
        static float sBodyMid[2] = {-1.0f, -1.0f};
        if (sAppleIsOther && sBodyMid[0] < 0.0f) {
            voxBodyMid(appleVoxOverride(), 0.5f * float(appleSx_), 0.5f * float(appleSz_), sBodyMid);
            std::printf("v2: apple -- the other fruit spins on its body's middle, %.1f %.1f voxels (its box's %.1f %.1f)%c",
                        double(sBodyMid[0]), double(sBodyMid[1]), 0.5 * double(appleSx_), 0.5 * double(appleSz_), 10);
            std::fflush(stdout);
        }
        const Vec3 pivot = then2           ? Vec3(sThenBodyMid[0] * VOXEL_M, 0.0f, sThenBodyMid[1] * VOXEL_M)   // (the fruit after)
                           : sAppleIsOther ? Vec3(sBodyMid[0] * VOXEL_M, 0.0f, sBodyMid[1] * VOXEL_M)   // (its body's middle)
                                           : Vec3(1.5f * VOXEL_M, 0.0f, 1.5f * VOXEL_M);   // (the body's middle, at its foot -- see above)
        float m[9];
        {
            float r[9];
            vrYaw(kVrCamYaw + spin, r);
            const float k[3] = {sA * sxz * (1.0f + 0.5f * chomp), sA * sy * (1.0f - chomp), sA * sxz * (1.0f + 0.5f * chomp)};
            for (int i = 0; i < 9; ++i) m[i] = r[i] * k[i % 3];
            const int model = then2 ? sThenModel : sEatBody[stage] >= 0 ? sEatBody[stage] : appleModel_;
            const Vec3 o = vrMul(m, pivot);
            world_.setFlyerInstance(kBunnySlot0, model, m, foot.x - o.x, foot.y + y - o.y, foot.z - o.z, nullptr, true);
        }
        // THE LEAF: on the apple until the second bite, then falling
        if (sEatLeaf >= 0) {
            const Vec3 lmin(sLeafMin[0] * VOXEL_M, sLeafMin[1] * VOXEL_M, sLeafMin[2] * VOXEL_M);
            const Vec3 lmid(0.5f * sLeafSize[0] * VOXEL_M, 0.5f * sLeafSize[1] * VOXEL_M, 0.5f * sLeafSize[2] * VOXEL_M);
            const float fallT = t - bite2;
            if (t < 0.0f || fallT < 0.0f) {   // (on it: the apple's own turn and squash)
                const Vec3 o = vrMul(m, pivot - lmin);
                world_.setFlyerInstance(kDeckKitSlot0, sEatLeaf, m, foot.x - o.x, foot.y + y - o.y, foot.z - o.z, nullptr, true);
            } else {
                // THE SCENE'S KEYED PLACES, frames 1..12 (voxels from where it grew: across, up) -- a lift as it lets go,
                // then a swing side to side down past the apple
                static const float kLeafKey[12][2] = {{0, 0}, {1, 1}, {2, 1}, {3, 0}, {2, -1}, {1, -1},
                                                      {2, -2}, {3, -2}, {3, -1}, {3, -2}, {2, -3}, {1, -3}};
                constexpr int kKeys = 12;
                const float u = std::clamp(fallT / kAppleSoloLeafS, 0.0f, 1.0f);
                // (a Catmull-Rom curve through them -- smooth, between the voxels; and its slope, for the rock)
                auto curve = [&](float uu, float *ox, float *oy) {
                    const float s = uu * float(kKeys - 1);
                    const int i = std::min(kKeys - 2, int(s));
                    const float f = s - float(i);
                    for (int c = 0; c < 2; ++c) {
                        const float p0 = kLeafKey[std::max(0, i - 1)][c], p1 = kLeafKey[i][c], p2 = kLeafKey[i + 1][c],
                                    p3 = kLeafKey[std::min(kKeys - 1, i + 2)][c];
                        const float v = 0.5f * ((2.0f * p1) + (-p0 + p2) * f + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * f * f +
                                                (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * f * f * f);
                        (c == 0 ? *ox : *oy) = v;
                    }
                };
                float ox = 0.0f, oy = 0.0f, ox2 = 0.0f, oy2 = 0.0f;
                curve(u, &ox, &oy);
                // (its sideways speed taken over a wide window, so the tip eases across the curve's joins -- user 2026-11-21:
                //  "can you make the leaf tilt smoother")
                float oxa = 0.0f, oya = 0.0f;
                curve(std::max(0.0f, u - 0.07f), &oxa, &oya);
                curve(std::min(1.0f, u + 0.07f), &ox2, &oy2);
                // ITS TURN IS THE APPLE'S AS IT LET GO (no longer spinning with it), drifting a little on its own
                const float letGo = spinAt(bite2) + (iconRoom() ? gIconAppleTurnDeg * (kTau / 360.0f) : 0.0f);   // (+ icon.bat's slider)
                // (ITS FLOAT AWAY after the apple's, kAppleSoloLeafLag behind: a slow turn and a flutter coming in)
                const float tauLeaf = rises ? t - riseAt - kAppleSoloLeafLag : -1.0f;   // (apple.bat: it stays down)
                const float upLeaf = tauLeaf > 0.0f ? 0.5f * kAppleSoloRiseA * tauLeaf * tauLeaf : 0.0f;
                const float flutter = tauLeaf > 0.0f ? 0.28f * std::sin(6.0f * tauLeaf) * std::min(1.0f, tauLeaf / 0.5f) : 0.0f;
                const float yaw = kVrCamYaw + letGo + 0.6f * u + (tauLeaf > 0.0f ? 0.9f * tauLeaf * tauLeaf : 0.0f);
                // ...AND IT ROCKS: tipped against the way it swings (its slope across), settling flat as it lands
                const float roll = 0.55f * std::tanh(-(ox2 - oxa) * 0.9f) * (1.0f - u * u) * (1.0f - u * u) + flutter;
                float ry[9], rr[9], mm[9];
                vrYaw(yaw, ry);
                const float cr = std::cos(roll), sr = std::sin(roll);
                const float rz[9] = {cr, -sr, 0.0f, sr, cr, 0.0f, 0.0f, 0.0f, 1.0f};   // (about its depth: a tip side to side)
                for (int a = 0; a < 3; ++a)
                    for (int b = 0; b < 3; ++b) rr[a * 3 + b] = ry[a * 3] * rz[b] + ry[a * 3 + 1] * rz[3 + b] + ry[a * 3 + 2] * rz[6 + b];
                for (int i = 0; i < 9; ++i) mm[i] = rr[i] * sA;
                // where its middle is: where it grew on the apple (the apple at the moment it let go, unsquashed), the curve's
                // offset from there -- and the rest of the way down to the floor, eased in, so it lands ON the floor
                float r0[9], m0[9];
                vrYaw(kVrCamYaw + letGo, r0);
                for (int i = 0; i < 9; ++i) m0[i] = r0[i] * sA;
                const float yLet = 0.0f;   // (on the ground -- no hover)
                const Vec3 grew = Vec3(foot.x, foot.y + yLet, foot.z) + vrMul(m0, lmin + lmid - pivot);
                const Vec3 along = vrMul(m0, Vec3(ox * VOXEL_M, oy * VOXEL_M, 0.0f));
                Vec3 mid = grew + along;
                const float endY = grew.y + vrMul(m0, Vec3(0.0f, kLeafKey[kKeys - 1][1] * VOXEL_M, 0.0f)).y;
                // ...NEVER THROUGH IT (user 2026-11-21: "the leaf clips through the ground fix"): its lowest corner, as it is
                // turned and tipped this frame, held on the floor -- and it ends standing on it, not half sunk
                float low = 0.0f;
                for (int cI = 0; cI < 8; ++cI) {
                    const Vec3 corner((cI & 1) ? 2.0f * lmid.x : 0.0f, (cI & 2) ? 2.0f * lmid.y : 0.0f, (cI & 4) ? 2.0f * lmid.z : 0.0f);
                    low = std::min(low, vrMul(mm, corner - lmid).y);
                }
                const float floorMid = foot.y - low;   // (its middle with its lowest corner on the floor)
                mid.y += (floorMid - endY) * ease(u);
                mid.y = std::max(mid.y, floorMid);
                mid.y += upLeaf;
                const Vec3 o = vrMul(mm, lmid);
                world_.setFlyerInstance(kDeckKitSlot0, sEatLeaf, mm, mid.x - o.x, mid.y - o.y, mid.z - o.z, nullptr, true);
            }
        }
        // A SECOND PIECE THAT FALLS ON ITS OWN AND BOUNCES ON THE FIRST (user 2026-12-16, the website's Social take: "have the
        // feather fall as a seperate object" + "have it bounce against the book, similar to how the blue print does in relation to
        // the wrench on the crafting table" -- the pencil on the print, player/app_mapedit.cpp kPencilHop*): V2_APPLE_WITH=<a .vox>
        // (with V2_APPLE_VOX), resting on it at V2_APPLE_WITH_AT=x,y,z -- its low corner in the first's .vox voxels (z up). It
        // falls kWithDropM onto the first's top kWithLandAfter after the first lands, and from then rides it: a thrown thing
        // against a moving floor -- never through the top, bounced off it at kWithE of the speed they met at (the first's own
        // speed added: the first coming up tosses it higher), a small turn about its upright while it is in the air, and at
        // rest once a bounce is too small to see. The first's turn carries it all along. Only in such a take; nothing else
        // sets V2_APPLE_WITH
        if (sAppleIsOther) {
            const int sWithModel = gAppleWithModel;
            const Vec3 sWithOff = gAppleWithOff, sWithMid = gAppleWithMid;
            if (sWithModel >= 0) {
                // ...AS A FEATHER (user 2026-12-16: "have the feather fall down in a light feather swaying movement" + "from left to
                // right"): no longer thrown and bounced -- it drifts down from over the frame once the first is down (after its
                // first bounce, so the two never cross), swinging across the picture from the left to the right and back, each
                // swing smaller, tipped against the way it swings, a little quicker through the middle of a swing and slower at
                // its ends, and easing in to sit on the first's top; it turns with the first all the way
                constexpr float kWithFromM = 3.2f, kWithStartAfter = 0.1f, kWithFallS = 3.0f, kWithSwayM = 0.34f, kWithSwayHz = 0.5f,
                                kWithRock = 0.55f, kWithDrift = 0.5f, kWithBob = 0.05f;
                const float restUp = sWithOff.y * sA;   // (its foot over the first's foot, at rest)
                const float t0 = kAppleSoloLand + kWithStartAfter, tDown = t0 + kWithFallS;
                float rise = 20.0f, side = 0.0f, roll = 0.0f, drift = 0.0f;   // (over its rest, m; across the picture, m; tip; turn)
                if (ta >= tDown) {
                    rise = 0.0f;
                } else if (ta >= t0) {
                    const float u = (ta - t0) / kWithFallS, ph = kTau * kWithSwayHz * (ta - t0);
                    const float damp = (1.0f - u) * (1.0f - u);
                    rise = kWithFromM * std::pow(1.0f - u, 1.4f) - kWithBob * damp * std::cos(2.0f * ph);
                    rise = std::max(0.0f, rise);
                    side = -kWithSwayM * damp * std::cos(ph);        // (from the left, across to the right, back...)
                    roll = -kWithRock * damp * std::sin(ph);          // (against its swing: its speed across goes as sin)
                    drift = kWithDrift * (1.0f - u) * (1.0f - u);
                }
                float rb[9], rc[9], ry[9], rq[9], mq[9];
                vrYaw(kVrCamYaw + spin, rb);
                vrYaw(kVrCamYaw, rc);
                vrYaw(kVrCamYaw + spin + drift, ry);
                const float cr = std::cos(roll), sr = std::sin(roll);
                const float rz[9] = {cr, -sr, 0.0f, sr, cr, 0.0f, 0.0f, 0.0f, 1.0f};   // (about its depth: a tip side to side)
                for (int i = 0; i < 3; ++i)
                    for (int j = 0; j < 3; ++j) rq[i * 3 + j] = ry[i * 3] * rz[j] + ry[i * 3 + 1] * rz[3 + j] + ry[i * 3 + 2] * rz[6 + j];
                for (int i = 0; i < 9; ++i) rb[i] *= sA, mq[i] = rq[i] * sA;
                // its middle: over its place on the first (carried round the first's axis as it turns), swung across the picture
                // (the camera's right), its foot on the first's top (squashed with it) plus how high it still is
                Vec3 d = sWithOff + sWithMid - pivot;
                d.y = 0.0f;
                const Vec3 cw = vrMul(rb, d), across = vrMul(rc, Vec3(side, 0.0f, 0.0f));
                const Vec3 mid(sWithMid.x, gAppleWithHalfH, sWithMid.z), ow = vrMul(mq, mid);
                const float cy = foot.y + y + restUp * sy + rise + gAppleWithHalfH * sA;
                world_.setFlyerInstance(kDeckKitSlot0, sWithModel, mq, foot.x + cw.x + across.x - ow.x, cy - ow.y,
                                        foot.z + cw.z + across.z - ow.z, nullptr, true);
            }
        }
        // SNOW ON THE APPLE (user 2026-12-07, the trailer's end: "have 10cm voxel snow fall on the apple. have 3 voxel flakes. have 2
        // land on the apple and one land on the ground... each flake is one single voxel"): V2_APPLE_SNOW=1 -- three flakes, each
        // ONE voxel of the apple's own size (its 10 cm voxels, sA), drifting down in a slow sway and tumble that settle as they come
        // in; one lands on the apple's crown and from then on is a voxel of it (its turn, squash and chomp), two on the floor
        // beside it. The crown spots: the body's highest skin columns that no bite takes and no leaf or stem stands over. Unset:
        // no snow (apple.bat, the loading screen, the website's takes)
        static const bool kSnow = [] { const char *e = std::getenv("V2_APPLE_SNOW"); return e && *e && *e != '0'; }();
        if (kSnow && !sAppleIsOther && !then2) {
            static int sFlake = -2;
            static float sSpot[2][3] = {};   // (the two crown spots: the flake's low corner, local voxels -- x, up, z)
            if (sFlake == -2) {
                sFlake = -1;
                VoxModel fr[3];
                bool ok = true;
                for (int f = 0; f < 3 && ok; ++f) {
                    std::string err;
                    const bool byFrameWas = voxShapeByFrame();
                    const int wantWas = voxWantFrame();
                    voxShapeByFrame() = true, voxWantFrame() = f;
                    ok = voxLoad(asset("game/assets/decoration/apple.vox"), &fr[f], &err);
                    voxShapeByFrame() = byFrameWas, voxWantFrame() = wantWas;
                }
                struct Col { int x, y, top; };
                std::vector<Col> cols;
                if (ok)
                    for (int yy = 0; yy < fr[0].sy; ++yy)
                        for (int x = 0; x < fr[0].sx; ++x) {
                            int top[3] = {-1, -1, -1};
                            for (int f = 0; f < 3; ++f)
                                for (int z = fr[f].sz - 1; z >= 0 && top[f] < 0; --z)
                                    if (fr[f].at(x, yy, z)) top[f] = z;
                            if (top[0] < 0 || top[1] != top[0] || top[2] != top[0]) continue;   // (a bite takes it, or it grows)
                            const auto &pc = fr[0].pal[size_t(fr[0].at(x, yy, top[0])) - 1];
                            if (!(int(pc[0]) > int(pc[1]) + 60 && int(pc[0]) > int(pc[2]) + 60)) continue;   // (skin, not stem or leaf)
                            cols.push_back({x, yy, top[0]});
                        }
                std::sort(cols.begin(), cols.end(), [](const Col &a, const Col &b) { return a.top != b.top ? a.top > b.top : a.x + a.y < b.x + b.y; });
                int pick[2] = {-1, -1};
                if (!cols.empty()) pick[0] = 0;
                for (size_t i = 1; i < cols.size() && pick[1] < 0; ++i)
                    if (std::abs(cols[i].x - cols[0].x) + std::abs(cols[i].y - cols[0].y) >= 2) pick[1] = int(i);
                if (pick[0] >= 0 && pick[1] >= 0) {
                    for (int k = 0; k < 2; ++k) {   // (.vox x, y, z -> the flyer's x, z, up)
                        const Col &cc = cols[size_t(pick[k])];
                        sSpot[k][0] = float(cc.x), sSpot[k][1] = float(cc.top + 1), sSpot[k][2] = float(cc.y);
                    }
                    VoxModel fl;
                    fl.sx = fl.sy = fl.sz = 1;
                    fl.m.assign(1, 1);
                    fl.pal[0] = {238, 242, 247, 255};   // (snow)
                    world_.beginFlyerBatch();
                    int qx = 0, qy = 0, qz = 0;
                    sFlake = world_.addFlyerModel(fl, "end card snowflake", &qx, &qy, &qz, false, 0, false);
                    world_.endFlyerBatch();
                    world_.assignModelTables();
                    world_.uploadMaterials();
                }
                std::printf("v2: apple -- snow: flake model %d, crown spots (%.0f %.0f %.0f) (%.0f %.0f %.0f) of %d columns%c", sFlake,
                            double(sSpot[0][0]), double(sSpot[0][1]), double(sSpot[0][2]), double(sSpot[1][0]), double(sSpot[1][1]),
                            double(sSpot[1][2]), int(cols.size()), 10);
                std::fflush(stdout);
            }
            if (sFlake >= 0) {
                // (when each lands, s into the take: on the crown after the landing's bounces, on the floor by the first bite,
                //  on the crown again once the leaf is down; kFlakeV m/s down, a sway kFlakeSway m across, fading as it comes in)
                constexpr float kFlakeLand[3] = {3.6f, 4.9f, 6.9f};
                constexpr float kFlakeV = 0.75f, kFlakeSway = 0.16f;
                const float hv = 0.5f * VOXEL_M;   // (half a voxel, local)
                const Vec3 camFwd(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));   // (toward the camera)
                for (int i = 0; i < 3; ++i) {
                    const int slot = kDeckKitSlot0 + 1 + i;
                    const float Ti = kFlakeLand[i], left = Ti - t;
                    if (t < 0.0f || left > 7.0f) {
                        world_.setFlyerInstance(slot, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
                        continue;
                    }
                    // (THE LAST ONE ON THE FLOOR TOO -- user 2026-12-07: "have the third flake at the end land on the ground, not
                    //  the apple": one on the crown, two on the floor, either side of the apple)
                    const bool onApple = i == 0;
                    const float *sp = sSpot[i == 0 ? 0 : 1];
                    if (left <= 0.0f && onApple) {   // (landed on the crown: a voxel of the apple from now on)
                        const Vec3 o = vrMul(m, Vec3(sp[0] * VOXEL_M, sp[1] * VOXEL_M, sp[2] * VOXEL_M) - pivot);
                        world_.setFlyerInstance(slot, sFlake, m, foot.x + o.x, foot.y + y + o.y, foot.z + o.z, nullptr, true);
                        continue;
                    }
                    // where it comes to rest (its middle) and its turn there
                    float rL[9], mL[9];
                    const float yawL = kVrCamYaw + (onApple ? spinAt(Ti) : i == 1 ? 0.7f : -0.4f);
                    vrYaw(yawL, rL);
                    for (int k = 0; k < 9; ++k) mL[k] = rL[k] * sA;
                    Vec3 restMid;
                    if (onApple) {
                        restMid = foot + vrMul(mL, Vec3(sp[0] * VOXEL_M + hv, sp[1] * VOXEL_M + hv, sp[2] * VOXEL_M + hv) - pivot);
                    } else {   // (the floor, in front of the apple and to its left as the camera sees it)
                        const float side = i == 1 ? -0.75f : 0.8f, toward = i == 1 ? 0.45f : 0.25f;   // (left front; right, a little back)
                        restMid = foot + camRight * (side * kAppleSoloWideM) + camFwd * (toward * kAppleSoloWideM) + Vec3(0.0f, sA * hv, 0.0f);
                    }
                    const float l = std::max(0.0f, left);
                    const float fade = std::min(1.0f, l / 0.7f);   // (the sway and tumble settle over the last 0.7 s)
                    const Vec3 mid = restMid + Vec3(0.0f, kFlakeV * l, 0.0f) +
                                     camRight * (kFlakeSway * std::sin(1.9f * l + 1.7f * float(i)) * fade) +
                                     camFwd * (0.5f * kFlakeSway * std::sin(1.3f * l + 0.9f * float(i)) * fade);
                    // ITS TUMBLE: a turn about the up and a tip about the view's right, both easing to nothing as it lands
                    float ry[9], mm[9];
                    vrYaw(yawL + 1.1f * l, ry);
                    const float tip = 0.6f * std::sin(2.3f * l + float(i)) * fade, ct = std::cos(tip), st = std::sin(tip);
                    const float rx[9] = {1.0f, 0.0f, 0.0f, 0.0f, ct, -st, 0.0f, st, ct};
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b) mm[a * 3 + b] = (ry[a * 3] * rx[b] + ry[a * 3 + 1] * rx[3 + b] + ry[a * 3 + 2] * rx[6 + b]) * sA;
                    const Vec3 o = vrMul(mm, Vec3(hv, hv, hv));
                    world_.setFlyerInstance(slot, sFlake, mm, mid.x - o.x, mid.y - o.y, mid.z - o.z, nullptr, true);
                }
            }
        }
        // THE LOADING BAR, TEN VOXELS IN THE ROOM (user 2026-12-09: "replace the loading bar with 10 10cm voxels" -> "the voxels
        // should be in the actual scene itself, similar to the snow voxels that came down" -> grey fall, then light up):
        // V2_APPLE_BAR=1 -- ten single voxels of the apple's own size, dark grey, drift down like the snow above (its sway and
        // tumble, settling as they land) one after another into a row on the floor in front of the apple; then, left to right,
        // each hops and comes down lit in the LED rainbow (splash.h kLedStops, by its place along the row); held lit a moment,
        // they float up out of the room together. On the take's own clock (tAll, never looped) from V2_APPLE_BAR_AT s.
        // V2_APPLE_HIDE=1: no apple (and no leaf) -- the bar's take is the empty room, the loading video keeps its own apple.
        // Every pose this frame -> gAppleBarPose (ui/applebar.h), for the take's log.
        {
            static const bool kHide = [] { const char *e = std::getenv("V2_APPLE_HIDE"); return e && *e == '1'; }();
            if (kHide) {
                world_.setFlyerInstance(kBunnySlot0, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
                world_.setFlyerInstance(kDeckKitSlot0, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
            }
        }
        {
            static const bool kBar = [] { const char *e = std::getenv("V2_APPLE_BAR"); return e && *e == '1'; }();
            // (V2_APPLE_BAR_AT=s: from s of the take's clock; =rec+s: s after the recording's first frame -- a take that is
            // only the bar, no minutes of empty room first, user 2026-12-09: "can you speed this recording function up")
            static const char *kBarAtS = std::getenv("V2_APPLE_BAR_AT");
            static const bool kBarRec = kBarAtS && std::strncmp(kBarAtS, "rec+", 4) == 0;
            static const float kBarAtN = kBarAtS && *kBarAtS ? float(std::atof(kBarRec ? kBarAtS + 4 : kBarAtS)) : 1.0f;
            const float kBarAt = !kBarRec ? kBarAtN : gAppleBarRecT0 < 0.0f ? 1e9f : gAppleBarRecT0 + kBarAtN;
            static int sBarModel[1 + kAppleBarN] = {-2};   // (grey, then the ten lit)
            // (V2_APPLE_BAR_RAINBOW=1: the lit ones in their own rainbow colours, as before -- unset: white, see kAppleBarWhite)
            static const bool kBarWhite = [] { const char *e = std::getenv("V2_APPLE_BAR_RAINBOW"); return !(e && *e == '1'); }();
            constexpr uint8_t kAppleBarWhite = 200;
            gAppleBarT = tAll;
            if (kBar && sBarModel[0] == -2) {
                constexpr float kStops[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
                world_.beginFlyerBatch();
                for (int k = 0; k <= kAppleBarN; ++k) {
                    // ROUNDED LIKE THE CUBE CLOUDS (user 2026-12-09: "make the cubes with rounded corners" -> "the rounded
                    // corners still look terrible. its like indented" -> "make them look like the clouds, the cube ones"):
                    // BlockyClouds.slang's box -- every edge rounded as a squircle (the 3-norm) over kAppleBarRoundR, the
                    // clouds' BC_RADIUS / BC_UNIT (0.3 / 0.84) of the side. A sub-voxel is there when its middle is in it.
                    // This shape casts the take's shadows; the cubes' own look is drawn smooth from the same shape by
                    // loadbar_composite.py (a voxel mesh can only shade it in steps)
                    VoxModel v;
                    constexpr int kN = kAppleBarRoundN;
                    v.sx = v.sy = v.sz = kN;
                    v.m.assign(size_t(kN) * kN * kN, 0);
                    for (int qz = 0; qz < kN; ++qz)
                        for (int qy = 0; qy < kN; ++qy)
                            for (int qx = 0; qx < kN; ++qx) {
                                const float qc[3] = {float(qx) + 0.5f, float(qy) + 0.5f, float(qz) + 0.5f};
                                float d2 = 0.0f;
                                for (const float q : qc) {
                                    const float e = std::fabs(q - std::clamp(q, kAppleBarRoundR, float(kN) - kAppleBarRoundR));
                                    d2 += e * e * e;   // (the 3-norm, cubed)
                                }
                                if (d2 <= kAppleBarRoundR * kAppleBarRoundR * kAppleBarRoundR) v.m[size_t(qx) + size_t(qy) * kN + size_t(qz) * kN * kN] = 1;
                            }
                    if (k == 0) {
                        v.pal[0] = {58, 60, 64, 255};   // (dark grey)
                    } else if (kBarWhite) {
                        // (LIT = WHITE, kAppleBarWhite -- user 2026-12-09: "can you also have the voxels change colors along that
                        //  rainbow gradient": the loading screen colours them itself, the rainbow flowing as the 2D bar's did --
                        //  loadbar_composite.py marks which voxel each pixel is, splash.h barComposite tints the white by it)
                        v.pal[0] = {kAppleBarWhite, kAppleBarWhite, kAppleBarWhite, 255};
                    } else {   // (the LED's rainbow along the row -- the 2D bar's ledRainbow((i + 0.5) / 10 * 0.75))
                        float f = (float(k - 1) + 0.5f) / float(kAppleBarN) * 0.75f;
                        f = (f - std::floor(f)) * 4.0f;
                        const int s = std::min(3, int(f));
                        const float u = f - float(s);
                        v.pal[0] = {uint8_t(kStops[s][0] + (kStops[s + 1][0] - kStops[s][0]) * u),
                                    uint8_t(kStops[s][1] + (kStops[s + 1][1] - kStops[s][1]) * u),
                                    uint8_t(kStops[s][2] + (kStops[s + 1][2] - kStops[s][2]) * u), 255};
                    }
                    int qx = 0, qy = 0, qz = 0;
                    sBarModel[k] = world_.addFlyerModel(v, k == 0 ? "loading bar grey" : "loading bar lit " + std::to_string(k - 1),
                                                        &qx, &qy, &qz, false, 0, false);
                }
                world_.endFlyerBatch();
                world_.assignModelTables();
                world_.uploadMaterials();
                std::printf("v2: apple -- the loading bar: %d voxels from %.1f s %s (grey model %d)%c", kAppleBarN,
                            double(kBarAtN), kBarRec ? "after the recording starts" : "of the take", sBarModel[0], 10);
                std::fflush(stdout);
            }
            for (int i = 0; i < kAppleBarN; ++i) gAppleBarPose[i].model = -1;
            if (kBar && sBarModel[0] >= 0) {
                // THE TIMELINE (s after kBarAt): voxel i starts down at kFallGap * i and lands kFallS later, dark grey; then
                // A WAVE FOR EVER (user 2026-12-09: "removwe the loading bar from the actual loading time, have the loading
                // boxes, keep doing the aniation over and over again forming a wave. have it go from left to right, then right
                // to left" + "they fall down dark grey (currently). then change white"): from kWaveAt, passes kPassS long,
                // left to right, then right to left, and so on -- in each the hops ripple along the row kWaveStep apart; the
                // first pass turns each WHITE at the top of its hop. kPassS whole frames (42), so two passes loop exactly
                constexpr float kFallGap = 0.15f, kFallS = 2.6f, kFallV = 1.6f, kSway = 0.16f;   // (0.15 s: two voxels apart in the air)
                constexpr float kWaveAt = 4.1f, kWaveStep = 0.08f, kPassS = 1.4f, kHopS = 0.45f, kHopVox = 0.6f;
                // (TOUCHING -- user 2026-12-09: "remove the spaces between the loading voxels, they should be right next to
                //  each other"; was 1.5, half a voxel between -- then "seperate the loading voxels by 1mm": 1.01, a
                //  millimetre of the 10 cm voxel -- then "seperate the loading cubes by 1cm": 1.1. The row 1.95 m toward the
                //  camera: "move the loading boxes down an inch" -- 0.85 -> 1.95 m is ~95 px lower in the 2048 x 1152 take)
                // (...THEN "move the loading boxes up half an inch", the same day: 1.43 m -- 47 px higher, measured through the
                //  take's own camera)
                constexpr float kPitchVox = 1.1f, kTowardM = 1.43f;
                const float tb = tAll - kBarAt;
                const float vox = sA * VOXEL_M, hv = 0.5f * VOXEL_M;
                const Vec3 camFwd(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));   // (toward the camera)
                const float rowLen = (float(kAppleBarN - 1) * kPitchVox + 1.0f) * vox;
                for (int i = 0; i < kAppleBarN; ++i) {
                    const int slot = kDeckKitSlot0 + 8 + i;
                    const float land = kFallGap * float(i) + kFallS, left = land - tb;
                    if (tAll < 0.0f || tb < kFallGap * float(i)) {
                        world_.setFlyerInstance(slot, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
                        continue;
                    }
                    // WHITE FROM THE START (user 2026-12-09: "when the loading boxes fall, they fall in white. continue with the
                    // current wave animation ... have each box its own color. start with the color orange"): every voxel the lit
                    // (white) model all along -- the loading screen colours each as the load reaches it (splash.h barComposite);
                    // V2_APPLE_BAR_GREYFALL=1: the old dark grey fall, white at its first hop
                    static const bool kGreyFall = [] { const char *e = std::getenv("V2_APPLE_BAR_GREYFALL"); return e && *e == '1'; }();
                    const float litAt = kWaveAt + kWaveStep * float(i);   // (its hop in the first pass)
                    const bool lit = !kGreyFall || tb >= litAt + 0.5f * kHopS;
                    const int model = lit ? sBarModel[1 + i] : sBarModel[0];
                    const float yawRest = kVrCamYaw;
                    // its middle at rest, on the floor
                    const Vec3 restMid = foot + camFwd * kTowardM + camRight * (-0.5f * rowLen + (0.5f + kPitchVox * float(i)) * vox) +
                                         Vec3(0.0f, 0.5f * vox, 0.0f);
                    const float l = std::max(0.0f, left);
                    // (the sway and tumble settle over the last 0.7 s -- squared: the last of it a straight drop, square
                    //  beside the ones already down)
                    float fade = std::min(1.0f, l / 0.7f);
                    fade *= fade;
                    Vec3 mid = restMid + Vec3(0.0f, kFallV * l, 0.0f) + camRight * (kSway * std::sin(1.9f * l + 1.7f * float(i)) * fade) +
                               camFwd * (0.5f * kSway * std::sin(1.3f * l + 0.9f * float(i)) * fade);
                    float yaw = yawRest + 1.1f * l * fade, tip = 0.6f * std::sin(2.3f * l + float(i)) * fade;
                    // ITS HOP IN THIS PASS (left to right in the even ones, right to left in the odd): up kHopVox of a voxel
                    // and down, a quarter roll about the row on the way (never about the up: its corners would cut into
                    // its neighbours)
                    if (tb >= kWaveAt) {
                        const int pass = int(std::floor((tb - kWaveAt) / kPassS));
                        const int k = (pass & 1) == 0 ? i : kAppleBarN - 1 - i;
                        const float hopAt = kWaveAt + kPassS * float(pass) + kWaveStep * float(k);
                        if (tb >= hopAt && tb < hopAt + kHopS) {
                            const float u = (tb - hopAt) / kHopS;
                            mid.y += kHopVox * vox * std::sin(3.14159265f * u);
                            tip += 1.5707963f * (u * u * (3.0f - 2.0f * u));
                        }
                    }
                    float ry[9], mm[9];
                    vrYaw(yaw, ry);
                    const float ct = std::cos(tip), st = std::sin(tip);
                    const float rx[9] = {1.0f, 0.0f, 0.0f, 0.0f, ct, -st, 0.0f, st, ct};
                    for (int a = 0; a < 3; ++a)
                        for (int b = 0; b < 3; ++b) mm[a * 3 + b] = (ry[a * 3] * rx[b] + ry[a * 3 + 1] * rx[3 + b] + ry[a * 3 + 2] * rx[6 + b]) * sA;
                    const Vec3 o = vrMul(mm, Vec3(hv, hv, hv));
                    const Vec3 at = mid - o;
                    float mmN[9];   // (the rounded model is kAppleBarRoundN a side: its sub-voxels that much smaller)
                    for (int k = 0; k < 9; ++k) mmN[k] = mm[k] / float(kAppleBarRoundN);
                    world_.setFlyerInstance(slot, model, mmN, at.x, at.y, at.z, nullptr, true);
                    AppleBarPose &p = gAppleBarPose[i];   // (logged as the one-voxel cube it fills)
                    p.model = lit ? 1 : 0;
                    for (int k = 0; k < 9; ++k) p.m[k] = mm[k];
                    p.t[0] = at.x, p.t[1] = at.y, p.t[2] = at.z;
                }
            }
        }
        // THE CAMERA: from low, close and round to the side (kAppleSoloCam0*) to the loading screen's framing, eased over
        // kAppleSoloCamS -- an arc, a pull back and a rise at once; the eye on the apple's middle, a little lower at first
        {
            // (HELD ZOOMED OUT from the first frame -- user 2026-11-21: "keep the apple zoomed out even at the beggining...
            //  dont zoom out, keep it zoomed out... let the apple fall from the top of the screen"; kAppleSoloCamS > 0 brings
            //  the arc and pull back again)
            const float u = kAppleSoloCamS <= 0.0f || t < 0.0f ? 1.0f : ease(t / kAppleSoloCamS);
            const float az = kVrCamYaw + kAppleSoloCam0Az * (1.0f - u);
            const float dist = kAppleSoloCam0Dist + (kAppleSoloDistM - kAppleSoloCam0Dist) * u;
            const float rise = kAppleSoloCam0Rise + (kAppleSoloRise - kAppleSoloCam0Rise) * u;
            const Vec3 look = foot + Vec3(0.0f, (0.32f + 0.18f * u) * hM, 0.0f);
            if (!iconRoom()) {
                appleCamPos_ = look + Vec3(std::sin(az), 0.0f, std::cos(az)) * dist + Vec3(0.0f, dist * rise, 0.0f);
            } else {
                // ICON.BAT: THE LEFT DRAG TURNS THE CAMERA ROUND IT -- the room's own drag (mouseBody moves cineAzUser_ and
                // cineElevGoal_ while vrDrag_) taken as offsets from the take's framing; let go, it stays where you left it
                // (the turn and tilt kept in sIconAz / sIconEl -- "save view" writes them, a launch reads them back)
                static float sLastAz = 0.0f, sLastEl = 0.0f;
                static bool sInit = false;
                if (!sInit) {
                    sInit = true, sLastAz = cineAzUser_, sLastEl = cineElevGoal_;
                    // (THE SAVED VIEW'S SUN onto the clock, once the load's own --time is in -- iconViewLoad)
                    if (sIconViewTday >= 0.0f) clock_.tday = sIconViewTday;
                    if (sIconViewSunDir > -1e8f) clock_.azimuthBase = sIconViewSunDir;
                    if (sIconViewTday >= 0.0f || sIconViewSunDir > -1e8f) applySun(true), invalidate();
                }
                if (vrDrag_) sIconAz += cineAzUser_ - sLastAz, sIconEl += cineElevGoal_ - sLastEl;
                sLastAz = cineAzUser_, sLastEl = cineElevGoal_;
                sIconEl = std::clamp(sIconEl, 0.02f - std::atan(rise), 1.45f - std::atan(rise));   // (no tilt banked past the stops)
                const float el = std::clamp(std::atan(rise) + sIconEl, 0.02f, 1.45f), az2 = az + sIconAz;
                const float R = dist * std::sqrt(1.0f + rise * rise) * sIconZoom;   // (the wheel's zoom -- iconRoomWheel)
                appleCamPos_ = look + Vec3(std::sin(az2) * std::cos(el), std::sin(el), std::cos(az2) * std::cos(el)) * R;
            }
            appleCamDir_ = normalize(look - appleCamPos_);
            appleCamOn_ = vrCineDone_;
        }
        world_.flushFlyerInstances();
        (void)camRight;
        return;
    }
    // FROM WHITE AND TO WHITE: the exposure, from kAppleFlashGain times down to 1 and back up at the end (white before it starts)
    {
        float w = 1.0f;
        if (t >= 0.0f) {
            const float a = std::max(0.0f, 1.0f - t / kAppleFlashS), b = std::max(0.0f, (t - (loopS - kAppleFlashS)) / kAppleFlashS);
            w = std::max(a * a, b * b);
        }
        opt_.r.exposure *= 1.0f + (kAppleFlashGain - 1.0f) * w;
    }
    // THE CAMERA: straight on to the word from the side it reads from (its letters' +z), a little above, the whole word
    // and the apple in the frame at apple.bat's 30 degrees -- held still (the cinema's rig drifts round to its own angle)
    {
        const Vec3 toward(std::sin(kVrCamYaw), 0.0f, std::cos(kVrCamYaw));
        const Vec3 look = vrCamAnchor_;
        appleCamPos_ = look + toward * kAppleCamDistM + Vec3(0.0f, kAppleCamDistM * kAppleCamRise, 0.0f);
        appleCamDir_ = normalize(look - appleCamPos_);
        appleCamOn_ = vrCineDone_;
    }
    const float floorY = c.y + 0.012f;
    const float S = kAppleCellM / VOXEL_M;
    const float wordW = float(appleCols_) * kAppleCellM;
    const float dotX = (0.5f * float(appleDotCol2_) + 0.5f) * kAppleCellM - 0.5f * wordW;   // (the dot's middle, from the word's)
    const int n = int(appleLetters_.size());
    const float tApple = kAppleFirstLand + float(std::max(0, n - 1)) * kAppleLetterGap + kAppleAfterWord;
    // ONE BODY: its model, scaled by (sxz, sy, sxz) times `scale` about its foot's middle, turned `yaw`, that foot at `foot`
    auto put = [&](int slot, int model, int sx, int sz, float scale, float yaw, float sy, float sxz, const Vec3 &foot) {
        float r[9], m[9];
        vrYaw(yaw, r);
        const float k[3] = {scale * sxz, scale * sy, scale * sxz};
        for (int i = 0; i < 9; ++i) m[i] = r[i] * k[i % 3];
        const Vec3 o = vrMul(m, Vec3(0.5f * float(sx) * VOXEL_M, 0.0f, 0.5f * float(sz) * VOXEL_M));
        world_.setFlyerInstance(slot, model, m, foot.x - o.x, foot.y - o.y, foot.z - o.z, nullptr, true);
    };
    for (int i = 0; i < n; ++i) {
        const AppleLetter &L = appleLetters_[size_t(i)];
        const float land = kAppleFirstLand + float(i) * kAppleLetterGap;
        float since = -1.0f, touch = -1.0f;
        float y = t < 0.0f ? kAppleLetterDropM + 20.0f : appleDropY(t, land, kAppleLetterDropM, kAppleLetterE, &since, &touch);
        float sy = 1.0f, sxz = 1.0f;
        if (t >= 0.0f) appleSquash(since, touch, &sy, &sxz);
        const float midX = (float(L.col0) + 0.5f * float(L.sx) / S) * kAppleCellM - 0.5f * wordW;
        // THE RIPPLE when the apple lands: a hop out from the i, later and lower the further a letter stands from it
        if (t >= tApple) {
            const float dist = std::fabs(midX - dotX), u = (t - tApple - 0.03f * dist) / 0.34f;
            if (u > 0.0f && u < 1.0f) y += 0.42f * std::exp(-dist / 9.0f) * std::sin(3.14159265f * u);
        }
        put(kDeckKitSlot0 + i, L.model, L.sx, L.sz, S, kVrCamYaw, sy, sxz, c + camRight * midX + Vec3(0.0f, floorY - c.y + y, 0.0f));
        // ...ITS DUST: white puffs round its foot the frame it first lands
        if (tWas >= 0.0f && tWas < land && t >= land)
            particles_.groundDust(c + camRight * midX + Vec3(0.0f, floorY - c.y, 0.0f), simMs_, 6, 0.4f * float(L.sx) * VOXEL_M * S);
    }
    // THE APPLE, the i's dot: as wide as the dot was (five cells), its foot just over the stem
    {
        const float wide = float(std::max(appleSx_, appleSz_)) * VOXEL_M;
        const float sA = 5.0f * kAppleCellM / std::max(0.05f, wide);
        const float restY = floorY + float(appleRows_ - appleStemRow_) * kAppleCellM + kAppleDotGapM;
        float since = -1.0f, touch = -1.0f;
        // (before the take, AT ITS REST under the white: the cinema takes it to follow then -- parked high, it is let go)
        float y = t < 0.0f ? 0.0f : appleDropY(t, tApple, kAppleAppleDropM, kAppleAppleE, &since, &touch);
        float sy = 1.0f, sxz = 1.0f;
        if (t >= 0.0f) appleSquash(since, touch, &sy, &sxz);
        // THE SPIN: none falling; at the touch a whip (kAppleSpin0 turns a second) easing down to the loading screen's turn
        constexpr float kTau = 6.2831853f;
        float spin = 0.0f;
        if (since >= 0.0f)
            spin = kTau * (kAppleSpinEnd * since + (kAppleSpin0 - kAppleSpinEnd) / kAppleSpinK * (1.0f - std::exp(-kAppleSpinK * since)));
        // ...AND IT HOVERS once it has settled: a slow rise and fall, eased in
        if (since > 1.0f) {
            const float in = std::min(1.0f, (since - 1.0f) / 1.2f);
            y += in * in * (0.10f + 0.07f * std::sin(kTau * 0.32f * (since - 1.0f) - 1.5707963f));
        }
        put(kBunnySlot0, appleModel_, appleSx_, appleSz_, sA, kVrCamYaw + spin, sy, sxz,
            c + camRight * dotX + Vec3(0.0f, restY - c.y + y, 0.0f));
    }
    world_.flushFlyerInstances();
}

// ---------------------------------------------------------------------------------------------------------------------
// THE BITES FLY TO THE MOUTH (user 2026-12-03: "ON THE EATING animations, can you have the voxels fly to the players mouth,
// in the same why the voxels fly when creating an object on the crafting bench"): a food's bite strip (HeldItem::biteFrame,
// kEatFrames frames, each a few voxels fewer) used to just lose them; now each voxel a frame takes off is flown, the
// bench's way -- a 1-voxel model of its colour, eased, on a little arc -- from where it sat on the food to just under the
// eye, shrinking as it goes, and gone into the mouth. The crumb the last frame keeps goes with the swallow.
// Its flights ride the camera (kept in the eye's own frame), so walking while eating does not leave them behind. In the
// bench's and the barrel's shared voxel slots, the middle of them (the barrel builds from the bottom, the bench from the
// top). Every food's strip is worked out once, from its own file (Tool::path), on its first bite.
// (globals made on first use: a blink reload runs no new global's initialiser)
extern Vec3 gViewPos, gViewDir;   // the camera as last drawn (platform/app_frame.cpp)
struct BiteVox { int x = 0, y = 0, z = 0, model = -1; };
struct BiteFood { int sx = 0, sy = 0, sz = 0; std::vector<std::vector<BiteVox>> gone; };   // gone[f]: what frame f takes off; [kEatFrames]: the crumb
struct BiteFlight { Vec3 a, r, u, f; int model = -1; double t0 = 0.0; float dur = 0.3f, lift = 0.0f; };   // (the first cut's: unused)
struct BiteFlightS { Vec3 a, r, u, f; int model = -1; double t0 = 0.0; float dur = 0.3f, lift = 0.0f; int slot = -1; };   // (+ its kept slot)
extern int gHeldMaskSlot0, gHeldMaskSlots;   // world/world_bands.cpp -- the bites drawn as the hand is
// ONE SLOT A BITE, ITS WHOLE FLIGHT (user 2026-12-03: "they seem to change color"): the flights were packed into the first n
// slots each frame, so as one landed every later one moved down a slot -- a slot jumping to another voxel of another colour,
// and the upscaler's history carrying the old colour onto the new one. Now each takes a free slot at launch, round the
// band (gBiteNext), and keeps it until it is home
uint8_t gBiteSlotUsed[160] = {};
int gBiteNext = 0;
std::unordered_map<std::string, BiteFood> *gBiteFoods = nullptr;
std::vector<BiteFlight> *gBiteFlights = nullptr;   // (the first cut's: unused)
std::vector<BiteFlightS> *gBiteFlightsS = nullptr;
std::unordered_map<uint32_t, int> *gBiteColour = nullptr;
int gBiteShown = 0, gBiteTool = -2, gBiteLastF = 0;
bool gBiteWasEating = false;
constexpr int kBiteSlots = 160;
constexpr int kBiteSlot0 = kBarrelVoxSlot0 + 120;   // (the middle of the 400 -- see above)

static const BiteFood *biteFoodOf(World &world, const Tool &t) {
    if (!gBiteFoods) gBiteFoods = new std::unordered_map<std::string, BiteFood>();
    if (!gBiteColour) gBiteColour = new std::unordered_map<uint32_t, int>();
    auto it = gBiteFoods->find(t.path);
    if (it != gBiteFoods->end()) return it->second.gone.empty() ? nullptr : &it->second;
    BiteFood bf;
    VoxModel m;
    std::string err;
    if (voxLoadRef(t.path, &m, &err)) {
        std::vector<VoxAsset> fr;
        for (int f = 0; f < kEatFrames; ++f) fr.push_back(toWorldWhole(HeldItem::biteFrame(m, f)));
        bool same = true;
        for (const VoxAsset &A : fr) same = same && A.sx == fr[0].sx && A.sy == fr[0].sy && A.sz == fr[0].sz && A.a.size() == fr[0].a.size();
        if (same && fr[0].sx > 0) {
            bf.sx = fr[0].sx, bf.sy = fr[0].sy, bf.sz = fr[0].sz;
            bf.gone.assign(size_t(kEatFrames) + 1, {});
            auto colourOf = [&](uint8_t e) {
                const std::array<uint8_t, 4> &c = m.pal[size_t(e) - 1];
                const uint32_t key = uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16;
                auto ci = gBiteColour->find(key);
                if (ci != gBiteColour->end()) return ci->second;
                VoxModel one;
                one.sx = one.sy = one.sz = 1;
                one.m.assign(1, uint8_t(1));
                one.pal[0] = c;
                int a = 0, b = 0, cc = 0;
                const int id = world.addFlyerModel(one, "bite voxel", &a, &b, &cc, false, 0, true);
                gBiteColour->emplace(key, id);
                return id;
            };
            const int sx = bf.sx, sz = bf.sz;
            auto push = [&](std::vector<BiteVox> &to, size_t q, uint8_t e) {
                BiteVox v;
                v.x = int(q % size_t(sx)), v.z = int((q / size_t(sx)) % size_t(sz)), v.y = int(q / (size_t(sx) * size_t(sz)));
                v.model = colourOf(e);
                if (v.model >= 0) to.push_back(v);
            };
            for (int f = 1; f < kEatFrames; ++f)
                for (size_t q = 0; q < fr[size_t(f)].a.size(); ++q)
                    if (fr[size_t(f) - 1].a[q] && !fr[size_t(f)].a[q]) push(bf.gone[size_t(f)], q, fr[size_t(f) - 1].a[q]);
            const VoxAsset &last = fr[size_t(kEatFrames) - 1];
            for (size_t q = 0; q < last.a.size(); ++q)
                if (last.a[q]) push(bf.gone[size_t(kEatFrames)], q, last.a[q]);
            // ...AND THEIR COLOUR TABLES (user 2026-12-03: "the steak voxels are still turning a different color then the
            // steak"): the palette is full, so each bite colour is a PRIVATE id in its model's own table -- and a model made
            // in play has none until assignModelTables hands it one: the steak's reds and pinks all read id 251 out of the
            // wood's table, a brown (117,64,48), measured with --pal-probe bite. The bench does the same after its models
            world.assignModelTables();
        }
    }
    std::printf("v2: bites of %s: %s%c", t.path.c_str(), bf.gone.empty() ? ("not flown -- " + err).c_str() : "flown to the mouth", 10);
    auto ins = gBiteFoods->emplace(t.path, std::move(bf)).first;
    return ins->second.gone.empty() ? nullptr : &ins->second;
}

void tickBiteFlights(World &world, const HeldItem &held, const HeldXform &hx, double nowMs) {
    if (!gBiteFlightsS) gBiteFlightsS = new std::vector<BiteFlightS>();
    // TEST (V2_TEST_EAT=N, headless only -- nothing without it): from this tick's N-th call the raw steak is put in the hand
    // and eaten, bite after bite, with no input -- so a --shot can catch the bites in flight
    static int sTestFrames = 0;
    static const int kTestEat = std::getenv("V2_TEST_EAT") ? std::atoi(std::getenv("V2_TEST_EAT")) : 0;
    if (kTestEat > 0 && ++sTestFrames >= kTestEat) {
        HeldItem &h = const_cast<HeldItem &>(held);
        for (int i = 0; i < h.count(); ++i)
            if (h.tool(i).name && std::string(h.tool(i).name) == "steak") {
                if (!h.tool(i).carried) h.give(i);
                if (h.selected() != i) h.select(i);
                if (h.drawnTool() == i) h.wantEat(true, nowMs);
                break;
            }
    }
    // THE EYE'S OWN FRAME (gViewPos / gViewDir: the camera as drawn this frame)
    const Vec3 vf = gViewDir;
    Vec3 vr = cross(vf, Vec3(0.0f, 1.0f, 0.0f));
    vr = vr * (1.0f / std::max(1e-4f, std::sqrt(dot(vr, vr))));
    const Vec3 vu = cross(vr, vf);
    const Vec3 eye = gViewPos;
    auto toEye = [&](const Vec3 &w) { return Vec3(dot(w, vr), dot(w, vu), dot(w, vf)); };
    auto fromEye = [&](const Vec3 &l) { return vr * l.x + vu * l.y + vf * l.z; };

    const int ti = held.ready() ? held.drawnTool() : -1;
    const Tool *t = ti >= 0 ? &held.tool(ti) : nullptr;
    const bool eating = t && t->food && held.eating() && hx.show;
    int F = 0;
    if (eating) F = std::min(kEatFrames - 1, int(held.eatProgress() * float(kEatFrames - 1) + 0.5f));
    auto launch = [&](const BiteFood &bf, const std::vector<BiteVox> &vox) {
        const Vec3 colX(hx.m[0], hx.m[3], hx.m[6]), colY(hx.m[1], hx.m[4], hx.m[7]), colZ(hx.m[2], hx.m[5], hx.m[8]);
        const Vec3 base(hx.tx, hx.ty, hx.tz);
        const size_t room = size_t(std::max(0, kBiteSlots - int(gBiteFlightsS->size())));
        const size_t step = vox.size() > room && room > 0 ? (vox.size() + room - 1) / room : 1;   // (too many: an even share)
        for (size_t k = 0; k < vox.size() && room > 0; k += step) {
            const BiteVox &v = vox[k];
            BiteFlightS fl;
            fl.a = toEye(base + colX * (float(v.x) + 0.5f) + colY * (float(v.y) + 0.5f) + colZ * (float(v.z) + 0.5f) - eye);
            fl.r = toEye(colX), fl.u = toEye(colY), fl.f = toEye(colZ);   // (the food's own axes, a held voxel long)
            fl.model = v.model;
            const float h = std::sin(float(k) * 12.9898f + float(v.x * 7 + v.y * 3 + v.z) * 0.37f) * 43758.5453f;
            const float j = h - std::floor(h);
            fl.t0 = nowMs, fl.dur = 0.26f + 0.12f * j, fl.lift = 0.015f + 0.03f * j;
            for (int c = 0; c < kBiteSlots && fl.slot < 0; ++c) {
                const int sl = (gBiteNext + c) % kBiteSlots;
                if (!gBiteSlotUsed[sl]) fl.slot = sl, gBiteSlotUsed[sl] = 1, gBiteNext = (sl + 1) % kBiteSlots;
            }
            if (fl.slot >= 0) gBiteFlightsS->push_back(fl);
        }
        (void)bf;
    };
    if (eating) {
        const BiteFood *bf = biteFoodOf(world, *t);
        if (bf && bf->sx == t->sx && bf->sy == t->sy && bf->sz == t->sz) {
            if (!gBiteWasEating || gBiteTool != ti || F < gBiteLastF) gBiteLastF = 0;   // (a fresh bite)
            for (int f = gBiteLastF + 1; f <= F; ++f) launch(*bf, bf->gone[size_t(f)]);
        }
        gBiteLastF = F, gBiteTool = ti;
    } else if (gBiteWasEating && gBiteLastF >= kEatFrames - 1 && gBiteTool >= 0 && gBiteTool < held.count()) {
        // ...THE SWALLOW: the crumb the last frame kept goes too (lastHeld_ still holds where it was)
        const Tool &was = held.tool(gBiteTool);
        if (const BiteFood *bf = was.food ? biteFoodOf(world, was) : nullptr) launch(*bf, bf->gone[size_t(kEatFrames)]);
        gBiteLastF = 0;
    }
    gBiteWasEating = eating;

    // THE FLIGHTS: eased in (drawn in, quicker as it goes), a little arc, shrinking to a third -- to the mouth, a hand under
    // the eye and just in front of it (off the bottom of the screen: it goes in where you cannot see)
    // (THE HAND IS DRAWN AT THE WORLD'S SCALE, a metre out -- a held voxel is a 10 cm one: flown to a real mouth 9 cm off
    //  the eye they filled the screen, "how big are these red pixels". So the mouth is off the bottom of the screen at the
    //  hand's own distance)
    const Vec3 mouth(0.0f, -0.42f, 0.36f);
    int n = 0;
    if (gBarrelVoxShown != 0) gBiteFlightsS->clear();   // (the barrel is building in these slots)
    gHeldMaskSlot0 = kBiteSlot0, gHeldMaskSlots = kBiteSlots;   // (drawn as the hand is -- see gHeldMaskSlot0)
    size_t keep = 0;
    for (size_t i = 0; i < gBiteFlightsS->size(); ++i) {
        const BiteFlightS &fl = (*gBiteFlightsS)[i];
        const float e0 = float((nowMs - fl.t0) * 0.001) / fl.dur;
        if (e0 >= 1.0f || fl.model < 0 || fl.slot < 0) {   // home: its slot out, and free
            if (fl.slot >= 0) {
                world.publishProp(kBiteSlot0 + fl.slot, false, 0, 1, 1, 1, eye, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
                gBiteSlotUsed[fl.slot] = 0;
                ++n;
            }
            continue;
        }
        (*gBiteFlightsS)[keep++] = fl;
        const float e = std::clamp(e0, 0.0f, 1.0f);
        const float ee = e * e * (3.0f - 2.0f * e);   // (smooth)
        const Vec3 l = fl.a * (1.0f - ee) + mouth * ee + Vec3(0.0f, fl.lift * std::sin(3.1415927f * e), 0.0f);
        const float k = 1.0f / VOXEL_M;   // (the food's own size the whole way -- user 2026-12-03: "dont shrink the eaten food voxels"; shrank to a fifth before)   // (publishProp's voxel is VOXEL_M: the food's own size, shrinking)
        world.publishProp(kBiteSlot0 + fl.slot, true, fl.model, 1, 1, 1, eye + fromEye(l), fromEye(fl.r) * k, fromEye(fl.u) * k,
                          fromEye(fl.f) * k, false);
        ++n;
    }
    gBiteFlightsS->resize(keep);
    // (from before the slots were kept: any left drawn by the packed way, out once)
    if (gBiteShown > 0 && n == 0)
        for (int j = 0; j < kBiteSlots; ++j)
            if (!gBiteSlotUsed[j]) world.publishProp(kBiteSlot0 + j, false, 0, 1, 1, 1, eye, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    if (gBiteFlightsS->empty()) gHeldMaskSlots = 0;   // (none up: the bench's and barrel's flights there are the world's again)
    if (n > 0 || gBiteShown > 0) world.flushFlyerInstances();
    gBiteShown = gBiteFlightsS->empty() ? 0 : n;
}

}  // namespace v2
