// ---------------------------------------------------------------------------
// app_input.cpp -- the BODIES of the ForestApp methods declared in platform/app_input.inl.
//
// The class is still declared in platform/app.h with platform/app_input.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include <cstring>
#include <chrono>
#include "platform/app_unit.h"

namespace v2 {
extern bool gCineSteerOn;   // (the cinema's steering flight -- platform/app_capture.cpp)
static double gCineClickS = -1.0;   // (when the left button went down in it -- a quick click still picks)
extern float gCineDragPx;           // (how far a held left button dragged the followed shot -- platform/app_capture.cpp)
// THE X KEY OFF (user 2026-11-29: "remove the x keybind from everything"): X no longer opens the crafting menu, and X +
// the wheel no longer runs the day (the wood's) nor steps it (the decks') -- kXKeyOn brings all three back
constexpr bool kXKeyOn = false;
bool benchRightClick(const Vec3 &eye, const Vec3 &dir);   // (player/app_mapedit.cpp: /bench's pencil)
bool iconRoomWheel(float notch, bool shift);   // (ui/app_room.cpp: icon.bat's wheel -- false elsewhere)
bool benchWheel(const Vec3 &eye, const Vec3 &dir, int step);   // (player/app_mapedit.cpp: /bench's tools)
bool benchLeftClick(const Vec3 &eye, const Vec3 &dir);   // (player/app_mapedit.cpp: /bench's tool into the kit)
bool benchShiftGrab(const Vec3 &eye, const Vec3 &dir);   // (player/app_mapedit.cpp: Shift + left, a /bench carried)
void benchPlaceKey();     // (player/app_mapedit.cpp: E -- a bench to set down, or that one away)
bool benchPlaceClick();   // (...and the left click that sets it down)
Vec3 invShownItemAt();   // (ui/app_room.cpp: where the inventory's front item floats -- its Q throws from there)
bool v2HelpIsOpen();   // ui/app_hud.cpp: the /help list is up


extern int gButtonOnly;   // (world/world_arcade.cpp: the Esc panel shows only this button -- the compass, see the Esc ladder)

void ForestApp::onDroppedFile(const std::filesystem::path &path) {
    // as UTF-8 -- what the editor's readers widen() back
    const auto u8 = path.u8string();
    const std::string p(u8.begin(), u8.end());
    if (videoEdit_.isOpen()) {
        videoEdit_.dropFile(p);
        return;
    }
    if (quitting_ || deathAtMs_ >= 0.0) return;
    // (the video editor was a developer's -- the leftover binds, user 2026-10-18 -- and is the players' too since
    //  2026-10-23: "add the recording/ video player into player.bat")
    vb::Take t;
    t.path = p;
    openVideoEditor(t);   // (a sound file has no picture to be a project: load says so and nothing opens)
}

// A NEW KEY FOR ACTION `a` (the 3D menu's keybind list -- see platform/keybinds.h).
// A key the game keeps for itself is refused and the line goes on waiting; a key
// another action has is swapped onto it, so no press ever does two things.
void ForestApp::rebind(int a, Input::Key k) {
    if (a < 0 || a >= kBindActs) return;
    if (bindReserved(k)) {
        parrotNote_ = keyName(k) + " is taken";
        parrotNoteAtMs_ = simMs_;
        return;
    }
    const Input::Key was = bindKey(a);
    for (int o = 0; o < kBindActs; ++o)
        if (o != a && bindKey(o) == k) opt_.binds[o] = was == bindDefault(o) ? 0u : uint32_t(was);
    opt_.binds[a] = k == bindDefault(a) ? 0u : uint32_t(k);
    rebindAct_ = -1;
    std::printf("keys: %s is now %s\n", bindSaveName(a), keyName(k).c_str());
    std::fflush(stdout);
}

#if V2_LIVE
// Guarded like the frame -- see onFrameRender in app_frame.cpp. A key whose
// handling crashed in reloaded code counts as taken.
bool ForestApp::onKeyEvent(const KeyboardEvent &e) {
    // CTRL+F8: RESTART HERE (2026-10-08) -- for an edit blink refused ("needs a
    // restart"): rebuild and come back to this spot, facing the same way. First,
    // so no menu, mode or binding can take it. See liveRestart and run.bat.
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::F8 && e.hasModifier(Input::Modifier::Ctrl)) {
        liveRestart();
        return true;
    }
    struct Call { ForestApp *app; const KeyboardEvent *e; bool taken; } call{this, &e, true};
    if (!v2::liveGuardedCall([](void *p) { auto *c = static_cast<Call *>(p); c->taken = c->app->keyBody(*c->e); }, &call))
        v2::liveFaultCaught("a key");
    return call.taken;
}

