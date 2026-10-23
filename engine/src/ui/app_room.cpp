// ---------------------------------------------------------------------------
// app_room.cpp -- the BODIES of the ForestApp methods declared in ui/app_room.inl.
//
// The class is still declared in platform/app.h with ui/app_room.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "world/plantgen.h"   // the crops -- generateWheat

namespace v2 {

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
        {"assault rifle", {0.0150f, 0.145f, 0.338f, 0.000f}},
        // THE HUNTING RIFLE'S, the user's bake off the [K] card (2026-09-29),
        // with the fifth number -- `along` -- they asked for to slide it down
        // the gun's length.
        {"hunting rifle", {0.0110f, -0.185f, -0.102f, 0.000f, -0.624f}},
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
        {"pistol", {0.0150f, 0.028f, 0.272f, 0.000f}},
        // THE PENCIL'S, the user's bake off the [K] card (2026-10-12)
        {"pencil", {0.0110f, 0.187f, 0.329f, 0.000f, 0.000f}},
    };
    return t;
}

void ForestApp::setStackBadge() {
    V2Holo &h = tracer_.holo[kHoloHand];
    h = V2Holo{};
    // NOTHING IN THE ROOM. The panel owns the screen there and a number
    // hanging in front of it is the hand intruding on a menu.
    if (pauseOpen_ || menuOpen_ || cinema_ || !held_.ready() || !held_.shown) return;
    // ...NOR IN THE OUTSIDE VIEWS (user 2026-10-14: "remove the stack count from the hand held items in 3rd person"):
    // F5's behind and front views show the body holding the item -- the count is first person's only
    if (view_ != 0) return;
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
static constexpr int kShown = 4;
static const int kShownId[kShown] = {1, 2, 3, 5};   // fps, fullscreen, crosshair, coords+compass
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
        V2Glass &glass = tracer_.glass[r];
        glass.c = float3(gc.x, gc.y, gc.z);
        glass.n = float(n);
        glass.right = float3(rr.x, rr.y, rr.z);
        glass.up = float3(uu.x, uu.y, uu.z);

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
            for (const KeyLine &l : kKeyList) shownLines += l.dev ? 0 : 1;
            const float listTop = 0.5f * float(shownLines) * 9.0f * keyCellM;
            // THE LONGEST KEY SHOWN, one space off the '=' (keybinds.h keyLead) -- a line waiting for its key
            // ("press a key") does not move the list
            int longest = 0;
            for (const KeyLine &l : kKeyList)
                if (!l.dev)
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
    holoSetWord(tracer_.holo[b], word, float3(mid.x, mid.y, mid.z),
                float3(rt.x, rt.y, rt.z), float3(up.x, up.y, up.z),
                World::kBtnLabelCellM, tint);
}

