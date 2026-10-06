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

namespace v2 {

auto ForestApp::stackBakes() -> const std::vector<StackBake> & {
    static const std::vector<StackBake> t = {
        //          cell     across      up      tilt
        {"seeds", {0.0110f, 0.100f, 0.205f, 0.000f}},
        {"wheat", {0.0110f, -0.145f, 0.313f, 0.000f}},
        {"steak", {0.0110f, 0.072f, 0.349f, -0.053f}},   // re-baked 2026-09-19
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
    };
    return t;
}

void ForestApp::setStackBadge() {
    V2Holo &h = tracer_.holo[kHoloHand];
    h = V2Holo{};
    // NOTHING IN THE ROOM. The panel owns the screen there and a number
    // hanging in front of it is the hand intruding on a menu.
    if (pauseOpen_ || menuOpen_ || cinema_ || !held_.ready() || !held_.shown) return;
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
    const float3 tint(lin[0] * s, lin[1] * s, lin[2] * s);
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
    const float back = 2.35f;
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
    edit_.enter(world_, c);
    edit_.publish(world_, kBunnySlot0);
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
    pauseOpen_ = on;
    // Nothing half-pressed carries across -- see tickButtons.
    for (int b = 0; b < kButtonSlots; ++b) btnPress_[b] = btnHover_[b] = 0.0f;
    btnHeld_ = -1;
    btnPend_ = -1;
    if (!on) {
        tracer_.clearHolos();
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
    publishPanel(pauseOpen_);
}

void ForestApp::publishPanel(bool show) {
    if (show) {
        repositionPanel();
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
        at[b] = panelButtonAt(b) + panelUp_ * lift;
    }
    world_.publishButtons(show, at, panelRight_, panelUp_, panelInto_);
}

void ForestApp::pressButton(int b) {
    if (b == 0) {
        beginQuit();
    } else if (b == 1) {
        leaveRoom();
    } else if (b == 2) {
        openDiscord();
    } else if (b == 3) {
        // -- THE GREY ONE OPENS THE SETTINGS (user 2026-09-21: "when the
        //    user clicks it, it open the current (y) settings").
        //
        //    THE SAME CALL [Y] MAKES, not a second way in: setMenuOpen is
        //    what owns whether the panel is up, and a button that set the
        //    flag itself would be a second description of one state -- the
        //    drift this file's own panelButtonAt note is about.
        //
        //    THE PAUSE PANEL STAYS. The settings are drawn over the world
        //    either way, and a player who opened them from here has not
        //    asked to leave the menu -- pressing [Y] or ESC closes them.
        setMenuOpen(!menuOpen_);
    }
}

}  // namespace v2