bool ForestApp::keyBody(const KeyboardEvent &e) {
#else
bool ForestApp::onKeyEvent(const KeyboardEvent &e) {
#endif
    // THE BUY SCREEN ON [B], IN ui.bat ONLY (user 2026-11-20: "can you give me a buy.bat which gives me the ui for the buy
    // screen... make sure it compiles with blink" -> "actually put this in ui.bat" -> "let me pull it up with the b key" ->
    // "only in ui.bat"): V2_BUY_KEY=1 (ui.bat sets it, nothing else does) -- [B] holds the game on the buy panel
    // (drawBuyPanel, as the trial's end does) and [B] again lets it go. Ahead of the hold below, which takes every key
    // while the panel is up. An env, not a flag: no new member, so a running ui.bat's blink reloads it
    {
        // (never in the players' copy -- license.h gBuildMark: there [B] would let the buy panel go unpaid)
        static const bool kBuyKey = [] { const char *v = std::getenv("V2_BUY_KEY"); return v && *v == '1' && !v2::shippedBuild(); }();
        if (kBuyKey && e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::B &&
            !e.hasModifier(Input::Modifier::Ctrl) && !consoleOpen_) {
            v2::LicenseUnlock &lu = v2::licenseUnlock();
            if (lu.blocking()) {
                lu.releaseForTest();
                setCapture(true);   // (back into the game -- the panel let the pointer go)
            } else {
                lu.holdForTest();
            }
            std::printf("v2: [B] buy screen %s (ui.bat)%c", lu.blocking() ? "up" : "down", 10);
            std::fflush(stdout);
            return true;
        }
    }
    // THE SERVER PANEL ON [M], IN ui.bat ONLY (user 2026-11-25, the ForestRacks dashboard: "redesign this panel with our
    // modern designs.. put this panel on the m key. only on ui.bat, nowhere else"): V2_SERVER_KEY=1 (ui.bat sets it, nothing
    // else does) -- [M] brings up drawServerPanel and [M] again puts it away; the map view's [M] is not reached there.
    // Not while typing in the console (the letter is the console's)
    {
        static const bool kSrvKey = [] { const char *v = std::getenv("V2_SERVER_KEY"); return v && *v == '1'; }();
        if (kSrvKey && e.key == Input::Key::M && !e.hasModifier(Input::Modifier::Ctrl) && !consoleOpen_) {
            if (e.type == KeyboardEvent::Type::KeyPressed) {
                setServerPanelOpen(!gSrvPanelOpen);
                std::printf("v2: [M] server panel %s (ui.bat)%c", gSrvPanelOpen ? "up" : "down", 10);
                std::fflush(stdout);
            }
            return true;
        }
    }
    // THE BUY PANEL HOLDS THE WORLD (drawBuyPanel): no key is the game's while it is up. Its key box is ImGui's, and
    // ImGui has the keys before this does while a text field is active.
    if (v2::licenseUnlock().blocking()) return true;
    // ...NOR IN THE SECOND AFTER THE LOAD PUT THE WINDOW IN FRONT (fgKeysHeldUntil_, app_frame.cpp -- user 2026-10-26:
    // "when loading in the game it loads me into the asset editor": words being typed into another window landed here)
    if (e.type == KeyboardEvent::Type::KeyPressed && nowSeconds() < fgKeysHeldUntil_) return true;
    // THE WEB PANEL HAS THE KEYS while it is up (ui/app_web.cpp); F6 opens it (run.bat's build, 2026-10-31)
    if (webKey(e)) return true;
    // (the players' build too since 2026-11-01, user: "the internet window doesnt work correctly like run.bat does")
    if (e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::F6 && !consoleOpen_ && !menuOpen_) {
        openWeb(std::string());
        return true;
    }
    // THE MAP VIEW TAKES THE KEYS (user 2026-10-25: "dont let the player handle any of the player controls while in map
    // mode"): every one but [M] (out again -- below), Esc (the menu) and the console's
    if (mapView_ && !consoleOpen_ && e.key != Input::Key::M && e.key != Input::Key::Escape && !bindHit(e.key, kBindConsole))
        return true;
    // ...AND THE VR SHOWCASE TAKES THEM ALL (vr.bat, user 2026-11-06: "the player should not be able to control a player
    // here"): no walk, no tool, no leaving the cinema or the deck -- only Esc (the menu, to quit) and the console's
    // [L] -- THE SHOWCASE'S OWN SETTINGS (user 2026-11-06: "let me press l for these settings"): the headset's turn on
    // and off, and how far out the camera sits -- drawVrLPanel
    // (...and on asset.bat's animal shelf too, walked in first person -- 2026-11-28: [L] has the two shelf buttons, so it opens
    //  there as well, and opening it hands the pointer back (the walk's capture let go) so its buttons can be clicked; a click
    //  in the room takes it again)
    const bool lifeShelf = deckVr() && vrTrees() && !deckApple() && deckCow();
    if ((vrOrbit() || lifeShelf) && e.type == KeyboardEvent::Type::KeyPressed && e.key == Input::Key::L && !consoleOpen_ &&
        !menuOpen_ && !videoEdit_.isOpen()) {
        vrLPanel_ = !vrLPanel_;
        if (lifeShelf && vrLPanel_) setCapture(false);
        return true;
    }
    // (...AND THE RECORDER, as in the game -- user 2026-11-06: "let me record the screen with enter. same thing as in the
    //  real game. bring up the editor as well": Enter (and F9) start and stop a take, which opens in the video editor;
    //  while the editor is up every key is its own -- editorKey, below)
    if (vrOrbit() && !consoleOpen_ && e.key != Input::Key::Escape && !bindHit(e.key, kBindConsole) &&
        !bindHit(e.key, kBindSettings) &&   // (and [Y], its DLSS panel -- user 2026-11-06)
        !bindHit(e.key, kBindRecord) && e.key != Input::Key::F9 && !videoEdit_.isOpen() &&
        !(vrTrees() && (e.key == Input::Key::Comma || e.key == Input::Key::Period)) &&   // (asseteditor.bat: , and . step the trees)
        !(vrTrees() && e.key == Input::Key::F))   // (...and [F] fells the shown one -- deckFell, user 2026-12-07)
        return true;
    // F5: C TAPPED IS THE CINEMA, C HELD LOOKS ROUND HIM (user 2026-10-12: "cinema still doesnt work in f5. fix"): in an
    // outside view C's press only notes the time -- app_frame.cpp's gFreeLook orbits while it is down -- and a release
    // within kCTapS starts the cinema; a longer hold was a look round, and starts nothing. (A cinema already running
    // is ended by the press, below, as anywhere.)
    {
        static double cDownAt = -1.0;
        static constexpr double kCTapS = 0.25;
        if (e.key == Input::Key::C && !e.hasModifier(Input::Modifier::Ctrl) && view_ != 0 && !cinema_ && !quitting_) {
            if (e.type == KeyboardEvent::Type::KeyPressed) {
                cDownAt = nowSeconds();
                return true;
            }
            if (e.type == KeyboardEvent::Type::KeyReleased) {
                if (cDownAt >= 0.0 && nowSeconds() - cDownAt < kCTapS && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild)
                    toggleCinema();
                cDownAt = -1.0;
                return true;
            }
            return true;   // (its repeats)
        }
    }
    // E HELD ON THE CANOE (user 2026-11-28: "make it where the user has to hold e for a second to get it. have a led that
    // goes around the e key"): with the crosshair on the canoe you are out of, the inventory key's press starts a hold
    // and its release lets it go -- tickCanoeHold puts you in at a full second, the prompt's ring shows it filling
    // (app_hud.cpp). Off the canoe E opens the inventory as ever
    // (...AND E GETS YOU OUT OF A BOAT -- user 2026-11-28: "also make it e to leave the boat. not turn it": a press, at
    //  once; a boat no longer turns on E -- app_capture.cpp. Its repeats and its release are eaten, so holding E after
    //  boarding neither leaves again nor opens the inventory)
    // (...AND NOW E OPENS THE INVENTORY IN THE CANOE, not out of it -- user 2026-11-28: "also let me open the inventory while
    //  on the boat by pressing e": the press goes on to the inventory below (openShowcase lets the canoe's through); the
    //  right button gets you out again -- carClick, unless the rod is in hand, whose reel it is. Other boats: E out, as asked)
    // (...AND E GETS YOU OUT OF THE CANOE TOO -- user 2026-11-29: "i CANT EXIT THE CANOE on earth.bat": E opens no inventory
    //  any more (kEInventory, below -- the bench is E's now), so in the canoe it did nothing at all, and with the rod in hand
    //  the right button is the reel's: no way out. kECanoeOut false: the canoe's E as it was)
    constexpr bool kECanoeOut = false;   // (off -- user: "its suppoed to be right click to get in and leave")
    if (bindHit(e.key, kBindInventory) && !consoleOpen_ && !pauseOpen_ && !quitting_ && car_.on && carSpec_.boat() &&
        (kECanoeOut || carSpec_.name != "canoe")) {
        if (e.type == KeyboardEvent::Type::KeyPressed) carExit();
        return true;
    }
    // (E NO LONGER GETS YOU IN -- user 2026-11-28: "remove the e from getting it. put it back to right click": the right
    //  button boards again, carClick; E leaving a boat, above, stays)
    // (Tab on its own replayed the last discovery -- "stone age" when none had fired yet -- from 2026-10-13 until the
    // user 2026-10-18: "take the stone age achievement get off of the tab button". Removed; replayDiscovery stays.)
    // X: TAPPED, THE CRAFTING MENU (user 2026-10-25: "put the crafting key on x" -- kBindCraft's default); HELD with the
    // wheel turned, the developer's day speed as ever (xWheeled_, the wheel handler) -- so it opens on the RELEASE of a
    // press no wheel turned under. (The craft key rebound elsewhere is the press handler's, below.)
    if (kXKeyOn && e.key == Input::Key::X && !consoleOpen_ && !quitting_) {
        if (e.type == KeyboardEvent::Type::KeyPressed) xWheeled_ = false;
        else if (e.type == KeyboardEvent::Type::KeyReleased && !xWheeled_ && bindHit(e.key, kBindCraft)) {
            if (pauseOpen_) {
                setRoomOpen(false);
                setCapture(true);
            }
            openShowcase(false);
        }
        return true;
    }
    // THE MAP EDITOR (fps.bat, user 2026-11-12): [Tab] in a level, and its keys while it is on -- player/app_mapedit.cpp.
    // Deliberately NOT on the keybind list.
    if (editKey(e)) return true;
    // THE SECOND ESC QUITS AS IT IS LET GO (user 2026-11-14: "when pressing right shift and esc at the same time it goes
    // back into the game"): "at the same time" lands as two presses, either first -- so a quit on the PRESS would leave
    // the game on an Esc that came a hair before its Right Shift. Armed on the press, fired here, disarmed by Right Shift.
    if (e.type == KeyboardEvent::Type::KeyReleased && e.key == Input::Key::Escape && escQuitArmed_) {
        escQuitArmed_ = false;
        if (!getInputState().isKeyDown(Input::Key::RightShift)) beginQuit();
        return true;
    }
    if (e.type != KeyboardEvent::Type::KeyPressed) return false;
    // ...RIGHT SHIFT WITH ESC DOWN: back into the game (the Esc came first)
    if (e.key == Input::Key::RightShift && getInputState().isKeyDown(Input::Key::Escape) && !consoleOpen_ && !deckVr()) {
        escQuitArmed_ = false;
        if (pauseOpen_) setRoomOpen(false);
        setCapture(true);
        escRung_ = 0;
        return true;
    }
    // TAB CRAFTS, FREE -- A DEVELOPER'S KEY (user 2026-10-18: "bring back the tab to craft anything" -> "pressing tab on
    // the crafting the item to craft it is not working" -> "only on the developer build"): with the E menu open, Tab
    // makes the item on show whatever the voxel memory holds (craftMake asks tabHeld() -- see craftAffordable); held,
    // its repeats make the next as each lands. Never in the players' build (Options::playerBuild).
    // (...GONE, user 2026-11-24: "remove the free crafting" -- earth.bat and the players' game alike; a test's only)
    if (e.key == Input::Key::Tab && craftOpen_ && !invMode_ && !consoleOpen_ && !quitting_ && opt_.background) {
        craftMake();
        return true;
    }
    // THE PICTURE IS ALREADY COLLAPSING. Swallow everything: the program is
    // a second from gone, and a key that opened a panel or teleported the
    // player now would only be drawn into the last few frames of a shot
    // nobody asked for.
    if (quitting_) return true;
    // DEAD, NO KEY DOES ANYTHING (user 2026-10-07: "I just shot and killed a bear even
    // after I died. make sure none of the buttons work after death") -- swallowed until
    // the body gets up. (WASD's drift is polled, not a key event: still the 09-21 ask.)
    if (deathAtMs_ >= 0.0) return true;
    // The video editor is modal: see editorKey.
    if (videoEdit_.isOpen()) return editorKey(e);
    // A KEYBIND LINE IS WAITING FOR ITS KEY (user 2026-10-07): this press is it --
    // Esc gives up -- and it does nothing else
    if (rebindAct_ >= 0) {
        if (e.key == Input::Key::Escape) rebindAct_ = -1;
        else rebind(rebindAct_, e.key);
        return true;
    }

    if (kXKeyOn && e.key == Input::Key::X) return true;  // held modifier for the wheel
    // CINEMA -- see ui/app_cinema.inl. Ctrl+C is the level's bulb export.
    // ...AND C ALWAYS GETS YOU OUT (user 2026-10-12: "the game got stuck in cinema mode, prevent from happening"):
    // a console or a menu left up under the cinema no longer swallows the C that leaves it
    // (in F5's outside views C is HELD to look round him instead -- app_frame.cpp's gFreeLook -- so it starts no cinema
    //  there; one already running it still ends)
    // (NOT IN THE PLAYERS' BUILD -- user 2026-10-18: "remove any leftover bindings from the dev from the player build.
    //  tom was complaining about leftover binds". The cinema, 6, B / ctrl+Z, K, F1, F3, F9 / ctrl+R and a dropped
    //  file are a developer's; the player's keys are the list in keybinds.h, plus Q to drop and the F5 view's C look.)
    if (e.key == Input::Key::C && !e.hasModifier(Input::Modifier::Ctrl) && !opt_.playerBuild &&
        ((cinema_ && !consoleOpen_) || (!consoleOpen_ && !menuOpen_ && view_ == 0))) {
        // (...BUT NOT WHILE TYPING IN THE CINEMA -- 2026-12-08, the console shows there now: a c in "/spawn cow" is the
        //  word's; Esc or Enter shuts the box and C leaves again)
        toggleCinema();
        return true;
    }
    // ...AND RIGHT SHIFT NAMES WHAT IT IS FOLLOWING -- see setCineName.
    // Only then: anywhere else Right Shift is still the sprint it always was.
    if (e.key == Input::Key::RightShift && cinema_ && cineSlot_ >= 0 && !consoleOpen_ && !menuOpen_) {
        toggleCineName();
        return true;
    }
    // 6 -- A SCREENSHOT OF THE GAME ALONE (user 2026-09-27: "by pressing 6,
    // let me take a screenshot of the game. store it in the recording
    // folder. dont include any ui or the crosshair, just the game"). The
    // frame is written from the tracer's own output -- see tickScreenshot --
    // which is taken before the crosshair and the interface are drawn over
    // it, so neither is in the file.
    // 1 / 2 -- A BARREL SET DOWN (user 2026-11-02: "Put the 1 barrel on keybind 1 and the 2 barrel on keybind 2"): the
    // Desktop barrel.vox's "1" / "2" where the crosshair meets a floor -- ui/app_room.cpp placeBarrel. Deliberately NOT on the
    // keybind list ([[new-keybinds-stay-off-the-list]]); RMB on one takes it back up.
    if ((e.key == Input::Key::Key1 || e.key == Input::Key::Key2) && !consoleOpen_ && !menuOpen_ && !craftOpen_ &&
        !opt_.playerBuild && looking_) {
        if (e.type == KeyboardEvent::Type::KeyPressed) placeBarrel(e.key == Input::Key::Key1 ? 0 : 1);
        return true;
    }
    if (e.key == Input::Key::Key6 && !consoleOpen_ && !opt_.playerBuild) {
        screenshotAsk_ = true;
        return true;
    }
    // FLIGHT = THE JUMP KEY TAPPED TWICE (user 2026-12-06: "in voxelbit, make double space bar fly instead of f") -- two
    // presses within 0.3 s, flying or walking, toggle it; F no longer does. The presses are not swallowed: the first is
    // still a jump (and in flight Space is still the climb), as a double tap is in Minecraft's creative mode.
    if (bindHit(e.key, kBindJump) && !opt_.playerBuild && !consoleOpen_ && !menuOpen_ && !craftOpen_) {   // a developer's key -- see Options::playerBuild
        static auto lastTap = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        const bool twice = now - lastTap < std::chrono::milliseconds(300);
        lastTap = twice ? std::chrono::steady_clock::time_point{} : now;   // (a third tap starts a new pair)
        // (NOT AT THE WHEEL -- user 2026-11-20: "now the car is floating ... like it doesnt have gravity": the fly key
        //  mid-drive put you in flight and the car rode along with no gravity; carEnter already leaves flight)
        if (twice && !car_.on) {
            // OFF KEEPS THE MOMENTUM -- see Player::leaveFlight.
            if (player_.fly) player_.leaveFlight();
            else player_.enterFlight();
            std::printf("v2: %s\n", player_.fly ? "flying" : "walking");
            std::fflush(stdout);
        }
        return false;
    }
    // -----------------------------------------------------------------
    // U -- THE ASSET EDITOR, AND U AGAIN TO COME BACK.
    //
    // A different PLACE, not a different mode of this one: on the stage the
    // wood is not in the acceleration structure at all, so what a ray finds
    // is the deck or the sky and nothing else. See World::setStage.
    //
    // THE WOOD IS LEFT EXACTLY AS IT WAS. Where you were standing, which
    // way you were looking, and every chunk that was resident -- all kept,
    // so U back is a rebuild and not a reload. That is what makes this
    // something you press to check a model rather than something you commit
    // to.
    //
    // FLYING, and it has to be: the player walks on the TERRAIN, and the
    // terrain function knows nothing about a deck floating at y 512 -- it
    // would answer with whatever hillside is at those coordinates and drop
    // you through the floor. Flight takes the ground out of the question.
    // -----------------------------------------------------------------
    // [I] IS THE ASSET EDITOR (user 2026-09-13: "Put the asset editor on
    // the i key"). U OPENED IT TOO until 2026-10-07 (user: "remove u from the
    // asset editor") -- [I] is the one door now; the notes below that say [U]
    // mean this key.
    if (bindHit(e.key, kBindEditor) && !consoleOpen_ && !opt_.playerBuild && !deckCow()) {   // (a developer's key -- player.bat, 2026-10-11; not in asseteditor.bat's animal room: no wood to go back to)
        // -- THE TWO PLACES ARE EXCLUSIVE, AND THE WOOD IS BETWEEN THEM ---
        //
        // "Make sure that the esc menu and the asset editor are seperate
        // level. that they are not in the same world as the other levels."
        // They already were -- each REPLACES the world in the structure, and
        // they stand four kilometres apart -- but nothing stopped both being
        // OPEN at once, and the state that produced is worse than either: a
        // room drawn over a stage, with one saved wood position between them
        // that the second door to open would overwrite with the first
        // door's coordinates. Leaving for the wood first makes the save
        // correct by construction.
        if (pauseOpen_) setRoomOpen(false);
        // ...AND THE BUILDING IS A THIRD PLACE, held to the same rule. Two
        // levels open at once is the state this exclusivity was written to
        // prevent; the saved wood position is a single slot and whichever
        // door opened second would overwrite it with the first door's
        // coordinates. Leaving for the wood first makes the save correct by
        // construction, which is what the note above means.
        if (world_.levelOn()) leaveLevel();
        const bool on = !world_.staged();
        if (on) {
            woodPos_ = player_.pos;
            woodYaw_ = yaw_;
            woodPitch_ = pitch_;
            woodFly_ = player_.fly;
        }
        world_.setStage(on);
        if (on) {
            // Off the corner and looking at it, so the subject is in
            // front of you the moment you arrive rather than underfoot --
            // and so every handle on it can be dragged. See standOnDeck.
            standOnDeck();
            // ...and the subject, standing on the deck in front of you.
            stageSubject();
        } else {
            leaveStage();
        }
        player_.vy = 0.0f;  // no fall carried across the doorway
        pos_ = player_.eyePosition();
        tracer_.resetAccumulation();
        std::printf("v2: %s\n", on ? "asset editor" : "back to the wood");
        std::fflush(stdout);
        return true;
    }
    // -----------------------------------------------------------------
    // THE ASSET EDITOR'S OWN KEYS, and it gets first refusal on them.
    //
    // AFTER the door above, so [I] and [U] still let you out, and BEFORE
    // everything below, because that is what "the editor owns the keyboard
    // while it is up" means. It claims ten keys and passes every other
    // press straight through, so Y, O, ESC and the rest work on the deck
    // exactly as they do in the wood.
    //
    // THE ONE IT TAKES THAT SOMETHING ELSE WANTED IS [R]: it turns a frame
    // here rather than starting a recording. That is v1's binding and v1's
    // reason -- a key cannot mean two things at once in one mode -- and the
    // recorder gets it back the moment you step off the deck.
    // -----------------------------------------------------------------
    // ...[,] AND [.] STEP THROUGH THE DECK'S TREES (user 2026-10-23), the toucan's frame keys before them
    if (world_.staged() && !gHomeRoom && !consoleOpen_ && !menuOpen_ && !waterPanelOpen_ && deckTreeKey(e)) {
        std::fflush(stdout);
        return true;
    }
    // ...AND IN A LEVEL OF SEVERAL MAPS, THE MAP BEFORE / THE NEXT (fps.bat, user 2026-11-12: "let me swap maps with the ,
    // and . keys") -- round the .maps' order (stepLevelMap, app_room.cpp). Deliberately NOT on the keybind list.
    if ((e.key == Input::Key::Comma || e.key == Input::Key::Period) && world_.levelOn() && !world_.staged() &&
        world_.levelMaps().size() > 1 && !consoleOpen_ && !menuOpen_ && !videoEdit_.isOpen()) {
        if (e.type == KeyboardEvent::Type::KeyPressed) stepLevelMap(e.key == Input::Key::Comma ? -1 : 1);
        return true;
    }
    if (world_.staged() && !gHomeRoom && !deckCow() && !consoleOpen_ && !menuOpen_ && !waterPanelOpen_ &&
        edit_.key(e)) {
        std::fflush(stdout);
        return true;
    }
    // (Y -- kBindSettings -- NO LONGER OPENS ANYTHING, user 2026-10-07: "remove the y
    // keybind". The settings are the ESC menu's wings; the action stays in the
    // enum, unlisted and unread, so a saved "bind_settings" is simply ignored.)
    // ...AND BACK, AS THE FRAME CAP (user 2026-10-07: "give me a cap setting on a 2d
    // setting on the y button. thats all that should be there") -- a panel of its own
    // -- A DEVELOPER'S KEY ONLY (user 2026-10-08: "make the y key apart of the dev
    //    tools only"): nothing in a player build, as fly, the console and the arcade
    // (2026-10-18: opened to players for an hour -- "let the player press y for the dlss setting" -- then back: "actually
    //  remove the y keybind from the players build". A developer's key again.)
    // (2026-10-19, OPEN TO PLAYERS AGAIN -- user: "can you leave the y setting to adjust the dlss setting in the players
    //  game?" -- the panel is the DLSS row only, so nothing a developer's)
    // (OFF Y -- user 2026-11-19: "move the y settings menu to the esc button and take it off of y": Esc opens it now)
    constexpr bool kYOpensSettings = false;
    if (kYOpensSettings && bindHit(e.key, kBindSettings) && !consoleOpen_ && !menuOpen_) {
        setCapPanelOpen(!gCapPanelOpen);
        return true;
    }
    // -- [L] -- THE WATER PANEL, BACK ON THE KEY IT WAS TAKEN OFF -------
    //
    // (user 2026-09-18: "also give me all the water settings again on the
    // l key.")
    //
    // Its fourth binding in five days -- [I], then [O], then [L], then
    // none, now [L] again -- so the rule this file adopted the last time
    // still stands and is worth restating: A KEY IS NAMED IN ONE PLACE,
    // HERE. Not in the panel title, not in a comment somewhere else. The
    // title said "[I]" for a day after the panel had moved to [O], and
    // that is what a second copy of a binding is always eventually doing.
    //
    // It was removed on the grounds that a press could open it by accident
    // mid-walk. That is still true and it is the user's call to make, not
    // mine; `--water-ui` remains for opening it at start-up.
    // -----------------------------------------------------------------
    // ...AND OFF IT AGAIN (user 2026-09-26: "remove the water settings
    // from the l keybind"). [L] is unbound; `--water-ui` still opens the
    // panel at start-up, and ESC still closes it.
    // -- [P] -- UNBOUND, AND KEPT FROM THE PROFILER ----------------------
    //
    // (user 2026-09-26: "remove the profiler from p".) The key is
    // CONSUMED and does nothing, because that is what keeps the profiler
    // off it: Falcor's SampleApp toggles its profiler on an unmodified P
    // only when onKeyEvent returns false.
    // ...NOW THE MINIMAP'S TOGGLE (user 2026-11-01: "let me toggle the minimap with p") -- still consumed, so still never
    // the profiler. Deliberately NOT on the keybind list (see kKeyList). The players' build has no minimap: nothing to toggle
    // ...AND OFF IT AGAIN (user 2026-11-19: "remove the minimap from the p key"): the settings panel's minimap switch is the
    // toggle now. P does nothing -- still consumed, so still never the profiler
    if (e.key == Input::Key::P) return true;
    // -- [L] -- THE WATER PANEL, BACK (user 2026-09-28: "bring me back the
    //    water settings on the l toggle") -------------------------------
    // A toggle, as it was; ESC still closes it too.
    // (A DEVELOPER'S PANEL -- the water, wind, life and world switches: nothing in a players'
    //  build, user 2026-10-11: "a player.bat that is the players version of the game with certain
    //  controls stripped")
    // ...AND OVER THE [Y] PANEL (user 2026-11-22: "put the new l panel on ui.bat as well" -- ui.bat opens [Y] at its start,
    //  and L was refused while a menu was up): [Y] shuts and [L] comes up in its place; the old ESC menu still refuses it
    if (e.key == Input::Key::L && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {
        if (gCapPanelOpen && !waterPanelOpen_) setCapPanelOpen(false);
        setWaterPanelOpen(!waterPanelOpen_);
        return true;
    }
    // [O] -- THE BUILDING LEVEL, AND O AGAIN TO COME BACK.
    //
    // The asset deck's door, with the deck's own reasoning ("A different
    // PLACE, not a different mode of this one") and the same exclusivity:
    // the pause panel and the editor both close first, so only one place is
    // ever open and the saved wood position can only have been written by
    // whichever door is actually open. See the note over [U].
    //
    // NOT FLYING, and that is the difference from the deck. The editor has
    // to fly because the walk reads the TERRAIN and there is no terrain at
    // 640 m -- but this level brought its own ground with it, and a
    // building you float through is not a building. Solid::interior is
    // what makes the walk read the level's voxels instead; see collide.h.
    // -----------------------------------------------------------------
    // [O] NO LONGER TAKES YOU IN (user 2026-11-18: "I accidentally went to the arcade from earth.bat.... what button did I
    // hit??? can you remove whatever keybind thats on"): it only brings you back OUT of a level you are already in (so
    // nobody is stranded there); V2_ARCADE_KEY=1 gives it back its way in. arcade.bat / fps.bat open their levels by
    // their own flags, not by this key
    static const bool kArcadeKey = std::getenv("V2_ARCADE_KEY") != nullptr;
    if (bindHit(e.key, kBindArcade) && !consoleOpen_ && !opt_.playerBuild && (kArcadeKey || world_.levelOn())) {   // the arcade stays in code
        if (pauseOpen_) setRoomOpen(false);
        if (world_.staged()) leaveStage();
        const bool on = !world_.levelOn();
        if (on) {
            woodPos_ = player_.pos;
            woodYaw_ = yaw_;
            woodPitch_ = pitch_;
            woodFly_ = player_.fly;
            if (!world_.setLevel(true)) {
                std::fprintf(stderr, "v2: no level to travel to -- run "
                                     "tools/voxelize_arcade.py\n");
                return true;
            }
            standInLevel();
        } else {
            leaveLevel();
        }
        player_.vy = 0.0f;   // no fall carried across the doorway
        pos_ = player_.eyePosition();
        tracer_.resetAccumulation();
        volfog_.invalidate();
        std::printf("v2: %s\n", on ? "arcade" : "back to the wood");
        std::fflush(stdout);
        return true;
    }
    // T OPENS THE CONSOLE, and only when it is shut -- while it is open the
    // key belongs to whatever is being typed, and ImGui has the keyboard.
    // (THE PLAYERS' BUILD TOO since 2026-11-01, for the chat: there the box only chats and joins -- app_gui.cpp)
    if (bindHit(e.key, kBindConsole) && !consoleOpen_ && !menuOpen_) {
        setConsoleOpen(true);
        return true;
    }
    // THE SHOWCASE'S ESC (user 2026-11-06: "remove the esc ui on vr.bat. one esc to get the cursor, and another esc to exit
    // it"): no cinema to leave, no menu, no pause room -- a panel closes first; then the first press frees the cursor and
    // the second quits. (The video editor takes its own Esc, above.)
    if (vrOrbit() && e.key == Input::Key::Escape && e.type == KeyboardEvent::Type::KeyPressed && !consoleOpen_) {
        if (vrLPanel_ || gCapPanelOpen) {
            vrLPanel_ = false;
            setCapPanelOpen(false);
        } else if (!vrCursorFree_) {
            vrCursorFree_ = true;
        } else {
            askShutdown(0);
        }
        return true;
    }
    if (vrOrbit() && e.key == Input::Key::Escape && !consoleOpen_)
        return true;   // (its release, too)
    if (e.key == Input::Key::Escape) {
        // THE CINEMA FIRST OF ALL (user 2026-10-12: "the game got stuck in cinema mode"): ESC leaves it, as it
        // leaves every other mode, before it starts on the panels and the pause room
        // ...IN TWO PRESSES (user 2026-11-18: "in cinema mode let me hit esc once to free the cursor and then esc again to
        // exit"): the first hands the cursor back and stays in the cinema; the next (the cursor already free) leaves it
        if (cinema_) {
            if (e.type == KeyboardEvent::Type::KeyPressed) {
                if (looking_) setCapture(false);
                else toggleCinema();
            }
            return true;
        }
        // A PANEL FIRST, ALWAYS. ESC dismisses whatever is over the screen
        // before it starts down the ladder below -- otherwise closing a
        // console would also spend a rung of it, and the press that was
        // meant to put a panel away would be the press that gave the mouse
        // back as well.
        if (consoleOpen_) {
            setConsoleOpen(false);
            return true;
        }
        // (THE SETTINGS ARE NOT A PANEL ESC CLOSES ANY MORE -- they are the pause
        // panel's wings, on the ladder below; the green button puts them away.)
        // ...THE WATER PANEL TOO, which it did not used to. That panel
        // hands the cursor back when it opens, so ESC over it fell past the
        // mouse rung and straight into the pause room -- leaving a panel up
        // over a room it has nothing to do with. It is a panel; ESC closes
        // panels.
        if (waterPanelOpen_) {
            setWaterPanelOpen(false);
            return true;
        }
        if (gSrvPanelOpen) {   // ([M]'s server panel, ui.bat -- see setServerPanelOpen)
            setServerPanelOpen(false);
            return true;
        }
        // THE SETTINGS ARE ON ESC (user 2026-11-19: "move the y settings menu to the esc button and take it off of y"): Esc
        // opens the panel and Esc shuts it again (back into the game, the mouse given back to the look) -- the ladder
        // below (free the cursor, quit) is no longer reached; quitting is the panel's EXIT
        // ...BUT THE INVENTORY OR THE CRAFTING MENU FIRST (user 2026-11-19: "if on the inventory or crafting menu's let esc
        // take the person out of it... then esc again should bring up the ui"): one up, Esc closes it and stops there
        if (craftOpen_ && !gCapPanelOpen) {
            setCraftOpen(false);
            escRung_ = 0;
            escQuitArmed_ = false;
            return true;
        }
        // TEST.BAT: ESC IS THE PLAYER'S OWN ROOM (user 2026-12-14: "when I hit esc, spawn the player in a empty white room,
        // this is seperate from the game world" -- setHomeRoom): in from the wood, out again; the settings panel is not
        // opened here
        if (homeRoomAllowed() && !opt_.playerBuild && !gCapPanelOpen &&
            (gHomeRoom || (!world_.staged() && !world_.levelOn() && !car_.on))) {
            setHomeRoom(!gHomeRoom);
            escRung_ = 0;
            escQuitArmed_ = false;
            return true;
        }
        setCapPanelOpen(!gCapPanelOpen);
        escRung_ = 0;
        escQuitArmed_ = false;
        return true;
        // ...AND THE COMPASS'S TELEPORT LIST GOES BACK TO THE MENU IT CAME FROM: it
        // closes, and the press carries on down the ladder, whose first rung (the
        // menu closed) opens the menu again
        if (biomeMenu_) biomeMenu_ = false;
        if (creditsOpen_) creditsOpen_ = false;   // ...and the book's credits the same (2026-11-01)
        // -------------------------------------------------------------
        // ESC IS A LADDER OF THREE.
        //
        //     press 1   free the mouse          setCapture(false)
        //     press 2   the three buttons up    setRoomOpen(true)
        //     press 3   quit, CRT collapse      beginQuit()
        //
        // -- THE FIRST TWO WERE SWAPPED AND IT IS REVERTED ---------------
        //
        //    (user 2026-09-22: "have the first esc show the 3D ui menu,
        //     the second esc free the cursor", then "revert the recent esc
        //     ladder changes".)
        //
        //    The argument for menu-first was that a press which only hands
        //    the mouse back puts nothing on the screen, so it reads as a
        //    press that did nothing. That is true and it is not what the
        //    user wants: this order is the one that was asked for twice
        //    before (2026-09-14, 2026-09-20) and it is back.
        //
        // "Have 1 esc free the mouse, another esc to bring up the main menu
        // with the three balls, and one more esc to exit the game" (user
        // 2026-09-14). This is the shape the pause ROOM had, restored onto
        // the panel that replaced it -- the room is still gone; what came
        // back is the ladder.
        //
        // IT WAS A TOGGLE FOR A FEW HOURS, and the argument for that was
        // that a panel is not a place: three models standing in the wood
        // you never left have nowhere to travel to, so there was nothing
        // for the extra rungs to step through. That reasoning was about
        // the GEOMETRY and the ladder is about the KEYBOARD -- ESC is the
        // key that backs out of things, and each rung backs out of one more
        // than the last. Both readings are defensible; this one is the
        // user's, twice.
        //
        // THE PANEL IS TESTED ABOVE THE MOUSE RUNG, and it has to be:
        // setRoomOpen TAKES the cursor (the buttons are picked by the
        // crosshair), so a panel that fell through to the release below
        // would spend the third press handing the mouse back and never
        // reach the door.
        //
        // A PRESS THAT FREES NOTHING IS NOT SPENT. With the pointer already
        // loose -- a fresh launch nobody has clicked into, or a panel that
        // gave it away -- the first press goes straight to the buttons. The
        // rung only exists while there is something on it.
        //
        // THE RED BUTTON IS STILL THE OTHER WAY OUT, and it runs the same
        // beginQuit this third press does, so the two exits cannot differ.
        // ESC does not close the panel: that is what the green button is
        // for, and it is what makes this press an exit rather than a
        // second opinion.
        // -------------------------------------------------------------
        // -- ...AND THE LADDER IS COUNTED NOW, NOT INFERRED --------------
        //
        // (user 2026-09-20: "when I do double esc, it crashed my game.")
        //
        // IT DID NOT CRASH. It QUIT -- the long black freeze is beginQuit's
        // CRT collapse and the Falcor teardown behind it, doing exactly
        // what the red button does.
        //
        // TWO PRESSES REACHED IT, because the rungs were read off the STATE
        // rather than counted. With the pointer already loose -- a fresh
        // launch, or any panel that handed the cursor back -- the mouse
        // rung does not exist, so press 1 opened the panel and press 2 fell
        // straight through to the quit.
        //
        // THAT IS THE "a press that frees nothing is not spent" RULE, and
        // it is what is being reversed here. It is defensible on its own --
        // a rung with nothing on it is not a rung -- but it makes the
        // number of presses to EXIT depend on where the mouse happened to
        // be, and the ask it serves is a fixed one: "1 esc free the mouse,
        // another esc to bring up the main menu with the three balls, and
        // one more esc to exit the game". Three, from anywhere. Counting is
        // the only way that is true.
        //
        // The first press still frees the mouse when there is one to free;
        // when there is not, it is SPENT rather than skipped, and that is
        // the whole of the change. escRung_ resets wherever the ladder is
        // stepped off -- see setCapture and setRoomOpen.
        // -- THE LADDER, MENU FIRST (user 2026-10-07: "now the settings are 1 esc, 2
        //    esc to free the cursor then 3 esc to exit the game") ---------------------
        //
        //     press 1   the menu: the pause panel AND its two settings wings
        //     press 2   free the cursor
        //     press 3   quit
        //
        // READ OFF THE STATE, and that is safe now where the note above says it was
        // not: the menu TAKES the cursor as it opens, so press 2 always has one to
        // free and three presses from anywhere is still three. Clicking back in with
        // the menu up takes the cursor again, and ESC then frees it again rather than
        // quitting -- the quit is only ever one press after a freed cursor.
        // -- A TOGGLE NOW (user 2026-10-18: "make it where the player hits esc to open the esc menu, and esc again to
        //    close the menu. thats it") -- no cursor rung, no quit on a third press: ESC opens the menu, ESC closes it
        //    and you are back in the game (the green button's close, then the camera has the mouse again). The red
        //    button is the only way out now.
        // -- NO MENU AT ALL NOW (user 2026-11-14: "remove the ui from the esc menu. when pressing esc once it gives the
        //    cursor. when pressing again it exits the game. when pressing right shift and esc at the same time it goes back
        //    into the game"): press 1 frees the cursor, press 2 quits (on its release -- see escQuitArmed_), Right Shift +
        //    Esc takes the cursor back. COUNTED as the old ladder was: with the cursor already loose the first press is
        //    spent, not skipped -- two presses from anywhere. The menu's code is kept below, no longer reached.
        if (getInputState().isKeyDown(Input::Key::RightShift)) {
            escQuitArmed_ = false;
            if (pauseOpen_) setRoomOpen(false);
            setCapture(true);
            escRung_ = 0;
            return true;
        }
        // -- THE COMPASS FIRST (user 2026-11-15: "when the users presses esc once, just show the compass, then the user can
        //    click on it to show the other locations on earth.bat. so one esc shows the compass. the next esc frees the
        //    cursor, and the third one shuts down the game"):
        //
        //     press 1   the compass alone, in front of you (the panel with only button 3 -- gButtonOnly); the crosshair
        //               picks it as it picked the menu's, and its click is pressButton(3): the places list on earth.bat
        //               (--places), a hop elsewhere in the wood without
        //     press 2   it goes, and the cursor is freed
        //     press 3   quit (on its release -- escQuitArmed_)
        //
        //    COUNTED, three from anywhere. An Esc out of the places list closes it and lands back on press 1's rung (the
        //    compass again -- biomeMenu_ above). Right Shift + Esc is still back into the game.
        // (THE COMPASS GONE -- user 2026-11-19: "remove the 3d compass from the esc button": press 1 frees the cursor, press
        //  2 quits; the places are on the [Y] panel's TELEPORT page now. The step is kept, switched off)
        constexpr bool kEscCompass = false;
        if (kEscCompass && escRung_ < 1) {
            gButtonOnly = 3;
            setRoomOpen(true);
            gButtonOnly = 3;   // (setRoomOpen(false) paths clear it -- held for this open)
            escRung_ = 1;
            return true;
        }
        if (escRung_ < 2 || looking_) {
            if (pauseOpen_) setRoomOpen(false);
            setCapture(false);
            escRung_ = 2;
            return true;
        }
        if (escRung_ >= 2) {
            escQuitArmed_ = true;
            return true;
        }
        if (!pauseOpen_) {
            setRoomOpen(true);
            setMenuOpen(true);
            escRung_ = 1;
            return true;
        }
        // -- ...THE DEVELOPER'S BUILD KEEPS THE OLD LADDER (user 2026-10-18: "in the developer mode, keep the old esc
        //    menu. where its once for the menu, twice for the cursor, and three times to exit"): with the menu up, a
        //    press frees the cursor, and the one after that quits. COUNTED (escRung_), not read off the cursor alone: a
        //    menu that could not take the mouse (the window behind another) must not quit on the second press. Clicking
        //    back in takes the mouse and resets the count (setCapture), so the next press frees it again. The players'
        //    build is the toggle above and below.
        if (!opt_.playerBuild) {
            if (escRung_ < 2 || looking_) {
                setCapture(false);
                escRung_ = 2;
            } else {
                beginQuit();
            }
            return true;
        }
        setRoomOpen(false);
        setCapture(true);
        return true;
    }

    // THE EXPOSURE AND THE BOUNCES ARE A DEVELOPER'S KEYS (player.bat, 2026-10-11): nothing in a
    // players' build
    if (opt_.playerBuild && (e.key == Input::Key::Minus || e.key == Input::Key::Equal ||
                             e.key == Input::Key::LeftBracket || e.key == Input::Key::RightBracket))
        return true;
    if (e.key == Input::Key::Minus) opt_.r.exposure = maxf(0.05f, opt_.r.exposure * 0.8f);
    if (e.key == Input::Key::Equal) opt_.r.exposure = minf(40.0f, opt_.r.exposure * 1.25f);
    if (e.key == Input::Key::LeftBracket) {
        opt_.r.maxDepth = maxi(1, opt_.r.maxDepth - 1);
        std::printf("v2: bounces = %d\n", opt_.r.maxDepth);
        tracer_.resetAccumulation();
    }
    if (e.key == Input::Key::RightBracket) {
        opt_.r.maxDepth = mini(32, opt_.r.maxDepth + 1);
        std::printf("v2: bounces = %d\n", opt_.r.maxDepth);
        tracer_.resetAccumulation();
    }
    // -- Q PUTS IT DOWN -------------------------------------------------
    //
    // ON THE KEY EVENT AND NOT ON THE POLLED STATE, unlike the swing: a
    // drop is one action per press, and polling would empty the whole kit
    // in three frames of holding the key.
    //
    // IT LEAVES FROM THE HAND. lastHeld_ is where the item actually was
    // last frame -- after the swing, the bob and the sway -- so the thing
    // that flies is the thing you were looking at, which is the JS engine's
    // own rule for this ("launch from the held item's true world spot ...
    // it FLIES out of the hand").
    // NOT IN CINEMA: the tool is only hidden there, still in the hand, and
    // Q would throw away something you cannot see go.
    // ...NOR IN THE CRAFTING MENU (user 2026-10-13: "dont let the player be able to press q when in the crafting menu,
    // it drops the pencil"): the hand holds the menu's pencil there, not a thing of yours to throw
    // ...NOR THE BARE ARM (user 2026-10-18: "I can press q to drop my arm, prevent that from happening"): the empty hand's
    // own arm is not an item -- a respawn hands it over as carried (app_actions), which let Q throw it like a tool
    // ...AND NEVER THE EMPTY HAND, HOWEVER IT IS DRAWN (user 2026-11-29: "when I press q on my hand, it drops the hand.
    // prevent this from happening"): the bare arm's slot, by its index as well as by its look
    const bool armInHand = held_.ready() && (held_.selected() == held_.bareTool() || held_.tool(held_.selected()).bare >= 0 ||
                                             held_.tool(held_.selected()).models.empty() ||
                                             std::string(held_.tool(held_.selected()).name ? held_.tool(held_.selected()).name : "") == "empty hand");
    // Q OVER THE INVENTORY (user 2026-11-29: "let me press q to drop an item when its in the inventory"): the one in the
    // ring's front is thrown from where it floats, one off its pile; the ring packs again. The empty place, the barrel's
    // storage and the crafting menu throw nothing
    if (e.key == Input::Key::Q && craftOpen_ && invMode_ && barrelOpen_ < 0 && held_.ready() && !consoleOpen_ && !menuOpen_) {
        refreshInv();
        if (craftItem_ >= 0 && craftItem_ < int(craftShow_.size()) && carriedItem(craftItem_)) {
            const int t = craftShow_[size_t(craftItem_)].tool;
            const Tool &tt = held_.tool(t);
            const int model = tt.models.empty() ? -1 : tt.models.front();
            if (t >= 0 && t != held_.bareTool() && model >= 0 && held_.consume(t) >= 0) {
                const Vec3 dir = forward();
                drops_.toss(t, model, tt.sx, tt.sy, dropPivotSz(tt), invShownItemAt(), dir);
                if (craftPrevTool_ == t && !held_.tool(t).carried) craftPrevTool_ = held_.bareTool();   // (the hand goes back empty)
                std::printf("v2: inventory -- dropped %s\n", tt.name);
                std::fflush(stdout);
                refreshInv();
                tracer_.resetAccumulation();
            }
        } else {
            toolSfx_.craftDenied();
        }
        return true;
    }
    if (e.key == Input::Key::Q && held_.ready() && held_.shown && held_.carrying() && !armInHand &&
        looking_ && !menuOpen_ && !cinema_ && !craftOpen_ && !car_.on && !editOn_) {   // (at the wheel Q turns the bus -- app_capture; the map editor turns its held one)
        const Vec3 dir = forward();
        const Vec3 from = pos_ + camRight() * lastHeld_.cam.x + camUp() * lastHeld_.cam.y +
                          dir * lastHeld_.cam.z;
        const int sel = held_.selected();
        const Tool &t = held_.tool(sel);
        // (ITS OWN MODEL, NOT THE ONE ON SCREEN -- user 2026-11-29: "your still throwing my hand": held_.model() is the DRAWN
        //  tool's, and for the swap's first moments after the wheel that is still the last one -- the empty hand's bare arm.
        //  Q right after picking the oar threw an oar that looked like the arm. Nothing of its own, nothing thrown)
        const int model = t.models.empty() ? -1 : t.models.front();
        if (model >= 0 && held_.dropSelected() >= 0) {
            drops_.toss(sel, model, t.sx, t.sy, dropPivotSz(t), from, dir);
            std::printf("v2: dropped %s\n", t.name);
            std::fflush(stdout);
            tracer_.resetAccumulation();
        }
        return true;
    }
    // -- G, THE WOOD AS IT WAS GENERATED -------------------------------
    //
    // (user 2026-09-17: "let me press q to refresh the game". Q already
    //  throws the held item out of your hand, so this is G and the throw
    //  is untouched.)
    //
    // Every pit filled in, every tilled bed turned back, every animal
    // re-scattered -- without the four minutes a relaunch costs. What it
    // does NOT do is re-read anything from disk: the terrain is compiled
    // in, so a changed constant still wants a build. This gives back the
    // world without the digging, which is what a refresh is for.
    //
    // THE LIFE IS DESPAWNED AND REPUBLISHED, not just despawned.
    // despawnAll clears the POPULATION; only a publish clears the BAND --
    // stageSubject learned that the hard way and its note says so. Miss
    // the publish and the slots keep drawing whatever was in them.
    //
    // BLOCKING, deliberately. A reload is a thing you ASKED for and then
    // watch; streaming it in over the next few seconds would look like the
    // wood dissolving rather than like a refresh.
    // -- [G] IS THE BIOME HOP NOW, AND CTRL+G IS THE REFRESH ----------
    //
    // (user 2026-09-19: "have it where the keybind g respawns the player to
    //  a new biome. if the player keeps pressing g to respawn, it cycles
    //  through the biomes.")
    //
    // THE KEY WAS TAKEN, and this is the split [R] already made for the
    // same reason: the ask names a key, the key does something else, so the
    // modifier decides which one this is. The refresh is a developer's
    // tool -- rebuild a constant, press it, see the wood without your
    // digging -- and it keeps every use it had, one chord further away.
    if (e.key == Input::Key::G && !consoleOpen_ && !menuOpen_) {
        if (e.hasModifier(Input::Modifier::Ctrl)) {
            if (!opt_.playerBuild) refreshWorld();   // (a developer's tool -- player.bat, 2026-10-11)
        }
        // -- ...AND IN THE LEVEL IT RESETS THE MAP (user 2026-09-21) ---
        //
        // "when pressing g on the nuketown/fps mode. have it reset the
        //  map/level".
        //
        // ONE PROMISE, TWO PLACES. [G] has always meant "put it back the
        // way you found it" -- the wood drops its edits and re-scatters
        // its life. A biome cycle is meaningless on a slab 640 m above the
        // forest, so the key spent its whole time in here doing nothing
        // anybody wanted. See App::resetLevel.
        else if (world_.levelOn()) {
            respawnUsed_ = true;
            resetLevel();
        }
        // (plain G in the wood did the teleport menu -- it is TAB now, below)
        return true;
    }
    // -- [TAB] HELD IS THE TELEPORT MENU (user 2026-09-30: "instead of g
    //    to teleport, press tab") ------------------------------------------
    // Everything [G] did in the wood, moved: held, the biome menu is up
    // and the cursor free to click a name; letting go closes it (see the
    // menu in app_gui.inl, which asks tabHeld). Tab+R still records -- R
    // shuts the menu first (see the record chord). In the level [G] still
    // resets the map and ctrl+G still refreshes.
    // -- [\] SWAPS THE RAY RECONSTRUCTION MODEL (user 2026-10-08: "let me
    //    switch between the old ray reconstruction and the new one using the
    //    \ keybind. leave it out of the keybind list") -----------------------
    // F (DLSS 4.5, the default) <-> E (the model before it). NOT in kKeyList,
    // on purpose. The hint is only read when NGX creates the feature, so this
    // just changes the number and Dlss::resize rebuilds on the next frame --
    // the denoiser's history goes with it, a frame of reset like a resize.
    // Any other preset from --rr-preset lands on F at the first press.
    // OFF since the same afternoon (user: "just make the old dlss the default and
    // remove dlss 4.5 from the toggle. keep the code though") -- E is the default
    // and [\] does nothing; --rr-preset 6 still runs F.
    // [\] LETS IT SNOW (user 2026-10-19: "add falling snow. I want to be able to toggle the snow with \ keybind") --
    // 10 cm flakes falling off the grid, turning slowly, carried by the wind (snowFlake in Trace.cs.slang). NOT in
    // kKeyList, on purpose (see [[new-keybinds-stay-off-the-list]]); [\] is in bindReserved, so no rebind takes it.
    // ...OFF THE KEY (user 2026-10-20: "take snow off of the \ keybind"): the weather still brings it (app_frame's
    // spell); the toggle is kept, as the RR swap below is, behind `false &&`. [\] is unbound again.
    // [CAPS] GETS YOU DOWN OFF A HORSE -- beside it, as the right click does (dismountHorse). (Was shift, user 2026-10-21:
    // "if the player is riding the horse let the player press shift to dismount" -> the same day: "when riding a horse,
    // make shift to sprint with the horse. caps should dismount from the horse" -- the crouch key, caps unless rebound;
    // shift is the sprint again, which the ride's pace already doubles: Player::walk)
    // [CAPS] OVER THE INVENTORY OR THE CRAFTING MOVES THINGS (user 2026-10-28: "when pressing caps lock in the UIs,
    // implement a mechanics where the item selected can be moved to a blank square or swapped with another object"): the
    // first press lifts the item in the middle, the second puts it down on the place in the middle then -- an empty one,
    // or swapped with what is there (craftMoveKey). The crouch key, so caps unless rebound; no crouch while a menu is up
    // ...OFF (user 2026-12-02: "remove the caps lock mechanic when hovering on a item in the ui. it seems to zoom it towards
    // the player. remove it"): caps over a menu does nothing now -- kept in code behind `if (false)` (craftMoveKey, the console's
    // own call too); the key is still the menu's, so no crouch while it is up
    if (bindHit(e.key, kBindCrouch) && craftOpen_ && !consoleOpen_ && !menuOpen_ && !cinema_) {
        if (false) craftMoveKey();
        return true;
    }
    if (bindHit(e.key, kBindCrouch) && bunnies_.ridden() >= 0 && !consoleOpen_ && !menuOpen_ && !cinema_) {
        dismountHorse();
        return true;
    }
    // ...NOW A FRESH START (user 2026-10-21: "make the \ key reset the game as if the player first booted up the game" ->
    // "only apply this to run.bat"): run.bat's exe only -- not V2_LIVE (developer.bat) and not the players' build. Still
    // off the controls list.
    // ...AND developer.bat's TOO (user 2026-10-21, the digs and felled trees with it: "only apply this to developer and
    // run.bat. leave player.bat alone"): every build but the players'.
    // ...AND OFF THE KEY (user 2026-10-24: "remove the current \ keybind"): kept behind `false &&`, as the toggles
    // below are. [\] is unbound again.
    // [\] THE OLD WATER AND THE NEW (user 2026-10-26: "make the water 25% more transparent. then let me toggle between the
    // old water and the new water with \"): Tracer::waterClear 0.75 (the new, a quarter clearer) or 1 (the old). A
    // developer's key (not the players' build), off the controls list
    // ...OFF THE KEY (user 2026-10-26: "remove the clear water and keep it on old as default then take it off of \"):
    // behind `false &&` as the others are; [\] is unbound again
    // [\] STEPS THE WATERS (user 2026-11-14: "implement nvidia wave works 2 and replace our current water. let me toggle
    // the waters"): NVIDIA WaveWorks 2 -> our FFT lake -> the v1.6 sheet -> WaveWorks (one that will not start is skipped).
    // A developer's key, off the controls list ([[new-keybinds-stay-off-the-list]])
    // ...OFF THE KEY (user 2026-11-17: "clear the \ key and let me toggle the clouds with it"): behind `false &&`
    // as the others are; the water stays on its default
    // [\] FLIPS THE CLOUDS (user 2026-11-17: "... label the first clouds v1, and these new clouds v2"): v1 the old deck
    // (Clouds.slang) <-> v2 the Cumulus port -- clouds.h setCumulus. A developer's key, off the controls list
    // ...OFF THE KEY (user 2026-11-17 evening: "remove the v1 clouds from the \. make sure v2 is default. put the water
    // toggle on the \ key"): v2 always (V2_CLOUDS_OLD=1 still starts on v1); [\] steps the waters again, just below
    if (false && e.key == Input::Key::Backslash && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {
        const bool want = !clouds_.cumulus;
        if (clouds_.setCumulus(want)) parrotNote_ = want ? "clouds: v2" : "clouds: v1";
        else parrotNote_ = "clouds: " + clouds_.status();
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: %s (%s)\n", parrotNote_.c_str(), clouds_.status().c_str());
        std::fflush(stdout);
        return true;
    }
    // [J] FLIPS THE BLOCKY CLOUDS AND THE CUMULUS ONES -- test.bat only (V2_BLOCKY_CLOUDS=1; user 2026-12-06: "let me toggle
    // with j keybind. only on test.bat"). Off the controls list. (shaders/BlockyClouds.slang, render/tracer.cpp)
    // ...AND ON EARTH.BAT TOO (user 2026-12-06: "on earth.bat put the cloud toggle on j"): every developer's launcher now,
    // the same switch as [L]'s WORLD page "blocky clouds", saved with it
    if (e.key == Input::Key::J && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {
        tracer_.blockyClouds = !tracer_.blockyClouds;
        opt_.blockyClouds = tracer_.blockyClouds;
        saveSettings();
        parrotNote_ = tracer_.blockyClouds ? "clouds: blocky" : "clouds: cumulus";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: %s\n", parrotNote_.c_str());
        std::fflush(stdout);
        return true;
    }
    if (e.key == Input::Key::Backslash && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {   // (back on the key, 11-17 evening)
        int want = waterMode_ == 2 ? 1 : waterMode_ == 1 ? 0 : 2;
        if (!setWaterMode(want)) setWaterMode(want = 1);
        parrotNote_ = waterMode_ == 2 ? "water: nvidia waveworks 2" : waterMode_ == 1 ? "water: smooth fft" : "water: v1.6";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: %s\n", parrotNote_.c_str());
        std::fflush(stdout);
        return true;
    }
    if (false && e.key == Input::Key::Backslash && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {
        tracer_.waterClear = tracer_.waterClear < 0.9f ? 1.0f : Tracer::kWaterClearNew;
        parrotNote_ = tracer_.waterClear < 0.9f ? "water: new (clearer)" : "water: old";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: water clarity %.2f\n", double(tracer_.waterClear));
        std::fflush(stdout);
        return true;
    }
    if (false && e.key == Input::Key::Backslash && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild) {
        resetToFirstBoot();
        return true;
    }
    // [N] IS UNBOUND AGAIN (user 2026-10-25: "remove the n toggle"): the trees stay twice as far (TreeStream::kSlots).
    if (false && e.key == Input::Key::Backslash && !consoleOpen_) {
        snowOn_ = !snowOn_;
        if (snowOn_) snowFallClock_ = snowLayClock_ = 0.0f;   // (its lay waits out this fall's first seconds -- see kSnowLayDelay)
        parrotNote_ = snowOn_ ? "snow: falling" : "snow: off";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: snow %s\n", snowOn_ ? "on" : "off");
        std::fflush(stdout);
        return true;
    }
    if (false && e.key == Input::Key::Backslash && !consoleOpen_) {
        opt_.rrPreset = opt_.rrPreset == kDlssPresetF ? kDlssPresetE : kDlssPresetF;
        dlss_.preset = opt_.rrPreset;
        parrotNote_ = opt_.rrPreset == kDlssPresetF ? "ray reconstruction: new (dlss 4.5)"
                                                    : "ray reconstruction: old";
        parrotNoteAtMs_ = simMs_;
        std::printf("v2: ray reconstruction preset %d\n", opt_.rrPreset);
        return true;
    }
    // [\] NO LONGER TOGGLES THE UNDERWATER FOG (user 2026-10-18: "remove the fog entirely from the water") --
    // it did for an evening; [\] is unbound again.
    // [\] NO LONGER SWAPS THE WATER (user 2026-10-12: "take the water off of the \ keybind") -- it
    // swapped the v1.6 sheet <-> the smooth FFT lake for a day (10-11); --smooth-water still starts on
    // the smooth one. [\] is unbound.
    // [\] NO LONGER TOGGLES THE GRASS SWAY (user 2026-10-11: "make the grass foilage sway on by
    // default and remove the toggle from \") -- it is always on; V2_GRASS_SWAY=0 still turns it
    // off for a measurement. It toggled it 10-10 -> 10-11 (off by default the last day).
    // (before that, from 2026-10-08 morning: "make the bounces 6 by default and
    //  remove it from the \")
    // It toggled the bounces 3 <-> 6 for a day (10-07, 3 the default then;
    // measured at 3820x1990: 3 saved 1.4 ms of GPU, the grass ~4% darker).
    // Before that it swapped water v5/v1 -- the water panel's row still does --
    // and in the settings menu it swapped the 2D cards and the 3D layout (gone
    // with the cards, 10-07). Bounces are 6 (defaults::kDepth); [ / ] still
    // step them.
    // [TAB] NO LONGER TELEPORTS (user 2026-10-07: "remove the tab keybind") -- the
    // pause menu's compass opens the teleport list (ForestApp::pressButton). Tab is
    // still the first half of the tab+R record chord (tabHeld).
    // [H] IS NOT BOUND (user 2026-09-23: "remove the h keybind"). It put
    // the hand away and back. The same toggle is still the "in hand" row
    // in the settings menu, and the wheel's "empty hand" slot reaches the
    // same state, so nothing it did has become unreachable.
    // -- [R] RELOADS THE GUN, AND R IS ALREADY THE RECORDER --------------
    //
    // (user 2026-09-18: "reload with r.")
    //
    // THE KEY WAS TAKEN and the ask is explicit, so the tool in the hand
    // decides which R this is: with the rifle up it is a reload, and it is
    // the recorder every other moment of the game -- which is every moment
    // outside nuketown, because the gun exists nowhere else.
    //
    // CTRL+R IS ALWAYS THE RECORDER, so the one case the split would
    // otherwise cost -- recording a firefight -- is still one keypress.
    // Said here rather than in a help line nobody reads: a key that
    // silently changed meaning is the complaint this is trying not to
    // cause.
    // -- SHIFT+R RECORDS, R RELOADS (user 2026-09-29: "change the key to
    //    shift + r") ------------------------------------------------------
    // The split above stopped working once the wood's kit carried the
    // hunting rifle: R had to mean the recorder there, so the wood's gun
    // could not be reloaded by hand. Now the recorder has its own chord
    // everywhere -- shift+R, with ctrl+R and F9 kept -- and plain R is
    // only ever the reload. Plain R with no gun does nothing but say where
    // the recorder went.
    // -- TAB+R RECORDS (user 2026-09-30: "make the record button tab + r";
    //    caps lock+R before it the same day -- and caps lock is CROUCH, so
    //    that chord ducked you as it started a take) -- in place of shift+R, which is now a reload
    //    like plain R (sprinting while reloading no longer starts a take).
    //    ctrl+R and F9 are kept. See tabHeld.
    // ...AND TAB+R NO MORE (user 2026-10-13: "remove tab + r from the keybinds"): ctrl+R, Enter and F9 record; a Tab
    // on its own replays the discovery (above)
    const bool recChord = e.hasModifier(Input::Modifier::Ctrl);
    if (e.key == Input::Key::R && !recChord && !consoleOpen_ && !menuOpen_ &&
        !holdingGun()) {
        // (no hint any more -- user 2026-09-30: "when pressing r stop showing the
        //  'pressing r reloads the gun' text")
        return true;
    }
    if (e.key == Input::Key::R && !recChord && !consoleOpen_ && !menuOpen_ &&
        holdingGun()) {
        const bool started = reloadGun();
        // ...AND SAY WHERE THE RECORDER WENT, ONCE. This keypress is the
        // exact moment the player believes recording is broken: they
        // pressed the record key and the gun reloaded. Answering it here
        // is the difference between a key that moved and a key that
        // vanished. Once per session -- the second time it would be a
        // nag, and by then it has been read or it never will be.
        // (no hint any more -- user 2026-09-30: "when pressing r stop showing the
        //  'pressing r reloads the gun' text")
        std::printf("v2: reload%s\n",
                    started ? "ing"
                            : (held_.reloading() ? " -- already reloading"
                                                 : " -- the magazine is full"));
        std::fflush(stdout);
        return true;
    }
    // (ALL THREE RECORD KEYS ARE THE PLAYERS' TOO since 2026-10-23, user: "the player.bat doesnt have the recording
    //  function? add the recording/ video player into player.bat" -- the take opens in the video editor as ever)
    if (e.key == Input::Key::R && recChord) {
        toggleRecording();
    }
    // -- [F9] RECORDS, AND NO MODE CAN TAKE IT --------------------------
    //
    // (user 2026-09-21: "the recording function doesnt work in the fps
    //  mode. make it work please.")
    //
    // IT DID WORK -- on ctrl+R, which --rec-test confirms reaches the
    // recorder with the rifle up. That is the wrong answer to the report
    // anyway: a chord is not reachable with the left hand on WASD and the
    // right on the mouse, and a key you have to be TOLD about is a key
    // that does not work for the person who was not told.
    //
    // So the recorder gets one of its own. F9 is what a recorder is bound
    // to nearly everywhere, it is nowhere near the movement hand, and it
    // is free on both sides of the fence -- this engine uses F1 and F3,
    // Falcor's own SampleApp takes F2, F5 and F12. R and ctrl+R keep every
    // meaning they had; this only adds a way in that no level, no weapon
    // and no future binding can take away.
    if (e.key == Input::Key::F9 && !consoleOpen_) {
        toggleRecording();
        return true;
    }
    // -- [F5] THE VIEW (user 2026-10-12: "make sure that f5 lets us go in 3rd person, then front
    //    facing person, then back to first person. similar to how minecraft does it") ------------
    // First person -> behind -> in front -> first person. Taken BEFORE Falcor's SampleApp sees it,
    // which is the shader reload's key there (see the F9 note above). See tickThirdPerson.
    if (e.key == Input::Key::F5 && !consoleOpen_) {
        if (e.type == KeyboardEvent::Type::KeyPressed) {
            view_ = (view_ + 1) % 3;
            static const char *kViews[3] = {"first person", "third person (behind)", "third person (front)"};
            std::printf("view: %s\n", kViews[view_]);
            std::fflush(stdout);
        }
        return true;
    }
    // -- [ENTER] RECORDS TOO (user 2026-10-01: "let the keybind enter be the
    //    record button") --------------------------------------------------
    // Both Enters. Not while the console, a menu or the video editor has
    // the keyboard -- and NOT FOR A MOMENT AFTER THE CONSOLE SHUTS: Enter
    // is what runs a command and closes the box, inside the GUI pass, so
    // the same press can arrive here with the console already closed and
    // would start a take nobody asked for.
    // -- [B] BUILD MODE (user 2026-10-04: "let me put it in the game with
    //    the b keybind. when pressing b, I can see a hologram of the house
    //    in front of me ... pressing enter to put the house in its place. I
    //    can do ctrl + z to undo an action") ------------------------------
    // B shows the hologram where the crosshair meets the ground (see
    // updateBuildHolo) and hides it again; ENTER, while it is up, puts the
    // house there and closes the mode -- and takes Enter from the recorder
    // for exactly that long; CTRL+Z takes the newest one away, any time.
    // ...RUN.BAT'S ONLY since the terrain rip (user 2026-10-21: "bring the blue cottage back to the b keybind only on
    // run.bat"): the cottage loads on --build-mode, which only run.bat passes -- see ForestApp::loadBuildHouse.
    // ...AND [B] LEFT UNBOUND since 2026-10-27 (user: "remove the cottage from the b keybind"): with no cottage loaded
    // (loadBuildHouse, V2_BUILD_COTTAGE) the key falls through -- nothing happens and nothing is printed
    // ...AND THE CABIN ON IT SINCE 2026-10-29 (user: "take cabin.vox in downloads... and put it on the b keybind")
    // ...THE BARRELS ONLY since 2026-11-02 (user: "remove the tall cabin from the keybind. only have the barrel on it. when
    // pressing b, there should be a hologram for the barrel, before placing it"): the wheel steps barrel 1 / 2, Enter sets
    // it down where the hologram stands (updateBarrelHolo / placeBarrel); the cabins already standing stay
    // (the players' build too since 2026-11-02 -- loadBarrels)
    // ...THE FIRE LOOKOUT AGAIN since 2026-11-19 (user: "can you find that firewatch like tower and put it on the b key...
    // remove the barrels from the b key.. on run.bat you can find the tower with the barrel and axe on the table. can you
    // port in that version into my earth.bat"): [B] holds up the lookout's hologram (houseKinds_[0], cabin.vox -- its axe on
    // its table comes with it, houseAxeModel_), Shift+wheel raises it, Enter puts it down WITH run.bat's barrel standing on
    // its floor (towerBarrel); the barrels keep [1] / [2]
    // ...AND [B] TAKES THE STANDING LOOKOUT DOWN FIRST (user 2026-11-19: "let me press b to remove the current tower and
    // select a new one to place"): the hologram going up, the newest lookout standing is taken away -- the undo's way, its
    // barrel and its trees with it, Ctrl+Shift+Z puts it back -- so the one Enter puts down is the new one
    if (e.key == Input::Key::B && !e.hasModifier(Input::Modifier::Ctrl) && !consoleOpen_ && !menuOpen_ && houseModel_ >= 0) {
        if (!buildMode_) {
            for (size_t q = houses_.size(); q-- > 0;)
                if (houses_[q].kind == 0) {
                    std::rotate(houses_.begin() + std::ptrdiff_t(q), houses_.begin() + std::ptrdiff_t(q) + 1, houses_.end());
                    const bool down = undoHouse();
                    std::printf("build: %s\n", down ? "the standing lookout taken down -- place the new one" : "nothing to take down");
                    break;
                }
        }
        buildMode_ = !buildMode_;
        buildKind_ = 0;
        buildModelSent_ = false;   // (the barrel's hologram may have been the last one sent)
        buildBarrelSent_ = -1;
        std::printf("build: %s\n", buildMode_ ? "hologram up -- enter to place, b to cancel: the fire lookout" : "cancelled");
        std::fflush(stdout);
        return true;
    }
    if (buildMode_ && (e.key == Input::Key::Enter || e.key == Input::Key::KeypadEnter) && !consoleOpen_ &&
        !menuOpen_ && std::chrono::steady_clock::now() - consoleClosedAt_ > std::chrono::milliseconds(250)) {
        placeHouse();   // (the lookout and its barrel -- see [B] above; a barrel 2026-11-02 to 11-19)
        buildMode_ = false;
        std::fflush(stdout);
        return true;
    }
    // CTRL+SHIFT+Z REDOES (user 2026-11-02: "also give me a ctrl + shift + z to redo something") -- the last house Ctrl+Z
    // took away, back up where it stood (redoHouse)
    if (e.key == Input::Key::Z && e.hasModifier(Input::Modifier::Ctrl) && e.hasModifier(Input::Modifier::Shift) &&
        !consoleOpen_ && !menuOpen_ && !opt_.playerBuild && houseModel_ >= 0) {
        const bool redone = redoHouse();
        std::printf("build: %s\n", redone ? "redid the last undo" : "nothing to redo");
        std::fflush(stdout);
        return true;
    }
    if (e.key == Input::Key::Z && e.hasModifier(Input::Modifier::Ctrl) && !consoleOpen_ && !menuOpen_ && !opt_.playerBuild &&
        houseModel_ >= 0) {
        const bool undone = undoHouse();
        std::printf("build: %s\n", undone ? "undid the last placement" : "nothing to undo");
        std::fflush(stdout);
        return true;
    }
    // ...AND WITH THE SETTINGS OPEN (user 2026-10-07: "let me record even when the
    // settings menu is open. and make sure you record the settings menu") -- the 3D
    // settings are drawn by the tone map, into the very frame the recorder reads, so
    // the take shows them. (A text field that has the keyboard never gets here: Falcor
    // hands every key to ImGui while it wants one.)
    // ENTER MADE THE ITEM ON SHOW (user 2026-10-12) -- LEFT CLICK does now (user 2026-10-17: "instead of pressing enter
    // to craft something, replace it with left click"; see the mouse handler). Enter is still swallowed while the
    // showcase is up, so the old habit does not start a recording (the record key is Enter too)
    // (...BUT NOT OVER THE INVENTORY -- user 2026-11-29: "I cant record the screen when in the inventory. fix this": nothing
    //  there was ever made with Enter, so the record key is the recorder's again; the crafting menu keeps the swallow)
    if (craftOpen_ && !invMode_ && !consoleOpen_ && (e.key == Input::Key::Enter || e.key == Input::Key::KeypadEnter)) return true;
    // (NOT IN THE PLAYERS' BUILD -- user 2026-10-21: "double check that player.bat doesnt have any developer tooling":
    //  ctrl+R and F9 were already a developer's; Enter, the third record key, had been left open)
    // ...AND BACK IN IT, all three (user 2026-10-23: "add the recording/ video player into player.bat")
    if (bindHit(e.key, kBindRecord) && !consoleOpen_ &&
        !videoEdit_.isOpen() &&
        std::chrono::steady_clock::now() - consoleClosedAt_ > std::chrono::milliseconds(250)) {
        toggleRecording();
        return true;
    }
    // [K] -- THE STACK BADGE'S FOUR NUMBERS. Free at the time of writing
    // and next to nothing else; see the panel for what it holds. The water
    // panel deliberately has NO key any more ("a key that keeps moving is
    // worse than no key"), and the difference is that this one was asked to
    // be reachable: "let me adjust the display number".
    if (bindHit(e.key, kBindStack) && !consoleOpen_ && !opt_.playerBuild) {
        stackPanelOpen_ = !stackPanelOpen_;
        // THE SIGHTS COME BACK DOWN WITH THE PANEL. The tick box that holds
        // them up is drawn on that card and nowhere else, so leaving it set
        // would weld the gun to the eye with no visible control to clear
        // it. See HeldItem::adsHold.
        if (!stackPanelOpen_) held_.adsHold = false;
        // ...AND THE CURSOR IS FREED WITH IT (user 2026-10-12: "when pressing k, free up the cursor" -- "im trying
        // to edit the feather while in the e menu"): the panel is the hand item's pose, its sliders want the pointer
        if (stackPanelOpen_ && looking_) setCapture(false);
        std::printf("v2: stack badge panel %s\n",
                    stackPanelOpen_ ? "open" : "closed");
    }
    // -- CTRL+C BAKES THE LAMPS ----------------------------------------
    //
    // (user 2026-09-17: "let me type ctrl + c to copy the new bulb
    // positions and ctrl + v to paste them into the code editor".)
    //
    // AS THE SOURCE LINES THEY LIVE ON, ready to paste between the braces
    // of World::kLevelBulbSeed. Not a config file and not a save: this
    // engine bakes by pasting -- the asset editor's [C] does it with a strip
    // table and the pose card does it with a HeldPose -- because a tuned
    // number that only exists in a running process dies with it.
    //
    // TO THE CONSOLE AS WELL, ALWAYS. assetedit.h's note is the reason:
    // OpenClipboard fails outright while another program holds it, and a
    // copy that silently did nothing is worse than no copy.
    if (e.key == Input::Key::C && e.hasModifier(Input::Modifier::Ctrl) && !consoleOpen_ &&
        world_.levelOn()) {
        std::string out;
        for (const Vec3 &b : world_.levelBulbs())
            out += fmt("            { %.2ff, %.2ff, %.2ff },\n", b.x, b.y, b.z);
        if (out.empty()) out = "            // (none placed)\n";
        std::printf("v2: %zu bulb(s) -- paste into World::levelBulbSeed()\n%s",
                    world_.levelBulbs().size(), out.c_str());
        std::fflush(stdout);
        ImGui::SetClipboardText(out.c_str());
        return true;
    }
    // -- NO SCREENSHOT KEY -------------------------------------------
    //
    // (user 2026-09-22: "remove the 6 keybind completely. no screenshots.")
    //
    // 6 AND P ARE BOTH GONE, and so is the readback behind them. It was put
    // on 6 an hour earlier, crashed the game on the first press, and could
    // not be reproduced here in four separate ways -- so what is removed is
    // a feature that was not working and had no diagnosis. --shot still
    // exists and is untouched: that is a command-line capture the test
    // harness drives, it quits on the next line, and it has never been the
    // thing that broke.
    // WHERE YOU ARE -- see showCoords_. Free of the console and the menu
    // for the reason every other bare key here is: a letter typed into the
    // console must reach the console.
    if (bindHit(e.key, kBindCoords) && !consoleOpen_ && !opt_.playerBuild) showCoords_ = !showCoords_;
    // THE MAP, top right (user 2026-10-24: "let me toggle with the m keybind") -- on the keybind list's dev lines since
    // 2026-10-25 ("m = map")
    // ...THE MAP VIEW SINCE 2026-10-25 ("when the player presses m, the map pans to a high veiwpoint in the sky") -- see
    // setMapView
    if (e.key == Input::Key::M && !consoleOpen_ && !opt_.playerBuild) setMapView(!mapView_);
    // THE CRAFTING GRID: [E] opens it, [E] again puts it away -- see tickCraft.
    // ...AND THE ESC MENU NEVER EATS IT (user 2026-10-18: "tom was complaining the keybind was not working"): [E] over
    // the ESC menu was ignored, and the menu stays up behind a click back into the game (that click only takes the
    // mouse) -- in the shipped build of that morning ESC was still the three-press ladder, so a player who pressed it
    // once and clicked back in walked on with the menu open somewhere behind them and a dead [E]. Now [E] puts the
    // menu away (as ESC's second press does) and opens the grid.
    // ...[X] SINCE 2026-10-25 (the tap -- above); a craft key rebound to another lands here. And [E] THE INVENTORY, the
    // same showcase in its other mode (openShowcase)
    if (bindHit(e.key, kBindCraft) && e.key != Input::Key::X && !consoleOpen_) {
        if (pauseOpen_) {
            setRoomOpen(false);
            setCapture(true);
        }
        openShowcase(false);
    }
    // E PLACES A BENCH, NOT THE INVENTORY (user 2026-11-29: "remove the ui on e. (keep in code). when the player presses e, have
    // him have the crafting bench to place down. then left click to place" -- "put it on water and earth.bat"): E makes a
    // bench and carries it until the left click sets it down; E again takes it away (player/app_mapedit.cpp benchPlaceKey).
    // Not in a level, a vehicle or a menu. kEInventory brings the inventory back on E
    constexpr bool kEInventory = false;
    if (!kEInventory && bindHit(e.key, kBindInventory) && !consoleOpen_) {
        if (e.type == KeyboardEvent::Type::KeyPressed && !pauseOpen_ && !quitting_ && !car_.on && !world_.levelOn() && !craftOpen_)
            benchPlaceKey();
        return true;
    }
    if (bindHit(e.key, kBindInventory) && !consoleOpen_) {
        if (pauseOpen_) {
            setRoomOpen(false);
            setCapture(true);
        }
        // (ITS SLOTS IN A RING since 2026-11-20 -- "set it up like the original inventory... just in a circular pattern
        //  instead of a grid": tickCraft lays the inventory's row round a circle)
        openShowcase(true);
    }
    if (bindHit(e.key, kBindHelp) && !opt_.playerBuild) printHelp();
    std::fflush(stdout);
    // ...AND NOTHING FALLS THROUGH TO FALCOR IN THE PLAYERS' BUILD (user 2026-10-18, the leftover binds): a press
    // answered false here goes on to SampleApp::handleKeyboardEvent, whose own keys are a developer's -- ctrl+Space
    // FREEZES THE PICTURE (mRendererPaused; ctrl is fly-down and Space the jump, so a player can hit it), Z held is
    // the pixel magnifier, F12 writes a screen capture, V flips vsync and resets its clock, F2 hides the UI, Space and
    // Pause pause its clock. The game polls its own held keys (WASD, jump, sprint, crouch) from the input state, which
    // Falcor fills BEFORE asking here, so swallowing the event costs them nothing.
    return opt_.playerBuild;
}

#if V2_LIVE
// Guarded like the frame -- see onFrameRender in app_frame.cpp
bool ForestApp::onMouseEvent(const MouseEvent &e) {
    struct Call { ForestApp *app; const MouseEvent *e; bool taken; } call{this, &e, true};
    if (!v2::liveGuardedCall([](void *p) { auto *c = static_cast<Call *>(p); c->taken = c->app->mouseBody(*c->e); }, &call))
        v2::liveFaultCaught("the mouse");
    return call.taken;
}

bool ForestApp::mouseBody(const MouseEvent &e) {
#else
bool ForestApp::onMouseEvent(const MouseEvent &e) {
#endif
    // ...NOR ANY MOUSE EVENT behind the buy panel (its buttons are ImGui's, which sees the mouse first)
    if (v2::licenseUnlock().blocking()) return true;
    if (webMouse(e)) return true;   // (the web panel's while it is up -- ui/app_web.cpp)
    // ...AND NO MOUSE BUTTON OR WHEEL EITHER while dead (the look is the cursor, not an event)
    if (deathAtMs_ >= 0.0 && e.type != MouseEvent::Type::Move) return true;
    if (quitting_) return true;   // see onKeyEvent
    // The editor's window covers the screen, so ImGui has every event it
    // wants already; whatever it passed on is not the game's either.
    if (videoEdit_.isOpen()) return true;
    // THE MAP VIEW TAKES THE MOUSE (user 2026-10-25: "dont let the player handle any of the player controls while in map
    // mode like the wasds, or mouse buttons"): no button, wheel or look is the player's while it is up
    if (mapView_ && !menuOpen_ && !consoleOpen_) return true;
    // THE MAP EDITOR'S BUTTONS AND WHEEL while it is on (fps.bat [Tab] -- player/app_mapedit.cpp)
    if (editMouse(e)) return true;
    // ...NOR THE VR SHOWCASE'S (vr.bat: "the player should not be able to control a player here") -- the menus' own clicks
    // still go through, so Esc's menu can quit
    // ...BUT THE PAGE'S MOUSE IS (user 2026-11-06: "let me have access to the same controls like scroll and drag with the
    // mouse"): its OrbitControls -- a left drag turns the camera round the headset (a window's height of drag is a full
    // turn, as three's is) and up and down (from just over the floor to near overhead), the wheel goes in and out over
    // the page's 3 to 11 (kVrZoomMin/Max). The cursor is never captured here (setCapture), so it drags like a page.
    if (vrOrbit() && !menuOpen_ && !consoleOpen_ && !pauseOpen_ && !videoEdit_.isOpen()) {   // (the editor's own mouse while it is up)
        if (e.type == MouseEvent::Type::Wheel) {
            // X + THE WHEEL RUNS THE DAY, as in the game (user 2026-11-06: "let me scroll the lighting with x + scroll
            // wheel just like in the actual game") -- the same clock_.nudgeSpeed the wood's X + wheel calls
            if (kXKeyOn && getInputState().isKeyDown(Input::Key::X)) {
                // (THE CLOCK STANDS STILL here -- "keep the lighting still on vr.bat", 2026-11-06 -- so X + the wheel
                //  STEPS the time, half an hour a notch, rather than speeding a clock that does not run)
                clock_.scrubHours(e.wheelDelta.y > 0.0f ? 0.5f : -0.5f);   // (half an hour a notch: the sun visibly moves -- user: "well now x + scroll doesnt work")
                return true;
            }
            // ICON.BAT'S ROOM: the wheel zooms, shift + the wheel steps the take (ui/app_room.cpp iconRoomWheel). Either
            // axis -- Windows may turn Shift + the wheel sideways
            {
                const bool iShift = getInputState().isKeyDown(Input::Key::LeftShift) || getInputState().isKeyDown(Input::Key::RightShift);
                if (iconRoomWheel(e.wheelDelta.y != 0.0f ? e.wheelDelta.y : e.wheelDelta.x, iShift)) return true;
            }
            // THE WHEEL ZOOMS (user 2026-11-06: "make the zooming in and out using the scroll wheel on the mouse") --
            // over the [L] slider's range; no drag (W/S up and over, A/D round it -- tickCinema)
            cinemaZoom(e.wheelDelta.y);
            cineZoom_ = clampf(cineZoom_, kVrZoomMin, kVrZoomMax);
            return true;
        }
        // THE MOUSE TURNS IT ON ASSET.BAT (user 2026-11-28: "let me rotate the objects with the mouse, not the wasds"): hold the
        // left button in the room and drag -- sideways round the model (a full width ~ a full turn), up and down over it
        // (eye level to kVrElevMax) -- what A/D and W/S did, which no longer move asset.bat's camera (tickCinema). vr.bat's
        // showcase keeps its keys and no drag. (A click on a panel never gets here: ImGui has those first)
        const bool roomDrag = vrTrees();
        if (e.button == Input::MouseButton::Left && e.type == MouseEvent::Type::ButtonDown) {
            if (vrCursorFree_) vrCursorFree_ = false;   // (a click in the scene hides the cursor again; the next Esc frees it)
            if (roomDrag) vrDrag_ = true, vrDragX_ = e.pos.x, vrDragY_ = e.pos.y;
            return true;
        }
        if (e.button == Input::MouseButton::Left && e.type == MouseEvent::Type::ButtonUp) {
            vrDrag_ = false;
            return true;
        }
        if (roomDrag && vrDrag_ && e.type == MouseEvent::Type::Move) {
            const float dx = e.pos.x - vrDragX_, dy = e.pos.y - vrDragY_;
            vrDragX_ = e.pos.x, vrDragY_ = e.pos.y;
            // (TWICE AS SENSITIVE -- user 2026-12-01: "make the click and drag twice as sensitive in cinema mode": half a width
            //  is a full turn, was a whole width; the up and down x2 with it)
            cineAzUser_ -= dx * 12.5664f;   // (drag right: the model turns right under the hand)
            cineElevGoal_ = clampf(cineElevGoal_ + dy * 5.0f, kVrElevMin, kVrElevMax);   // (drag down: over its top)
            cineSteered_ = true;
            return true;
        }
        if (!roomDrag) vrDrag_ = false;
        return true;
    }
    // AN `if` WITH NO BODY BINDS TO THE NEXT STATEMENT, and the next
    // statement here is the whole wheel. There used to be a
    //
    //     if (e.type == MouseEvent::Type::ButtonDown) quitArmed_ = false;
    //
    // on this line. quitArmed_ went when ESC became a ladder of three, and
    // eight of the nine places that cleared it were statements of their own
    // and came out cleanly; this one was the tail of an `if`, and taking it
    // left the test behind. The wheel block below then ran only for an
    // event that was a ButtonDown AND a Wheel, which no event is -- so the
    // wheel did nothing at all, and there was no error and no warning,
    // because `if (a) if (b) {...}` is perfectly good C++.
    //
    // Reported as "I cant scroll to any other tool".
    // THE WHEEL IS THE PANEL'S WHILE IT IS UP (user 2026-11-19: "when zooming in and out on the minimap... it also zooms
    // out on the jet. fix this"): the minimap reads the wheel through ImGui (drawMinimap), which has it first -- so the
    // game takes none of it then: no vehicle camera zoom, no hand's item step, no day speed
    if (e.type == MouseEvent::Type::Wheel && gCapPanelOpen) return true;
    // (...and the /help list owns it while it is up under the T box -- ui/app_hud.cpp: not the tools in the hand)
    if ((e.type == MouseEvent::Type::Wheel || e.type == MouseEvent::Type::ButtonDown || e.type == MouseEvent::Type::ButtonUp) &&
        consoleOpen_ && v2HelpIsOpen())
        return true;   // (...its clicks too: a pill runs its command -- no swing, no grab of the mouse)
    if (e.type == MouseEvent::Type::Wheel) {
        // X IS A HELD MODIFIER, and it is POLLED rather than tracked from
        // key events: a stuck flag after an alt-tab that swallowed the key
        // release would silently turn every later scroll into a time change.
        // The input state reports the key's state now, and a window without
        // focus reports it released.
        if (kXKeyOn && getInputState().isKeyDown(Input::Key::X) && !opt_.playerBuild) {
            xWheeled_ = true;   // (not a tap: the crafting menu stays as it is -- see the X key)
            clock_.nudgeSpeed(e.wheelDelta.y > 0.0f);
            char lbl[24];
            clock_.speedLabel(lbl, sizeof(lbl));
            std::printf("v2: day/night %s\n", lbl);
            std::fflush(stdout);
            return true;
        }
        // THE ASSET EDITOR'S DECK: THE WHEEL DOES NOTHING (user 2026-10-29: "remove the scroll wheel from the asset
        // editor"; it stepped the trees from 10-26) -- [,] [.] step them, and the hand stays bare (see deckHandWas_)
        if (world_.staged() && !gHomeRoom && !deckCow() && !redstoneOn() && !consoleOpen_ && !menuOpen_) return true;   // (redstone.bat too -- user 2026-12-12 "I cant scroll to the tools"; asseteditor.bat's animals: the wheel is the game's -- the hand's items, as on earth.bat)
        // [B] BUILD MODE: THE WHEEL STEPS THE BUILDING, SHIFT + THE WHEEL RAISES AND LOWERS IT (user 2026-11-02: "let me
        // cycle through the buildings using the scroll wheel. when I do shift + scroll wheel... that adjusts they position
        // of the building like before") -- the fire lookout, the cozy cabin (houseKinds_), round and round; the height a
        // voxel a notch, ten with Ctrl too (it was the bare wheel's since 2026-10-04: "have the vox model go up and down
        // the y axis"). A shifted wheel may come sideways (wheelDelta.x -- see menuNotch below). The hologram and the
        // house Enter puts down both read them (updateBuildHolo).
        if (buildMode_ && !menuOpen_) {
            const bool shiftBuild = getInputState().isKeyDown(Input::Key::LeftShift) ||
                                    getInputState().isKeyDown(Input::Key::RightShift);
            const float d = e.wheelDelta.y != 0.0f ? e.wheelDelta.y : shiftBuild ? e.wheelDelta.x : 0.0f;
            const int notch = d > 0.0f ? 1 : d < 0.0f ? -1 : 0;
            if (notch == 0) return true;
            // (THE BARE WHEEL RAISES IT AGAIN, user 2026-11-19: "bring back the mechanic where I can scroll wheel the tower
            //  up or down" -- shift + the wheel still does too)
            {
                const bool ctrlBuild = getInputState().isKeyDown(Input::Key::LeftControl) ||
                                       getInputState().isKeyDown(Input::Key::RightControl);
                buildLiftVox_ += notch * (ctrlBuild ? 10 : 1);
                std::printf("build: height %+d voxels (%+.1f m)\n", buildLiftVox_, double(buildLiftVox_) * VOXEL_M);
            }
            std::fflush(stdout);
            return true;
        }
        // THE BARE WHEEL CHANGES TOOLS, which is what it does in the
        // engine this hand was ported from. It used to ZOOM, and every
        // stray scroll threw the accumulated film away and left the view at
        // some field of view nobody chose -- the note that said "the bare
        // wheel does nothing" was the fix for that, and the field of view
        // still belongs to the slider in the settings menu. This is not a
        // return to the zoom: it is the hotbar, and with nothing in the
        // hand it still does nothing.
        // CINEMA: the wheel is the follow camera's distance -- see cinemaZoom --
        // while it is following something. Otherwise, flying, it is the
        // flight speed, as it is out of cinema (user 2026-09-30: "let me
        // adjust the flight speed in cinema mode").
        if (cinema_ && (cineSlot_ >= 0 || !player_.fly)) {
            cinemaZoom(e.wheelDelta.y);
            return true;
        }
        // IN A VEHICLE: the wheel is the chase camera's distance (user 2026-11-17: "let me zoom out of the vehicle with the
        // scroll wheel. the cinema is setup in a similar way") -- out 15% a notch down, in up; kept between rides
        // (...ON SHIFT + THE WHEEL NOW, THE BARE WHEEL THE HAND -- user 2026-12-01: "have the scroll wheel change the hand held
        //  items. have the zoom in and out be shift + scroll wheel": in the canoe, where the hand is out, the bare wheel goes
        //  through it; in the other vehicles it does nothing. Either axis -- Windows may turn Shift + the wheel sideways)
        if (car_.on && !menuOpen_ && !consoleOpen_) {
            const bool zShift = getInputState().isKeyDown(Input::Key::LeftShift) || getInputState().isKeyDown(Input::Key::RightShift);
            const float zNotch = e.wheelDelta.y != 0.0f ? e.wheelDelta.y : e.wheelDelta.x;
            if (zShift) {
                const float notch = zNotch > 0.0f ? -1.0f : zNotch < 0.0f ? 1.0f : 0.0f;
                carZoom_ = std::clamp(carZoom_ * std::pow(1.15f, notch), kCarZoomMin, kCarZoomMax);
            } else if (carSpec_.name == "canoe" && held_.ready() && zNotch != 0.0f) {
                cycleHandInRow(zNotch > 0.0f ? 1 : -1);
            }
            return true;
        }
        // FLYING: SHIFT + the wheel is the flight speed -- see
        // Player::nudgeFlySpeed. The BARE wheel changes tools in flight as
        // on the ground (user 2026-10-02: "I cant scroll to a new item in my
        // hand when in flight. fix"); it used to be the speed, and the
        // hotbar waited until you landed. In cinema (no hand) it is still
        // the speed, modifier or not.
        const bool shiftHeld = getInputState().isKeyDown(Input::Key::LeftShift) ||
                               getInputState().isKeyDown(Input::Key::RightShift);
        // ...BUT WITH THE CRAFTING MENU UP, SHIFT + THE WHEEL GOES BETWEEN ITS ROWS (user 2026-10-25: "shift + scroll to
        // scroll to the top section of the crafting menu. as well as the future bottom section") -- up the wheel, up a
        // row; flying or not (the flight speed waits for the menu to close)
        // ...AND A SHIFTED WHEEL MAY COME SIDEWAYS (user 2026-10-28: "shift + scroll doesnt work anymore in the menus"):
        // Windows and a mouse's own software turn Shift + the wheel into a horizontal scroll -- wheelDelta.x, y zero --
        // which this read as no notch (and the bare branch below as a step LEFT). The menus take either axis.
        const float menuNotch = e.wheelDelta.y != 0.0f ? e.wheelDelta.y : e.wheelDelta.x;
        // (...AND NOT THE INVENTORY AT ALL -- user 2026-11-26: "I cant use the scroll wheel on the inventory while
        //  sprinting": Shift is the sprint, and this branch swallowed every notch the inventory's ring was owed. With the
        //  inventory up the wheel goes on to the ring below, Shift or not, either axis)
        if (craftOpen_ && shiftHeld && !invMode_ && !consoleOpen_ && !menuOpen_ && !cinema_) {
            // ...ROUND AND ROUND (user 2026-10-25: "let the player endlessly scroll up/down and recycle the rows in the e
            // menu"): past the top row the bottom one, as the 3 x 3 grid draws them (it stopped at the ends)
            // (NOT IN THE INVENTORY -- user 2026-11-20: "remove the shift + scroll wheel mechanic from the inventory ui": its
            //  ring turns on the bare wheel only; the crafting menu keeps Shift + the wheel between its rows)
            if (menuNotch != 0.0f && !invMode_) cycleCraftRow(menuNotch > 0.0f ? 1 : -1, true);
            return true;
        }
        // THE CINEMA'S FREE FLIGHT: THE BARE WHEEL ZOOMS, SHIFT + IT IS THE SPEED (user 2026-12-01: "when in cinema mode, let me adjust the speed of the camera wit...") --
        // the lens (gCineLensGoal), a seventh a notch, up in, down out
        if (cinema_ && player_.fly && !shiftHeld) {
            if (e.wheelDelta.y != 0.0f) {
                gCineLensGoal = clampf(gCineLensGoal * (e.wheelDelta.y > 0.0f ? 1.15f : 1.0f / 1.15f), 0.5f, 8.0f);
                if (fabsf(gCineLensGoal - 1.0f) < 0.03f) gCineLensGoal = 1.0f;   // (the plain lens is reachable again)
            }
            return true;
        }
        // (...IN F5 SHIFT + THE WHEEL IS THE CAMERA'S DISTANCE now -- user 2026-12-01, see below -- so the flight's speed there is
        //  CTRL + the wheel; in first person Shift + the wheel as before)
        const bool ctrlFly = getInputState().isKeyDown(Input::Key::LeftControl) || getInputState().isKeyDown(Input::Key::RightControl);
        if (player_.fly && (cinema_ || (((shiftHeld && view_ == 0) || (ctrlFly && view_ != 0)) && !menuOpen_ && !craftOpen_))) {   // (the inventory's wheel first)
            // (either axis: Windows may turn Shift + the wheel sideways -- see menuNotch)
            player_.nudgeFlySpeed(menuNotch > 0.0f ? 1.0f : menuNotch < 0.0f ? -1.0f : 0.0f);
            std::printf("v2: flight speed x%.2f\n", player_.flySpeedMul);
            std::fflush(stdout);
            return true;
        }
        // THE CRAFTING SHOWCASE: the wheel steps through what can be made -- see cycleCraftItem
        if (craftOpen_) {
            if (menuNotch != 0.0f) cycleCraftItem(menuNotch > 0.0f ? 1 : -1);
            return true;
        }
        // ...AND IN F5 THE BARE WHEEL IS THE CAMERA'S DISTANCE (user 2026-10-25: "let me zoom out with the scroll wheel in
        // 3rd person"): up comes in, down goes out, a seventh a notch, kThirdMinM..kThirdMaxM -- CTRL + the wheel changes
        // the tool there (there are no number keys for it)
        const bool ctrlHeld = getInputState().isKeyDown(Input::Key::LeftControl) ||
                              getInputState().isKeyDown(Input::Key::RightControl);
        // (...ON SHIFT + THE WHEEL NOW -- user 2026-12-01: "have the scroll wheel change the hand held items. have the zoom in
        //  and out be shift + scroll wheel": the bare wheel goes on to the hand below, as in first person. Either axis)
        (void)ctrlHeld;
        if (view_ != 0 && !mapView_ && !cinema_ && !menuOpen_ && shiftHeld) {
            if (menuNotch != 0.0f)
                thirdDistM_ = clampf(thirdDistM_ * (menuNotch > 0.0f ? 1.0f / 1.15f : 1.15f), kThirdMinM, kThirdMaxM);
            return true;
        }
        // (...NOT IN A VEHICLE: the kit is only to hand once you are out -- user 2026-11-14, "spawn an axe and a hunting
        //  rifle. only accessible when the user exits a vehcile")
        // (...EITHER AXIS, user 2026-11-26 -- "I cant use the scroll wheel on the inventory while sprinting": Shift held for
        //  the sprint turns the wheel sideways -- wheelDelta.x, y zero -- and "y > 0 ? 1 : -1" stepped every notch the
        //  same way. menuNotch reads either; a zero notch is no step)
        // (A /bench's tool hanging over its blueprint, the crosshair on that bench: the wheel goes through the tools --
        //  player/app_mapedit.cpp benchWheel; user 2026-11-29: "letr me scroll to the axe with the scroll wheel")
        if (!menuOpen_ && !car_.on && !consoleOpen_ && menuNotch != 0.0f &&
            benchWheel(player_.eyePosition(), forward(), menuNotch > 0.0f ? 1 : -1))
            return true;
        if (held_.ready() && !menuOpen_ && !car_.on && menuNotch != 0.0f) {
            cycleHandInRow(menuNotch > 0.0f ? 1 : -1);   // (the held item's inventory row -- see cycleHandInRow)
            std::printf("v2: hand %s\n", held_.name());
            std::fflush(stdout);
        }
        return true;
    }

    // THE 3D SETTINGS TAKE THE MOUSE BACK ON A CLICK (after an alt-tab, say) -- the
    // rows are aimed with the crosshair; tickVolume3d reads the button itself
    if (menuOpen_ && settings3d_ && !looking_ && e.type == MouseEvent::Type::ButtonDown) {
        setCapture(true);
        volDragRow_ = -2;   // ...and that press grabs no row
        return true;
    }
    // The mouse belongs to whichever panel is up.
    // ...EXCEPT THE SETTINGS WHEN THEY ARE THE PAUSE PANEL'S WINGS (2026-10-07): ESC
    // opens the two together, and handing every click to the settings here kept it
    // from ever reaching the balls below (user: "the main menu buttons dont work").
    // The wings read the mouse themselves (tickVolume3d polls the input state), so
    // the balls can have the click event.
    if ((menuOpen_ && !pauseOpen_) || waterPanelOpen_ || biomeMenu_ || creditsOpen_ || gCapPanelOpen || gSrvPanelOpen) return false;

    // -- IN THE ROOM, A CLICK IS A BUTTON PRESS AND NOTHING ELSE --------
    //
    // Before the capture rule below, because in the room the FIRST click
    // has to work: there is nothing to look around at, and a pause menu
    // that ignores the first thing you do is a pause menu that feels
    // broken.
    if (pauseOpen_ && e.type == MouseEvent::Type::ButtonDown &&
        e.button == Input::MouseButton::Left) {
        // -- ...UNLESS THE POINTER IS NOT OURS YET, AND THAT EXCEPTION IS
        //    THE WHOLE OF THE DISCORD BUG (user 2026-09-14) -----------
        //
        // "if the player comes back from discord after clicking on it, it
        // cant click off the discord button."
        //
        // A LOOP, AND A TIGHT ONE. The blue button opens Discord;
        // releaseMouseOffFocus sees the window go to the back and hands the
        // pointer over, so `looking_` is false. Clicking the game window to
        // come back is a ButtonDown, this branch runs BEFORE the
        // click-to-capture rule below, and the crosshair has not moved --
        // it is still resting on the blue ball. So the click that was meant
        // to return to the game pressed Discord again, which took the focus
        // away again, for ever.
        //
        // The note above is still right about the ordinary case: ESC opens
        // the panel without touching the capture, so `looking_` is true and
        // the first click still works. What it did not cover is a first
        // click whose job is to get the mouse back, which is every click
        // that follows an alt-tab.
        if (!looking_) {
            setCapture(true);
            swingArmed_ = false;
            return true;
        }
        // -- THE CLICK STARTS THE PRESS; THE PRESS DOES THE THING -------
        //
        // "it presses the button down and then executes the action. make
        // the button press at the right timing when the player hits."
        //
        // So the action is not run here. What happens here is that the
        // button starts travelling, and tickButtons fires the action on the
        // frame it BOTTOMS OUT -- which is the moment a real button closes
        // its contact. Doing it on the click instead means the room shuts,
        // or the program exits, before the button has visibly moved: the
        // animation would exist but nobody would ever see it.
        //
        // ONE AT A TIME. A second click while a press is in flight is
        // ignored rather than queued -- two buttons going down together is
        // a thing a hand cannot do, and the second of them would be acting
        // on a room the first one had already left.
        const int b = buttonUnderCrosshair();
        if (b >= 0 && btnPend_ < 0) {
            btnHeld_ = b;
            btnPend_ = b;
            btnAt_ = btnClock_ + kBtnDownSec;
        }
        return true;
    }

    // -- ON THE DECK, A CLICK PICKS THE SUBJECT OR GRABS A HANDLE -------
    //
    // Before the capture rule below, exactly as the room's button press is
    // and for the same reason: the first click has to work. It is gated on
    // `looking_` all the same -- the ray is cast from the CROSSHAIR, and
    // with a loose cursor the crosshair is not where the pointer is, so a
    // click that had not taken the mouse yet would pick whatever happened
    // to be in the middle of the screen.
    // -- CINEMA: left click follows a creature, right click lets go --------
    // See ui/app_cinema.inl. Every other use of the buttons -- the swing,
    // the bow, the gun, the bulb -- is off while it is on (the polled
    // block in app_capture.inl asks cinema_ too).
    if (cinema_ && !pauseOpen_ && e.type == MouseEvent::Type::ButtonDown) {
        if (!looking_) {
            setCapture(true);
            swingArmed_ = false;
            return true;
        }
        // (in the steering flight the left button HELD is the game's own mouse look -- applyMouseLook; a quick click, let go within a
        //  quarter second, still picks the life under the middle -- on its release, below)
        // (...AND IN A FOLLOWED SHOT the left button HELD drags the camera round it -- applyMouseLook, 2026-12-09; a quick click
        //  that barely moved still picks, on its release)
        if (e.button == Input::MouseButton::Left && (gCineSteerOn || (cinemaHoldsPlayer() && !deckVr())))
            gCineClickS = nowSeconds(), gCineDragPx = 0.0f;
        else if (e.button == Input::MouseButton::Left) cinemaPick();
        if (e.button == Input::MouseButton::Right) cinemaRelease();
        return true;
    }
    if (cinema_ && !pauseOpen_ && looking_ && e.type == MouseEvent::Type::ButtonUp && e.button == Input::MouseButton::Left &&
        gCineClickS > 0.0) {
        if (nowSeconds() - gCineClickS < 0.25 && gCineDragPx < 12.0f) cinemaPick();   // (a drag is not a pick)
        gCineClickS = -1.0;
        return true;
    }
    if (world_.staged() && !gHomeRoom && !deckCow() && looking_ && e.button == Input::MouseButton::Left) {
        if (e.type == MouseEvent::Type::ButtonDown) {
            if (edit_.click(pos_, Camera::direction(yaw_, pitch_))) {
                std::fflush(stdout);
                return true;
            }
        } else if (e.type == MouseEvent::Type::ButtonUp && edit_.dragging()) {
            edit_.release();
            return true;
        }
    }
    if (e.type == MouseEvent::Type::ButtonDown && e.button == Input::MouseButton::Left) {
        // Click to capture, the way a game does it. ESC gives it back.
        //
        // THE CLICK THAT CAPTURES IS NOT A SWING. processInput polls the
        // button rather than latching it here (see the note there), so all
        // this has to do is disarm: the axe waits for the button to come up
        // once before it will swing. Swinging at the wood the instant a
        // window is clicked into focus is not what that click means.
        if (!looking_) {
            // [K] CLOSES ON A CLICK OFF IT (user 2026-12-03: "when I click off the in hand ui settings, it adjust the slider. it
            // should click off the ui"): a click ImGui passed on missed the card, so the panel goes -- the capture below warps
            // the pointer to the middle of the screen, which is where the card's sliders sit
            if (stackPanelOpen_) {
                stackPanelOpen_ = false;
                held_.adsHold = false;
                std::printf("v2: stack badge panel closed (clicked off)%c", 10);
            }
            setCapture(true);
            swingArmed_ = false;
        } else if (barrelOpen_ >= 0 && !consoleOpen_ && !menuOpen_) {
            // A BARREL'S SCREEN (up, or coming up after its shake): the left click takes the item in the middle out into
            // the hand (barrelTake -- user 2026-11-02: "where the player can take it out by selecting"); over an empty
            // place, nothing (the right click puts it away now)
            // ...THE LEFT CLICK STORES NOW (user 2026-12-02: "instead of left click, make it right click on the item itself to
            // drag into inventory" + "left click the barrel to put an item in it"): on the barrel, what the hand held goes in
            // (clickBarrel -- craftPrevTool_ with the storage up); the right click on the item takes it out (barrelTake, below)
            clickBarrel();
            swingArmed_ = false;
        } else if (craftOpen_ && !consoleOpen_ && !menuOpen_) {
            // LEFT CLICK MAKES THE ITEM ON SHOW (user 2026-10-17; was Enter) -- it flies into you (gCraftAbsorb); over the
            // INVENTORY it takes it into the hand (invTake)
            if (invMode_) invTake();
            else craftMake();
        } else if (!craftOpen_ && !menuOpen_ &&
                   (   // (E's bench in hand: set down by the RIGHT click now -- benchRightClick)
                    redstoneClick(player_.eyePosition(), forward()) ||   // (redstone.bat: the lever flipped -- ui/app_redstone.cpp)
                    ((getInputState().isKeyDown(Input::Key::LeftShift) || getInputState().isKeyDown(Input::Key::RightShift)) &&
                     benchShiftGrab(player_.eyePosition(), forward())) ||   // (Shift + the left button held: a /bench carried)
                    benchLeftClick(player_.eyePosition(), forward()) ||   // (a /bench's built tool into the kit -- player/app_mapedit.cpp)
                    clickBarrel() || pickUpHouseAxe() || toggleHouseDoor() || pickUpCampfire() || pickUpTorch())) {
            // (a BARREL first: it shakes and opens -- clickBarrel -- and the punch does not go through it into the cabin)
            swingArmed_ = false;   // a campfire (or a placed torch) under the crosshair comes back into the kit -- the click is
                                   // not a swing
            // (a grown wheat plant is NOT taken here any more: the swing is, and the plant crumbles at its impact --
            //  see the struck block in app_capture.cpp)
        }
        return true;
    }
    if (e.button == Input::MouseButton::Right) {
        // Hold-to-look, kept from the earlier engines so the habit carries
        // -- but ONLY as a way of taking the pointer in the first place.
        // Once it is ours the right button belongs to the hand: it is what
        // draws the bow, and a bow that let go of the mouse every time you
        // loosed an arrow would be unusable. The habit is untouched for
        // anyone who uses it, since it was always about grabbing the view
        // from a loose cursor.
        if (e.type == MouseEvent::Type::ButtonDown) {
            if (!looking_) {
                holdLook_ = true;
                setCapture(true);
            } else if (!consoleOpen_ && !menuOpen_ && redstoneClick(player_.eyePosition(), forward())) {
                // (redstone.bat: the right click flips the lever too -- Minecraft's "use"; ui/app_redstone.cpp)
            } else if (barrelOpen_ >= 0 && !consoleOpen_ && !menuOpen_) {
                // A BARREL'S STORAGE (up, or coming up): the right click that opened it puts it away (user 2026-11-02:
                // "the player presses right click to open the storage. left click is only for storing items")
                // ...ITS THINGS LOWERED BACK IN FIRST (user 2026-12-02: "when the barrel closes, the object in the barrel
                // dissapears, when it should lower back into the barrel animation"): with the storage up, the close is
                // ASKED for (barrelOpenAtMs_ -2e9 -- ui/app_room.cpp kBarrelCloseAsk) and tickCraft sinks the things into
                // the barrel and closes it as they land; still shaking open (no screen yet), it closes at once
                // (...BUT ON THE ITEM ITSELF IT TAKES IT -- user 2026-12-02: "make it right click on the item itself to drag
                //  into inventory": barrelTake answers false off the item, and the click puts the storage away as before)
                if (craftOpen_) {
                    if (barrelOpenAtMs_ > -1.5e9 && !barrelTake()) barrelOpenAtMs_ = -2e9;   // (asked once: a second click changes nothing)
                } else {
                    closeBarrel();
                }
                rmbUsed_ = true;   // (the barrel's click: no bite or bow draw riding on it)
                return true;
            } else if (craftOpen_) {
                // RIGHT CLICK GOES TO THE OTHER ROW (user 2026-10-25: a second row over the first -- the wheel goes
                // along a row, LEFT CLICK makes the item)
                if (!consoleOpen_ && !menuOpen_) cycleCraftRow(1, true);
                return true;
            }
            // -- ...AND WITH SEEDS IN HAND IT PLANTS (user 2026-09-14) ---
            //
            // "have it where the player can right click tilled land with
            // seeds to place down seeds."
            //
            // AFTER THE CAPTURE, so the click that grabs a loose pointer is
            // not also a planting -- the same rule the left button's
            // click-to-capture follows, and for the same reason.
            //
            // BEFORE THE BOW, which is what the right button otherwise
            // means: plantSeed answers false unless seeds are in the hand
            // AND the crosshair is on turned earth, so the draw is
            // untouched by anything that is not both.
            // -- ...AND IT PICKS THE FRUIT ---------------------------
            //
            // (user 2026-09-17: "when the player right clicks on a apple or
            //  orange, the model appears in the right hand".)
            //
            // ON THIS BUTTON RATHER THAN ON THE SWING, which is where it
            // was and most of why it kept being reported as not working. A
            // pick is not a blow, and asking it as one made it answer at
            // the IMPACT FRAME of the left-click animation -- a quarter of
            // a second after the button went down, with the view already
            // carried by the swing, so the aim it judged was never the aim
            // the player took. It also hung a 0.9 m gate in front of every
            // axe stroke: an apple anywhere near the line was picked
            // instead of the trunk being chopped.
            //
            // BEFORE plantSeed AND BEFORE THE BOW, at no cost to either.
            // All three answer false unless their own thing is under the
            // crosshair, and a fruit, a patch of turned earth and a drawn
            // bow are three different things.
            // (a placed barrel under the crosshair: SHIFT + right click takes it back up, a right click opens its storage --
            //  user 2026-11-02: "the player presses right click to open the storage"; the pick-up moved onto Shift)
            else if (!menuOpen_ && (getInputState().isKeyDown(Input::Key::LeftShift) ||
                                    getInputState().isKeyDown(Input::Key::RightShift)) && pickUpBarrel()) {
            } else if (!menuOpen_ && !craftOpen_ && openBarrel()) {
                // (whatever is in the hand -- user 2026-12-02 -- and the click is the barrel's: no bite, no bow drawn with it)
                // (BEFORE THE BENCH -- user 2026-12-12: "the barrel isnt opening at all": E's bench carried, its set-down took
                //  every right click, refused or not, and the barrel under the crosshair never opened)
                rmbUsed_ = true;
            } else if (!menuOpen_ && !craftOpen_ && benchRightClick(player_.eyePosition(), forward())) {
                // (a /bench's bench under the crosshair: its pencil levitates, or comes back down -- player/app_mapedit.cpp)
            } else if (!menuOpen_ && !craftOpen_ && putBackHouseAxe()) {   // (the stone axe back on the cabin's table)
            } else if (!pickFruit() && !pickCarrot() && !placeCampfire() && !placeSteakOnFire() && !placeTorch())   // (a campfire in hand: set it
                                                                                  //  -- pickCarrot: a carrot, an onion or a
                                                                                  //  forest-floor apple, on the right button
                                                                                  //  since 2026-11-21
                                                                                  //  down; a steak on a campfire: laid on it; a
                                                                                  //  torch: one set down -- ui/app_room.cpp)
                plantSeed();
        } else if (e.type == MouseEvent::Type::ButtonUp && holdLook_) {
            holdLook_ = false;
            setCapture(false);
        }
        return true;
    }
    return false;
}

}  // namespace v2