void ForestApp::standOnDeck() {
    const Vec3 c = World::stageCentre();
    // A COUPLE OF METRES OFF EACH OF THE TWO NEAR CORNERS, which is what
    // gives the three-quarter view a gizmo needs: at yaw 0 the Z arrow
    // points straight at the eye and cannot be dragged at all.
    // 4.5 since 2026-10-23 (was 2.35): the deck is 11.3 m now and a tree stands on it, whose crown reaches metres out
    const float back = 4.5f;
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

void ForestApp::stageSubject() {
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
    // THE TREES, NOT THE TOUCAN (user 2026-10-23): the editor is not entered, so its toucan, its handles and its keys
    // stay down (AssetEdit::on false); its publish with nothing on clears its slots, then the tree takes the first
    deckTrees_ = trees_.modelsLoading() ? std::vector<TreeStream::DeckTree>{} : trees_.deckTrees();
    if (deckTree_ >= int(deckTrees_.size())) deckTree_ = 0;
    std::printf("v2: asset editor -- %zu trees on the deck (, and . to step)\n", deckTrees_.size());
    edit_.publish(world_, kBunnySlot0);
    publishDeckTree();
    // ...and the eye on it: a tree is tall, so the aim is a third of the way up it (at most 6 m) rather than its foot
    if (!deckTrees_.empty())
        lookAt(Vec3(c.x, c.y + std::min(6.0f, 0.33f * deckTrees_[size_t(deckTree_)].hM), c.z));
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
void ForestApp::publishDeckTree() {
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // (the deck can open before the boot's tree models are in -- --stage, or [I] in the first seconds: take them then)
    if (deckTrees_.empty() && !trees_.modelsLoading()) {
        deckTrees_ = trees_.deckTrees();
        if (deckTree_ >= int(deckTrees_.size())) deckTree_ = 0;
    }
    if (deckTrees_.empty()) return;
    const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
    const Vec3 c = World::stageCentre();
    world_.setFlyerInstance(kBunnySlot0, t.model, kI, c.x - 0.5f * float(t.sx) * VOXEL_M, c.y,
                            c.z - 0.5f * float(t.sz) * VOXEL_M, nullptr, true);
    world_.flushFlyerInstances();
}

// [,] the tree before, [.] the next, round the list
bool ForestApp::deckTreeKey(const Falcor::KeyboardEvent &e) {
    if (e.type != Falcor::KeyboardEvent::Type::KeyPressed) return false;
    const int d = e.key == Falcor::Input::Key::Comma ? -1 : e.key == Falcor::Input::Key::Period ? 1 : 0;
    if (d == 0) return false;
    const int n = int(deckTrees_.size());
    if (n == 0) return true;
    deckTree_ = (deckTree_ + d + n) % n;
    const TreeStream::DeckTree &t = deckTrees_[size_t(deckTree_)];
    std::printf("v2: deck tree %d/%d -- %s, %.1f m\n", deckTree_ + 1, n, t.name, double(t.hM));
    publishDeckTree();
    return true;
}

void ForestApp::leaveStage() {
    edit_.leave();
    birds_.unstage();
    world_.setStage(false);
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
    if (rifleTool_ >= 0) {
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
    if (!on) escRung_ = 0;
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
}

auto ForestApp::panelButtonAt(int b) const -> Vec3 {
    // -- THE FOURTH IS NOT ON THE ROW (user 2026-09-21: "put it under the
    //    back green sphere").
    //
    //    So it is button 1's own column, dropped by one spacing along the
    //    panel's up. Written off panelButtonAt(1) rather than off panelAt_
    //    so it cannot drift from the button it is under -- the same reason
    //    this function exists at all.
    if (b == 3) return panelButtonAt(1) - panelUp_ * World::kBtnDropM;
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
    // FLYING, THE DECK HAS NO FENCE (user 2026-10-23: "let me fly outside of the grid platform") -- round a tree, under
    // the deck, anywhere. Flight off puts the walker back on it: the fence below takes the nearest point of the deck, and
    // a body below the floor is lifted onto it, so landing off the edge is never a fall into nothing.
    if (player_.fly) return;
    const float r = 0.32f;   // shoulders -- clampToRoom's number
    Vec3 p = player_.pos;
    p.x = clampf(p.x, World::stageMinX() + r, World::stageMaxX() - r);
    p.z = clampf(p.z, World::stageMinZ() + r, World::stageMaxZ() - r);
    const float floorY = World::stageFloorY();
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
    } else {
        // ...and their words go with them: a hidden panel leaves no label
        // hanging in the air (slots 0..kButtonSlots-1 are the panel's alone)
        for (int b = 0; b < kButtonSlots; ++b) tracer_.holo[b] = V2Holo{};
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
            V2Holo &h = tracer_.holo[b];
            if (h.cell > 0.0f) h.org = float3(h.org.x + dl.x, h.org.y + dl.y, h.org.z + dl.z);
        }
    world_.publishButtons(show, at, panelRight_, panelUp_, panelInto_);
}

void ForestApp::setCraftOpen(bool on) {
    if (on == craftOpen_) return;
    craftOpen_ = on;
    if (on) toolSfx_.menuOpened();   // (user 2026-10-13: the 8-bit bonus chime as the crafting grid comes up -- this menu only)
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
        if (featherTool_ >= 0 && held_.ready()) {
            held_.give(featherTool_);
            held_.select(featherTool_);
        }
    } else {
        // ...and the hand gets back what it held
        if (featherTool_ >= 0 && held_.ready()) {
            if (craftPrevTool_ >= 0 && craftPrevTool_ != featherTool_) held_.select(craftPrevTool_);
            held_.stow(featherTool_);
        }
        craftPrevTool_ = -1;
    }
    tickCraft(0.0f);
}

// THE TORCH (see torchModels_): torch.vox is a stick and a five-frame flame on one shape. The shape with several
// pieces is the animation; every other piece stands in each frame. One box round all of them, so the frames line up.
// Its ORANGE is the sparks' own voxel -- a forced colour (World::forceModelColour), off the list again once the
// frames are in so no later model of the same colour catches it.
void ForestApp::loadTorch() {
    torchModels_.clear();
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(v2::asset("source/wip/technology/torch.vox"), &raw, &sc, &err) || sc.pieces.empty()) {
        std::fprintf(stderr, "v2: torch: torch.vox %s -- no torch in the left hand%s", err.c_str(), "\n");
        return;
    }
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
    if (hi[0] < lo[0]) return;
    if (frames.empty()) frames.push_back(nullptr);
    // ORANGE: a hue of 20-45 degrees, saturated and bright -- the flame's (252, 171, 62), not the stick's browns
    const size_t forcedWas = world_.forcedColour_.size();
    const uint8_t spark = world_.behaviourMtl(0);
    for (const auto &c : sc.pal) {
        const int r = c[0], g = c[1], b = c[2];
        const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
        if (mx != r || mx - mn < 1) continue;
        const float hue = 60.0f * float(g - b) / float(mx - mn), sat = float(mx - mn) / float(mx);
        if (hue >= 20.0f && hue <= 45.0f && sat >= 0.5f && mx >= 180) world_.forceModelColour(c[0], c[1], c[2], spark);
    }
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
        const int m = world_.addHeldVox(mo, "torch.vox frame " + std::to_string(f), &torchSx_, &torchSy_, &torchSz_, 0);
        if (m >= 0) torchModels_.push_back(m);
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
static bool campfireCookFrame(const VoxModel &fire, const VoxModel &steak, uint32_t seed, VoxModel *out) {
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
    if (!flameId) return false;
    int zLog = -1;   // the top of the logs
    for (int z = 0; z < sz; ++z)
        for (int y = 0; y < sy; ++y)
            for (int x = 0; x < sx; ++x) {
                const uint8_t v = at(x, y, z);
                if (v && !flame[v]) zLog = std::max(zLog, z);
            }
    const int zS = std::min(zLog + 2, sz - 3);
    if (zS < 1 || steak.sx > sx || steak.sy > sy) return false;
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
    const int x0 = (sx - steak.sx) / 2, y0 = (sy - steak.sy) / 2;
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
                if (!at(x, y, zS - 1)) at(x, y, zS - 1) = flameId;   // the sheet under it
                continue;
            }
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
    const bool on = isNight() && !world_.levelOn();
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
    world_.nightEyes(kMarchSlot0, kMarchSlots, pos_, kNightEyeAnimals, &eyes);
    world_.nightEyes(kBunnySlot0, kBunnySlots, pos_, kNightEyeAnimals, &eyes);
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
                const int mk = bunnies_.marchKindAt(e.slot - kMarchSlot0);
                redEye = mk == kMarchWolf || mk == kMarchWolfPup;
            }
            const float sc = e.size / VOXEL_M;   // (a cube half a voxel across, by the instance's own scale)
            world_.publishProp(slot, true, nightEyeModel_[redEye ? 1 : 0], 1, 1, 1, e.eye[k], Vec3(sc, 0, 0), Vec3(0, sc, 0), Vec3(0, 0, sc),
                               false);
        }
    world_.flushFlyerInstances();
    nightEyesShown_ = true;
}

void ForestApp::loadCampfires() {
    std::vector<VoxModel> fr;
    if (!campfireFrames(&fr)) return;
    const size_t forcedWas = world_.forcedColour_.size();
    for (size_t f = 0; f < fr.size(); ++f) {
        campfireFlameIsSpark(world_, fr[f]);   // (each frame's flame: one may wear an orange another does not)
        const int m = world_.addFlyerModel(fr[f], "campfire frame " + std::to_string(f), &campSx_, &campSy_, &campSz_, false, 0);
        if (m >= 0) campfireModels_.push_back(m);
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
            }
        if (campfireCookModels_.size() != campfireModels_.size()) campfireCookModels_.clear();
    }
    const size_t sparkN = world_.forcedColour_.size() - forcedWas;
    world_.forcedColour_.resize(forcedWas);
    std::printf("  campfire %zu (+%zu with a steak) flame frames at 24 fps, %d x %d x %d, %zu orange(s) = spark material %u%c",
                campfireModels_.size(), campfireCookModels_.size(), campSx_, campSy_, campSz_, sparkN, unsigned(world_.behaviourMtl(0)), 10);
}

bool ForestApp::placeCampfire() {
    const int t = held_.selected();
    if (t < 0 || t >= held_.count() || std::string(held_.tool(t).name) != "campfire" || !held_.tool(t).carried) return false;
    if (campfireModels_.empty()) return false;
    const Vec3 eye = player_.eyePosition(), dir = forward();
    const Swing sw = swingRay(wideWalkWorld(8.0f), eye, dir);
    if (!sw.hit || sw.kind != Swing::Ground) {
        parrotNote_ = "aim at the ground to set the campfire down";
        parrotNoteAtMs_ = simMs_;
        return true;   // (the click was the campfire's, even refused)
    }
    Campfire c;
    c.wx = (clip_.ok ? clip_.originX : 0.0) + double(sw.point.x);
    c.wz = (clip_.ok ? clip_.originZ : 0.0) + double(sw.point.z);
    c.y = walkGroundM(walkWorld(), sw.point.x, sw.point.z);   // ON the ground: nothing floats
    c.turn = int(std::lround(yaw_ / 90.0f)) & 3;              // squared to the way you face
    if (int(campfires_.size()) >= kCampfireSlots) campfires_.erase(campfires_.begin());   // (the oldest goes out)
    campfires_.push_back(c);
    held_.stow(t);   // used up: craft another for the next one
    for (int i = 0; i < held_.count(); ++i)
        if (held_.tool(i).bare >= 0) held_.select(i);
    campFrame_ = -1;   // (drawn this frame)
    std::printf("v2: campfire set down at world (%.1f, %.1f, %.1f) -- %zu burning%c", c.wx, double(c.y), c.wz, campfires_.size(), 10);
    std::fflush(stdout);
    return true;
}

void ForestApp::tickCampfires() {
    if (campfireModels_.empty()) return;
    // A STEAK DONE (user 2026-10-15: "after the raw steak has been on the fire for 10 seconds, have it turn into the
    // cooked steak. have the cooked steak levitate over the fire just like a dropped item ... the player obsorbs it just
    // like when the player absorbes chunks"): off the fire, and a cooked steak pops up out of it as a DROP -- it hovers
    // and bobs over the flames, and comes to you on the drops' own absorb (kPickupM) when you are near
    for (Campfire &c : campfires_) {
        if (!c.steak || simMs_ - c.steakAtMs < kSteakCookMs) continue;
        c.steak = false;
        campFrame_ = -1;   // (the plain fire again, this frame)
        if (cookedSteakTool_ < 0) continue;
        const Tool &st = held_.tool(cookedSteakTool_);
        if (st.models.empty()) continue;
        const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
        const float top = c.y + float(campSy_) * VOXEL_M - VOXEL_M;   // the fire's top
        drops_.popUp(cookedSteakTool_, st.models[0], st.sx, st.sy, st.sz, Vec3(float(c.wx - ox), top, float(c.wz - oz)),
                     top - 0.55f);   // (its hover, kDropHoverM over this: ~35 cm over the flames)
        toolSfx_.uiHover();
        std::printf("v2: a steak cooked on the campfire at world (%.1f, %.1f)%c", c.wx, c.wz, 10);
        std::fflush(stdout);
    }
    const int n = int(campfires_.size());
    const int f = int(std::fmod(simMs_ / kCampFrameMs, double(campfireModels_.size())));
    const int fc = int(std::fmod(simMs_ / kCampCookFrameMs, double(campfireModels_.size())));   // (a steak on it)
    if (f + 1000 * fc == campFrame_ && n == campShown_) return;   // (nothing new to draw: a flush a slot is a frame's cost)
    campFrame_ = f + 1000 * fc;
    static const float kC[4] = {1, 0, -1, 0}, kS[4] = {0, 1, 0, -1};
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (int i = 0; i < kCampfireSlots; ++i) {
        if (i < n) {
            const Campfire &c = campfires_[size_t(i)];
            const Vec3 r(kC[c.turn], 0.0f, kS[c.turn]), u(0.0f, 1.0f, 0.0f), in(-kS[c.turn], 0.0f, kC[c.turn]);
            // its bottom row ONE VOXEL into the ground, so no rounding shows daylight under the logs
            const Vec3 mid(float(c.wx - ox), c.y + 0.5f * float(campSy_) * VOXEL_M - VOXEL_M, float(c.wz - oz));
            const int model = c.steak && !campfireCookModels_.empty() ? campfireCookModels_[size_t(fc)] : campfireModels_[size_t(f)];
            world_.publishProp(kCampfireSlot0 + i, true, model, campSx_, campSy_, campSz_, mid, r, u, in);
        } else if (i < campShown_) {
            world_.publishProp(kCampfireSlot0 + i, false, campfireModels_[0], campSx_, campSy_, campSz_, pos_, Vec3(1, 0, 0),
                               Vec3(0, 1, 0), Vec3(0, 0, 1));
        }
    }
    campShown_ = n;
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
    if (cropModel_[0] < 0 || !clip_.ok || !trees_.ok) return;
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
    for (int i = 0; i < kCropSlots && (i < n || i < cropShown_); ++i) {
        if (i < n) {
            const Crop &c = crops_[size_t(i)];
            const int k = c.model;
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
    const int tool = veg == TreeStream::kVegOnion ? onionTool_ : carrotTool_;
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
    std::printf("v2: pulled up %s at (%.1f, %.1f, %.1f)%c", veg == TreeStream::kVegOnion ? "an onion" : "a carrot", at.x, at.y,
                at.z, 10);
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
    const int i = campfireUnderCrosshair(4.0f);
    if (i < 0) return false;
    rmbUsed_ = true;   // (the press is the fire's -- no bite)
    if (campfires_[size_t(i)].steak) {
        parrotNote_ = "there is already a steak on the fire";
        parrotNoteAtMs_ = simMs_;
        return true;
    }
    if (held_.consumeSelected() < 0) return true;
    campfires_[size_t(i)].steak = true;
    campfires_[size_t(i)].steakAtMs = simMs_;
    campFrame_ = -1;
    toolSfx_.uiHover();
    std::printf("v2: steak on campfire %d%c", i, 10);
    std::fflush(stdout);
    return true;
}

// LMB ON A CAMPFIRE: it comes back into the kit -- and the steak on it, if any (user 2026-10-15: "when I left click
// the campfire, I can pick it back up"). A campfire is one of a kind in the kit, so with one already carried it stays.
bool ForestApp::pickUpCampfire() {
    const int i = campfireUnderCrosshair(4.0f);
    if (i < 0) return false;
    int t = -1;
    for (int k = 0; k < held_.count(); ++k)
        if (std::string(held_.tool(k).name) == "campfire") t = k;
    if (t < 0) return false;
    if (held_.tool(t).carried) {
        parrotNote_ = "you already carry a campfire";
        parrotNoteAtMs_ = simMs_;
        return true;
    }
    const bool steak = campfires_[size_t(i)].steak;
    campfires_.erase(campfires_.begin() + i);
    held_.give(t);
    if (steak && steakTool_ >= 0) held_.give(steakTool_);
    campFrame_ = -1;   // (tickCampfires hides the slot it leaves)
    toolSfx_.uiHover();
    std::printf("v2: campfire picked up%s -- %zu burning%c", steak ? " (and its steak)" : "", campfires_.size(), 10);
    std::fflush(stdout);
    return true;
}

// A CAMPFIRE IN THE HAND IS A LIGHT, as the torch is (tickTorch): one bulb in the top of its flame -- the box's
// most upright axis, a couple of voxels down from its top end
void ForestApp::publishHeldCampfireLight(const HeldXform &hx, bool drawn) {
    const int t = held_.selected();
    if (!drawn || t < 0 || t >= held_.count() || !held_.tool(t).carried || std::string(held_.tool(t).name) != "campfire")
        return;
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
    const Vec3 flame = mid + col[ax] * (up * (0.5f * float(sz3[ax]) - 2.5f));
    if (tracer_.bulbs.size() >= size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - 1);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    tracer_.bulbs.push_back(flame);
    tracer_.bulbGain.push_back(kCampHeldLightGain);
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
    for (const Campfire &c : campfires_) {
        // (a steak on it: just over its licking rim, not up where the flame's tip was)
        const int top = c.steak && gCampCookTopVox >= 0 ? gCampCookTopVox + 1 : campSy_;
        const Vec3 p(float(c.wx - ox), c.y + float(top) * VOXEL_M - VOXEL_M + 0.05f, float(c.wz - oz));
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
};
static const Craftable kCraftables[] = {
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
    // the bow: 1 kb of wood and 1 kb of string (user 2026-10-12) -> the string 500 bits, the wood kept at 1 kb (user
    // 2026-10-14); the guns are off the showcase ("remove the guns from the crafting menu from now")
    {"bow", "bow", {kVkWood, kVkString, -1}, {25000u, 250u, 0u}},   // 25 kb of wood (user 2026-10-21: every 50 kb of wood -> 25 kb; was 50 kb, user 2026-10-18); 250 string bits (user 2026-10-19: "make the string cost 250 string bits")
    {"steak", "steak", {kVkMeat, -1, -1}, {500u, 0u, 0u}},   // 500 bits of meat (user 2026-10-18: "make steak cost 500 bits not 1000")
    // BREAD, OF WHEAT VOXELS (user 2026-10-17: "wheat voxels can be turned into bread on the e menu") -- 500 of them (user
    // 2026-10-17: "make the bread cost 500 bits"; was 200): a plant crumbles into ~80-90, so about two beds of three a loaf
    {"bread", "bread", {kVkWheat, -1, -1}, {500u, 0u, 0u}},
    // THE SEEDS (user 2026-10-14: "implement the foilage voxel next to the other voxels when pressing e. add the seed.vox
    // ... make it cost 1 kb") -- the held seeds (game/assets/decoration/seeds.vox), 1 kb of the leaves' bits: the cost
    // bar shows the foliage voxel as it shows the wood's and the stone's
    // ...OF WHEAT VOXELS NOW (user 2026-10-17: "remove the foilage voxel to create seeds. wheat voxels will be used to
    // create more seeds") -- 100 of them (a plant crumbles into ~80-90); was 10 kb of foliage
    {"seeds", "seeds", {kVkWheat, -1, -1}, {100u, 0u, 0u}},
    // THE CAMPFIRE (user 2026-10-13: "put the campfire in the e menu. make it cost 1 mb of wood voxels") -- the user's
    // fire.vox (source/wip/decor), its flames in the sparks' colour so they ARE spark voxels (songgen::kOwlEyeGlowRgb)
    // 250 kb (user 2026-10-19: "make the campfire costs 250kb of wood"; was 500 kb, user 2026-10-14)
    {"campfire", "campfire", {kVkWood, -1, -1}, {250000u, 0u, 0u}},
};
static constexpr int kCraftableN = int(sizeof(kCraftables) / sizeof(kCraftables[0]));

// EACH ITEM'S MODEL: the held tool's own .vox again, as a flyer (it floats in the world, not in the hand) --
// THE BOW SHOWS ITS "base" PIECE ONLY (user 2026-10-13: "get the file called base within the bow vox file and put it
// in the crafting menu"): bow/base.vox is a node named "base" (model 0, 2x9x9), the arrow and the seven draw frames,
// and composed whole (voxLoad) all nine lay on top of one another
static bool craftShowVox(const Craftable &c, const std::string &path, VoxModel *vm, std::string *err) {
    if (std::string(c.tool) == "campfire") return campfireVox(vm);   // (its log base and the first flame, not all ten frames)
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
static bool gCraftBowTabled = false;

void ForestApp::loadCraftItems() {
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
        const size_t forcedWas = std::string(kCraftables[c].tool) == "campfire" ? campfireFlameIsSpark(world_, vm)
                                                                                 : world_.forcedColour_.size();
        s.model = world_.addFlyerModel(vm, std::string("craft ") + kCraftables[c].tool, &s.sx, &s.sy, &s.sz, false, 0);
        world_.forcedColour_.resize(forcedWas);
        n += s.model >= 0;
    }
    gCraftBowIsBase = true;
    std::printf("  craft    %d of %d items on show\n", n, kCraftableN);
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
static constexpr float kCraftSpinRad = 0.45f;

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

void ForestApp::cycleCraftItem(int dir) {
    if (craftShow_.empty()) return;
    const int n = int(craftShow_.size());
    for (int step = 1; step <= n; ++step) {   // the next one there is a model for
        const int k = ((craftItem_ + dir * step) % n + n) % n;
        if (craftShow_[size_t(k)].model < 0) continue;
        if (k != craftItem_) {
            toolSfx_.uiHover();
            // A STEP FROM REST SLIDES IN FROM A WHOLE STEP OVER; ONE WHILE IT IS STILL SLIDING ONLY NUDGES IT (user
            // 2026-10-12: "when scrolling quickly in the crafting menu, the items get stuck to one side of the screen"):
            // the slide was ADDED, up to 2 steps (~5 m over at 3 m out), and a quick wheel re-added it every notch,
            // so the item sat out at the side for as long as you scrolled
            craftItemSlide_ = float(dir) * (fabsf(craftItemSlide_) < 0.15f ? 1.0f : 0.25f);
        }
        craftItem_ = k;
        craftDenyMs_ = -1e9;
        return;
    }
}

// ENTER: the bits taken, the item in the inventory -- a tool you already carry is not made twice (a steak stacks);
// without the bits it flashes red (tickCraft)
// THE MADE ITEM FLIES INTO YOU (user 2026-10-12: "when I craft something, bring the item into the player like the
// player is absorbing it"): from where it floated to your chest over kCraftAbsorbMs, quickening and spinning up, gone
// as it arrives (with the pick-up sound) -- then the showcase puts its item back. File-level, not members: the game
// takes it live (a new member is a restart).
static constexpr double kCraftAbsorbMs = 360.0;
static struct {
    double t0 = -1e9;   // when it was made
    int item = -1;      // kCraftables index
    Vec3 from{0.0f, 0.0f, 0.0f};
    bool landed = true;
} gCraftAbsorb;
static Vec3 gCraftItemAt{0.0f, 0.0f, 0.0f};   // where the showcase's item was drawn last (tickCraft)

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
    const bool free = tabHeld() && !opt_.playerBuild;   // (TAB held, a developer: free -- see craftAffordable)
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
    craftBowBaseLive(world_, held_, craftShow_);
    if (!gCraftBowTabled) {   // the running game's bow, swapped in before its table was given (see craftBowBaseLive)
        gCraftBowTabled = true;
        world_.assignModelTables();
    }
    if (craftOpen_ && pauseOpen_) setCraftOpen(false);   // the ESC menu takes the space in front of you
    craftClock_ += dt;
    // THE SHOWCASE GOES WITH THE CAMERA, as the voxel bar under it does -- always: NO SHIFT pin (user 2026-10-13:
    // "remove the shift mechanic from the e menu")
    if (craftOpen_) {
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
    if (craftOpen_ && !consoleOpen_ && craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) &&
        simMs_ - gCraftAbsorb.t0 >= kCraftAbsorbMs + 60.0 && !pileFull() &&
        craftAffordable(world_, kCraftables[craftItem_], tabHeld() && !opt_.playerBuild)) {
        // (LEFT CLICK HELD now -- user 2026-10-17: "replace it with left click"; was the Enter key)
        const Falcor::InputState &in = getInputState();
        if (looking_ && !menuOpen_ && in.isMouseButtonDown(Input::MouseButton::Left)) craftMake();
    }
    const Vec3 up = normalize(cross(craftRight_, craftFlat_));   // the camera's up (or world up on a flat open)
    // the grid's glass is gone with it
    for (int i = 0; i < kCraftSlots; ++i) tracer_.glass[kGlassCraft0 + i] = V2Glass{};
    const bool has = craftOpen_ && craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) &&
                     craftShow_[size_t(craftItem_)].model >= 0;
    const Craftable *cr = has ? &kCraftables[craftItem_] : nullptr;
    // -- THE VOXEL BAR: what the item costs, a voxel of each kind with what you have of what it needs under it ----
    Vec3 at[kCraftVoxSlots];
    int kind[kCraftVoxSlots];
    for (int i = 0; i < kCraftVoxSlots; ++i) at[i] = Vec3(0.0f, 0.0f, 0.0f), kind[i] = -1;
    int bar[3] = {-1, -1, -1};
    int nb = 0;
    if (cr)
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
    // -- THE ITEM: dead ahead, as far out as its size wants (a voxel is 10 cm whatever: a rifle stands further off
    //    than a pick), bobbing, turning slowly about the view's up, sliding in from the side the wheel turned
    craftItemSlide_ *= expf(-9.0f * dt);
    if (fabsf(craftItemSlide_) < 0.002f) craftItemSlide_ = 0.0f;
    Vec3 itemTop = pos_ + craftFlat_ * 3.0f;
    if (has) {
        const CraftShow &s = craftShow_[size_t(craftItem_)];
        // EVERY ITEM AT ONE DISTANCE (user 2026-10-12: "make sure all items are the same distance from the player in
        // the crafting menu") -- a rifle is simply bigger than a pick
        constexpr float reach = 3.0f;
        const Vec3 c = player_.eyePosition() + craftFlat_ * reach + craftRight_ * (craftItemSlide_ * 0.9f * reach) +
                       up * (0.04f * reach * sinf(1.6f * craftClock_));
        const float a = kCraftSpinRad * craftClock_;   // slowly round
        Vec3 r = craftRight_ * cosf(a) + craftFlat_ * sinf(a);
        Vec3 in = craftFlat_ * cosf(a) - craftRight_ * sinf(a);
        Vec3 iu = up;
        // THE STEAK LIES TILTED TOWARDS YOU, 45 degrees about the view's right, its top coming at you (user 2026-10-12:
        // "can you also tilt the steak towards the player at a 45 degree angle"): the turned frame, turned again
        if (std::string(cr->tool) == "steak") {
            const float t = 0.78539816f, ct = cosf(t), st = sinf(t);
            const Vec3 k = craftRight_;
            const auto tilt = [&](const Vec3 &v) { return v * ct + cross(k, v) * st + k * (dot(k, v) * (1.0f - ct)); };
            r = tilt(r), iu = tilt(iu), in = tilt(in);
        }
        gCraftItemAt = c;
        // ...UNLESS THE LAST ONE MADE IS STILL FLYING IN (see gCraftAbsorb): that one is drawn in the slot instead
        const double fly = (simMs_ - gCraftAbsorb.t0) / kCraftAbsorbMs;
        if (fly >= 0.0 && fly < 1.0 && gCraftAbsorb.item >= 0 && gCraftAbsorb.item < int(craftShow_.size()) &&
            craftShow_[size_t(gCraftAbsorb.item)].model >= 0) {
            const CraftShow &fs = craftShow_[size_t(gCraftAbsorb.item)];
            const float u = float(fly), e = u * u;   // quickening
            const Vec3 to = player_.eyePosition() - up * 0.45f;   // the chest
            const Vec3 flyAt = gCraftAbsorb.from + (to - gCraftAbsorb.from) * e;
            const float sa = a + 9.0f * e;            // and spinning up
            const Vec3 fr = craftRight_ * cosf(sa) + craftFlat_ * sinf(sa), fi = craftFlat_ * cosf(sa) - craftRight_ * sinf(sa);
            world_.publishCraftItem(true, fs.model, fs.sx, fs.sy, fs.sz, flyAt, fr, up, fi);
        } else {
            if (!gCraftAbsorb.landed && fly >= 1.0) {
                gCraftAbsorb.landed = true;
                toolSfx_.pickedUp();   // the pick-up's sound, as it reaches you
            }
            // THE CAMPFIRE BURNS ON THE SHOWCASE TOO (user 2026-10-13: "also make the campfire animate in the e menu"): its
            // ten flame frames (campfireModels_, one box with the item's) at a placed one's pace
            int shown = s.model;
            if (std::string(cr->tool) == "campfire" && !campfireModels_.empty() && campSx_ == s.sx && campSy_ == s.sy && campSz_ == s.sz)
                shown = campfireModels_[size_t(int(std::fmod(simMs_ / kCampFrameMs, double(campfireModels_.size()))))];
            static bool campSaid = false;   // (once: whether it burns there, or why not)
            if (!campSaid && std::string(cr->tool) == "campfire") {
                campSaid = true;
                std::printf("v2: campfire on the showcase: %s (%zu frames, %dx%dx%d vs %dx%dx%d)%c",
                            shown != s.model ? "burning" : "STILL", campfireModels_.size(), campSx_, campSy_, campSz_, s.sx, s.sy, s.sz, 10);
            }
            world_.publishCraftItem(true, shown, s.sx, s.sy, s.sz, c, r, iu, in);
        }
        // ...AND RED, BRIEFLY, WITHOUT THE BITS (user 2026-10-12: "if the player does not have the right amount of
        // bits, the item will flash a solid red brefly")
        const double since = simMs_ - craftDenyMs_;
        const float red = since < 350.0 ? 0.02f : 0.0f;
        world_.setCraftItemHurt(red);   // (any hurt is the red surface; this little is no glow)   // SOLID red for a third of a second: the surface red, the glow low (pink when blown out)
        // ...AND THE VOXEL UNDER IT THAT IS SHORT, red with it (user 2026-10-13: "if the voxel store at the bottom doesnt
        // have enough voxels, make it turn red like the object itself. but only for the voxel that doesnt have enough")
        for (int j = 0; j < kCraftVoxSlots - kCraftSlots; ++j) {
            const bool short_ = j < nb && world_.voxMem(cr->kind[bar[j]]) < cr->bits[bar[j]];
            world_.setCraftBarHurt(j, short_ ? red : 0.0f);
        }
        // (the steak's words over its TILTED top -- its long side leans up by the 45 degrees, user 2026-10-12: "raise
        //  the steak text up a little")
        const bool steak = std::string(cr->tool) == "steak";
        const float halfUp = steak ? 0.5f * VOXEL_M * (float(s.sy) * 0.7071f + float(std::max(s.sx, s.sz)) * 0.7071f)
                                   : 0.5f * float(s.sy) * VOXEL_M;
        itemTop = c + up * (halfUp + (steak ? 0.04f : 0.06f) * reach);   // ("bring it down a little")
    } else {
        world_.publishCraftItem(false, -1, 0, 0, 0, pos_, R, U, F);
    }
    // ...AND ITS WORDS: the item's name over it (gold when you can make it, with how), under each cost voxel what you
    // have of what it needs -- in the 3D settings' knob slots (free while it is up: the ESC menu puts it away first)
    if (craftOpen_) {
        const float3 r3(R.x, R.y, R.z), u3(U.x, U.y, U.z);
        const float3 gold = goldInk(), pale = gold * 0.55f;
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
        const bool can = cr && craftAffordable(world_, *cr, tabHeld() && !opt_.playerBuild);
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
        if (cr) {
            const float cell = kVoxBarCellM * 1.6f;
            holoSetWord(nm, cr->label, float3(itemTop.x, itemTop.y, itemTop.z), r3, u3, cell, can ? gold : pale);
        } else {
            holoSetWord(nm, "nothing to make", float3(barMid.x, barMid.y, barMid.z), r3, u3, kVoxBarCellM, pale);
        }
        craftShown_ = true;
    } else if (craftShown_) {
        for (int j = 1; j <= 12; ++j) tracer_.holo[kHoloMenu0 + j] = V2Holo{};   // (9..11: the short-by numbers, 12 the keys)
        craftShown_ = false;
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
    }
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

}  // namespace v2
