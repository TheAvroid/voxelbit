// ---------------------------------------------------------------------------
// app_capture.cpp -- the BODIES of the ForestApp methods declared in platform/app_capture.inl.
//
// The class is still declared in platform/app.h with platform/app_capture.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include <optional>
#include "platform/app_unit.h"

namespace v2 {
// THE CINEMA STEERS BY THE CURSOR (user 2026-12-01: "implement a new mechanic on cinema mode. that the camera moves where the cursor is. all I have to do is go forward with w key, and move directions with the mouse"):
// in the cinema's free flight the mouse moves a CURSOR, not the view -- gCineSteerX/Y, -1..1 across a disc of 0.3 of the
// window's height round its middle (+x right, +y up) -- and the camera turns toward it, the further out the faster
// (squared past a small dead middle, eased); W flies along the look, climbing and diving with it (Player::flyClimb).
// The cursor is drawn by drawCinemaLabel (so a clean recording has none). V2_CINE_STEER=0: the plain mouse look
float gCineSteerX = 0.0f, gCineSteerY = 0.0f;
float gCineLens = 1.0f, gCineLensGoal = 1.0f;   // (the cinema's zoom -- see app.h)
bool gCineSteerOn = false;
// HELD, IT TURNS HARDER (user 2026-12-01: "let me be able to click the circle in the middle, when I hold it down it makes the camera turns harder/more sensitive, let go for the currentl lower sensivitiy"):
// the left button down in the steering flight -- x2.5 the turn while held (a quick click still picks life to follow)
bool gCineBoost = false;
// HOW FAR THE MOUSE WENT WITH THE LEFT BUTTON DOWN in the cinema (pixels) -- a click that barely moved still picks (app_input.cpp)
float gCineDragPx = 0.0f;
static bool cineSteerWanted() {
    static const bool on = !(std::getenv("V2_CINE_STEER") && std::atoi(std::getenv("V2_CINE_STEER")) == 0);
    return on;
}
bool benchHolds(const Vec3 &p);   // (player/app_mapedit.cpp: a point inside a /bench -- the swing's wood thump)

// THE STREAMED GROUND'S SPOIL AND MATERIAL (app_actions.cpp) -- the swing reads them as the shaft does
uint8_t clipSpoil(const ClipGround &clip, const Vec3 &p, int r, std::vector<uint8_t> *vol, int *n, Vec3 *at,
                  uint32_t *matBase = nullptr);
// the swing's spoil's palette table (clipSpoil's earth swatch, a loose body's own), for the chip it spawns
static uint32_t gSpoilBase = 0u;
// THE METAL TOOLS' BITE (user 2026-12-12: "for the iron pick I want you to double the stone picks sphere when it takes chunks
// out of things (stone) for the diamond I want you to double the iron. do this for axe as well (wood)"): the stone tools'
// sphere (kDigRadiusVox) twice over for iron, twice that again for diamond -- by the tool in hand's name
static int toolDigR(const HeldItem &h, int stoneR) {
    if (!h.ready() || h.selected() < 0 || h.selected() >= h.count() || !h.tool(h.selected()).name) return stoneR;
    const char *n = h.tool(h.selected()).name;
    return std::strncmp(n, "iron ", 5) == 0 ? 2 * stoneR : std::strncmp(n, "diamond ", 8) == 0 ? 4 * stoneR : stoneR;
}
// ...AND WHAT IT TAKES OUT COMES OUT IN THE STANDARD CHUNKS (user 2026-12-12: "when the diamond/iron tools take chunks out
// of object.... break it up into the standard chunks still, (like the tree when it breaks apart)"): a bite's spoil cube
// (n^3, x + z*n + y*n*n, its middle at `at`, turned by `yaw` as spawnPiece turns a piece) split as a felled tree is -- about
// kFellChunkVox voxels a piece, irregular: seed voxels picked at random through it, every voxel to its nearest seed. Each
// piece is its own chip through the same door (spawnDebris). Spoil of fewer than two pieces' worth goes whole, as before.
// markGround: each a chunk of the streamed ground (Physics::markGroundChip). -> the first slot made (-1: none)
static int spawnSpoilChunks(World &world, Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &at, double nowMs,
                            float yaw, const Solid *src, uint8_t takes, float absorbR, uint32_t matBase, bool markGround) {
    std::vector<int> slots;
    const auto first = [&]() {
        if (markGround)
            for (const int s : slots) ph.markGroundChip(world.debrisBody(s));
        return slots.empty() ? -1 : slots.front();
    };
    const Vec3 kNo{0.0f, 0.0f, 0.0f};
    std::vector<int> solid;
    for (int i = 0; i < int(vol.size()); ++i)
        if (vol[size_t(i)] != mat::AIR) solid.push_back(i);
    const int pieces = int(solid.size()) / kFellChunkVox;
    if (pieces < 2 || n <= 0 || vol.size() != size_t(n) * size_t(n) * size_t(n)) {
        const int s = world.spawnDebris(ph, vol, n, at, kNo, kNo, nowMs, yaw, src, takes, absorbR, matBase);
        if (s >= 0) slots.push_back(s);
        return first();
    }
    const auto xyz = [n](int i, int *x, int *y, int *z) { *x = i % n, *z = (i / n) % n, *y = i / (n * n); };
    std::vector<int> seed(static_cast<size_t>(pieces), 0);
    for (int k = 0; k < pieces; ++k) seed[size_t(k)] = solid[size_t(std::rand()) % solid.size()];
    std::vector<int> owner(solid.size(), 0);
    std::vector<int> lo(size_t(pieces) * 3, n), hi(size_t(pieces) * 3, -1);
    for (size_t q = 0; q < solid.size(); ++q) {
        int x, y, z;
        xyz(solid[q], &x, &y, &z);
        int best = 0, bestD = INT_MAX;
        for (int k = 0; k < pieces; ++k) {
            int sx, sy, sz;
            xyz(seed[size_t(k)], &sx, &sy, &sz);
            const int d = (x - sx) * (x - sx) + (y - sy) * (y - sy) + (z - sz) * (z - sz);
            if (d < bestD) bestD = d, best = k;
        }
        owner[q] = best;
        int *l = &lo[size_t(best) * 3], *h = &hi[size_t(best) * 3];
        l[0] = std::min(l[0], x), l[1] = std::min(l[1], y), l[2] = std::min(l[2], z);
        h[0] = std::max(h[0], x), h[1] = std::max(h[1], y), h[2] = std::max(h[2], z);
    }
    const float cy = std::cos(yaw), sy = std::sin(yaw), half = 0.5f * float(n);
    // ONE WINDOW FOR THE WHOLE BITE (user 2026-12-12: "theres a hitch when the diamond pickaxe digs into the stone.
    // probably from the chunks"): measured live, a diamond bite's frame spent 26-50 ms in input and the next 31-60 ms in
    // physics (solver 12-31, debris update 19-27) -- each of ~20 pieces cut its OWN 3.2 m window (buildWindow, 32^3
    // samples) and every one was a static copy of the same hole that every piece then met. The corpse's and the felled
    // tree's answer (shatterFlyer, revealShatter): no window at birth (pieceWindow_ -2), then each piece onto a SHARED one
    // (World::shareWindow) -- the first cuts an 8 m cell, the rest join it; a chip keeps a box window while inside it.
    const auto spT = std::chrono::steady_clock::now();
    const int winWas = world.pieceWindow_;
    world.pieceWindow_ = -2;
    for (int k = 0; k < pieces; ++k) {
        const int *l = &lo[size_t(k) * 3], *h = &hi[size_t(k) * 3];
        if (h[0] < 0) continue;
        const int m = std::max(h[0] - l[0], std::max(h[1] - l[1], h[2] - l[2])) + 1;   // (its own cube)
        std::vector<uint8_t> cube(size_t(m) * size_t(m) * size_t(m), mat::AIR);
        for (size_t q = 0; q < solid.size(); ++q) {
            if (owner[q] != k) continue;
            int x, y, z;
            xyz(solid[q], &x, &y, &z);
            cube[size_t(x - l[0]) + size_t(z - l[2]) * size_t(m) + size_t(y - l[1]) * size_t(m) * size_t(m)] = vol[size_t(solid[q])];
        }
        // (its cube's middle, from the spoil's middle, in the spoil's own frame -- then turned as spawnPiece turns)
        const float ox = (float(l[0]) + 0.5f * float(m) - half) * VOXEL_M, oy = (float(l[1]) + 0.5f * float(m) - half) * VOXEL_M,
                    oz = (float(l[2]) + 0.5f * float(m) - half) * VOXEL_M;
        const Vec3 c{at.x + ox * cy + oz * sy, at.y + oy, at.z - ox * sy + oz * cy};
        const int s = world.spawnDebris(ph, cube, m, c, kNo, kNo, nowMs, yaw, src, takes, absorbR, matBase);
        if (s >= 0) slots.push_back(s);
    }
    world.pieceWindow_ = winWas;
    int joined = 0;
    for (const int s : slots) joined += world.shareWindow(ph, s, nowMs, /*mayBuild=*/true) ? 1 : 0;
    std::printf("  spoil    %zu voxels -> %zu chunks (%d on a shared window) in %.1f ms%c", solid.size(), slots.size(), joined,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - spT).count(), 10);
    std::fflush(stdout);
    return first();
}
// THE SWING'S WORLD (user 2026-10-13: "the players hand is still not taking out chunks of stone/rock"): the boulders
// were only ever in wideWalkWorld -- the rounds' and arrows' -- and the swing asked walkWorld, so a blow at a
// boulder went through it to the ground behind. Every tool's blow asks the wide world now, out this far.
static constexpr float kSwingWorldM = 8.0f;

// [M]'S SERVER PANEL (ui.bat only -- V2_SERVER_KEY, app_input.cpp; drawn by drawServerPanel): hands out the pointer while
// it is up and takes it back as it goes, as [L]'s does; one card in the middle at a time
bool gSrvPanelOpen = false;
static bool gCaptureBeforeSrv = false;
extern bool gCapPanelOpen;
void yPanelSound(ToolSounds &t, const std::string &dir, int k);   // (ui/app_gui.cpp)
void ForestApp::setServerPanelOpen(bool on) {
    if (on == gSrvPanelOpen) return;
    if (on && waterPanelOpen_) setWaterPanelOpen(false);
    if (on && gCapPanelOpen) closeCapPanelQuiet();
    gSrvPanelOpen = on;
    yPanelSound(toolSfx_, opt_.soundDir, on ? 0 : 5);
    if (on) {
        gCaptureBeforeSrv = looking_;
        if (looking_) setCapture(false);
        holdLook_ = false;
    } else {
        if (gCaptureBeforeSrv) setCapture(true);
        gCaptureBeforeSrv = false;
    }
}

void ForestApp::setWaterPanelOpen(bool on) {
    if (on == waterPanelOpen_) return;
    if (on && gSrvPanelOpen) setServerPanelOpen(false);
    waterPanelOpen_ = on;
    if (on) {
        captureBeforeWater_ = looking_;
        if (looking_) setCapture(false);
        holdLook_ = false;
    } else if (captureBeforeWater_) {
        setCapture(true);
        captureBeforeWater_ = false;
    }
}

// THE FRAME CAP PANEL (user 2026-10-07: "give me a cap setting on a 2d setting on the
// y button. thats all that should be there") -- a 2D panel with the one row; it
// hands out the pointer while it is up, like the water panel, and the cap is saved
// as it closes. See keybinds.h.
bool gCapPanelOpen = false;
static bool gCaptureBeforeCap = false;

bool gCapPanelQuiet = false;
extern bool gPanelHover;   // (ui/app_gui.cpp: the mouse on one of the panel's buttons -- the square cursor)   // (the next close is silent -- a teleport plays its own; see yPanelSound)
void yPanelSound(ToolSounds &t, const std::string &dir, int k);   // (ui/app_gui.cpp)

// (the panel put away without its close sound -- the exit's own is playing: beginQuit)
void ForestApp::closeCapPanelQuiet() {
    gCapPanelQuiet = true;
    setCapPanelOpen(false);
    gCapPanelQuiet = false;
}

void ForestApp::setCapPanelOpen(bool on) {
    if (on == gCapPanelOpen) return;
    // (one card in the middle at a time: [Y] coming up shuts [L]'s -- drawLPanel, 2026-11-22)
    if (on && waterPanelOpen_) setWaterPanelOpen(false);
    if (on && gSrvPanelOpen) setServerPanelOpen(false);
    gCapPanelOpen = on;
    // ITS 8-BIT CUES (user 2026-11-19: "add ui sounds from the 8 bit sound folder"): up, and down unless quieted
    if (on || !gCapPanelQuiet) yPanelSound(toolSfx_, opt_.soundDir, on ? 0 : 5);   // (5: Lose Item -- the panel going)
    gCapPanelQuiet = false;
    if (on) {
        gCaptureBeforeCap = looking_;
        if (looking_) setCapture(false);
        holdLook_ = false;
    } else {
        saveSettings();
        if (gCaptureBeforeCap) setCapture(true);
        gCaptureBeforeCap = false;
    }
}

bool ForestApp::editorKey(const KeyboardEvent &e) {
    switch (e.key) {
    case Input::Key::Escape: closeVideoEditor(); break;       // v1: Escape closes
    case Input::Key::Space: videoEdit_.togglePlay(); break;
    case Input::Key::Left: videoEdit_.step(-1); break;
    case Input::Key::Right: videoEdit_.step(1); break;
    // Del closes the gap (ripple), Backspace leaves it (lift) -- Resolve's pair; B or ctrl+B is its blade
    case Input::Key::Del: videoEdit_.deleteSelected(); break;
    case Input::Key::Backspace: videoEdit_.liftSelected(); break;
    case Input::Key::B: videoEdit_.cut(); break;
    case Input::Key::Z:
        if (e.hasModifier(Input::Modifier::Ctrl)) {
            if (e.hasModifier(Input::Modifier::Shift)) videoEdit_.redo();
            else videoEdit_.undo();
        }
        break;
    case Input::Key::Y:
        if (e.hasModifier(Input::Modifier::Ctrl)) videoEdit_.redo();
        break;
    // TAB+R STILL RECORDS. The panel goes and the next take starts,
    // so the key that made this take is the key that makes the next one.
    // (Plain R is the reload now -- see onKeyEvent.)
    case Input::Key::R:
        if (!e.hasModifier(Input::Modifier::Ctrl)) break;   // (ctrl+R -- tab+R is gone, user 2026-10-13)
        [[fallthrough]];
    case Input::Key::F9:
        closeVideoEditor();
        toggleRecording();
        break;
    default: break;
    }
    return true;
}

void ForestApp::setMenuOpen(bool on) {
    // Re-centre next time it is drawn. See menuPlaced_.
    if (on && !menuOpen_) menuPlaced_ = false;
    if (on == menuOpen_) return;
    if (on) {
        // THE 3D LAYOUT IS THE ONLY ONE (user 2026-10-07: "now remove the old ui
        // entirely. only the 3d one now" and "remove the \ switch from the ui") --
        // the 2D cards are never drawn again, whatever the last session left
        settings3d_ = true;
        captureBeforeMenu_ = looking_;
        // THE 3D LAYOUT KEEPS THE MOUSE (user 2026-10-07: "when in the settings ui,
        // let me using the in game cursor, not the html cursor") -- its rows are aimed
        // at with the crosshair, as the pause panel's buttons are. Only the 2D cards
        // hand out a pointer.
        if (settings3d_) {
            if (!looking_) setCapture(true);
        } else if (looking_) {
            setCapture(false);
        }
        holdLook_ = false;
    } else if (captureBeforeMenu_) {
        setCapture(true);
        captureBeforeMenu_ = false;
    }
    // Written as the menu closes, not only at shutdown: a crash or a killed
    // process must not cost the player what they just set.
    if (!on) {
        rebindAct_ = -1;   // a keybind line left waiting gives up with the menu
        saveSettings();
    }
    menuOpen_ = on;
}

// THE MENU POINTER (see app_capture.inl): the ring, the filled disc, and the window procedure that answers with them
// (made on first use, held in FILE statics -- constant-initialised, so blink takes them, and a reload resets them: a tweak
//  to the shape below is drawn again at once)
static HCURSOR gRingCursor = nullptr, gDiscCursor = nullptr;   // (the disc unused since the fill was taken off)
// ...AND NO WINDOWS CURSOR AT ALL once the game draws the ring itself (user 2026-11-19: "the ui circle seems different then
// the ingame circle"): ForestApp::onAfterGuiRender (ui/app_hud.cpp) draws the HUD ring's own inverting pass at the mouse,
// over the GUI, and says so here on its first frame. An old Falcor.dll (no patch 18) never calls it, so the ring below stays
// ...OFF AGAIN (user 2026-11-19, earth.bat: "why does the game lag when i open the ui?" -> "do the fix"): a pointer drawn in
// the frame moves at the frame's real rate -- ~23-40 a second behind the panel on earth.bat -- and frame generation either
// trails it or has to go off; Windows' own ring moves at once and leaves frame generation on. kSoftPointer true: the drawn one
bool v2HelpIsOpen();   // ui/app_hud.cpp: the /help list is up under the T box
static constexpr bool kSoftPointer = false;
static std::atomic<bool> gSoftPointer{false};
bool v2SoftPointerOn() { return kSoftPointer && gSoftPointer.load(std::memory_order_relaxed); }   // (app_frame.cpp: frame generation)
bool v2SoftPointerSeen() {   // (true the first time)
    if (gSoftPointer.load(std::memory_order_relaxed)) return false;
    gSoftPointer = true;
    return true;
}
HCURSOR ForestApp::menuRingCursor(bool filled) {
    if (kSoftPointer && gSoftPointer.load(std::memory_order_relaxed)) return nullptr;
    // SMOOTH, AND NEVER FILLED (user 2026-11-19: "the circle looks like it has rough edges? smooth out the edges. also remove
    // the circle that fills in"): an inverting cursor is a 1-bit mask -- every pixel on or off, so its edge was a stair. A
    // 32-bit cursor has its own alpha: the ring is drawn here 4x4 supersampled, WHITE (it no longer inverts -- Windows
    // cannot do both) with a soft dark rim either side so it reads on the sky and on the dark wood alike. `filled` is
    // kept and ignored: hovering no longer changes it
    (void)filled;
    // ...THE CROSS AGAIN (user 2026-11-19, after the ring: "bring back the cross cursor"): Windows' own cross, as it was
    // before the ring; the ring is kept below (kRing true brings it back)
    // (...THE RING AFTER ALL -- the same day: "the cursor thats a circle in earth.bat... it looks smooth around the edges...
    //  but when I open the ui... its a cross cursor... make the circle cursor even when in the ui": the in-game crosshair's
    //  ring, here white with its soft dark rim -- a Windows cursor cannot be smooth AND invert, as the crosshair does)
    constexpr bool kRing = true;
    if (!kRing) return ::LoadCursor(nullptr, IDC_CROSS);
    const auto make = [] {
        constexpr int kW = 32, kSS = 4;
        // (NO DARK RIM -- user 2026-11-19: "can you remove the dark outline you have on the cursor when in the ui?": kRimA 0.55
        //  -> 0, the white ring alone)
        constexpr float kR = 12.0f, kLine = 3.0f, kRim = 1.4f, kRimA = 0.0f;   // (outer radius, the white line, the dark rim)
        BITMAPV5HEADER bh{};
        bh.bV5Size = sizeof bh, bh.bV5Width = kW, bh.bV5Height = -kW, bh.bV5Planes = 1, bh.bV5BitCount = 32;
        bh.bV5Compression = BI_BITFIELDS;
        bh.bV5RedMask = 0x00FF0000, bh.bV5GreenMask = 0x0000FF00, bh.bV5BlueMask = 0x000000FF, bh.bV5AlphaMask = 0xFF000000;
        void *bits = nullptr;
        HDC dc = ::GetDC(nullptr);
        HBITMAP color = ::CreateDIBSection(dc, reinterpret_cast<BITMAPINFO *>(&bh), DIB_RGB_COLORS, &bits, nullptr, 0);
        ::ReleaseDC(nullptr, dc);
        if (!color || !bits) return HCURSOR(nullptr);
        uint32_t *px = static_cast<uint32_t *>(bits);
        for (int y = 0; y < kW; ++y)
            for (int x = 0; x < kW; ++x) {
                float white = 0.0f, rim = 0.0f;
                for (int sy = 0; sy < kSS; ++sy)
                    for (int sx = 0; sx < kSS; ++sx) {
                        const float dx = float(x) + (float(sx) + 0.5f) / kSS - 16.0f, dy = float(y) + (float(sy) + 0.5f) / kSS - 16.0f;
                        const float d = std::sqrt(dx * dx + dy * dy);
                        if (d <= kR && d >= kR - kLine) white += 1.0f;
                        else if (d <= kR + kRim && d >= kR - kLine - kRim) rim += 1.0f;
                    }
                white /= float(kSS * kSS), rim /= float(kSS * kSS);
                const float a = white + rim * kRimA;   // (white over the dark rim -- they never share a sample)
                const float v = a > 1e-4f ? white / a : 0.0f;   // (its colour: white where the line is, black in the rim)
                const uint32_t A = uint32_t(std::lround(std::min(1.0f, a) * 255.0f));
                const uint32_t C = uint32_t(std::lround(v * float(A)));   // (premultiplied)
                px[y * kW + x] = (A << 24) | (C << 16) | (C << 8) | C;
            }
        HBITMAP mask = ::CreateBitmap(kW, kW, 1, 1, nullptr);
        ICONINFO ii{};
        ii.fIcon = FALSE, ii.xHotspot = 16, ii.yHotspot = 16, ii.hbmMask = mask, ii.hbmColor = color;
        HCURSOR c = ::CreateIconIndirect(&ii);
        ::DeleteObject(color), ::DeleteObject(mask);
        return c;
    };
    if (!gRingCursor) gRingCursor = make();
    return gRingCursor;
}
LRESULT CALLBACK ForestApp::crossProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && gHideCursor.load()) {
        ::SetCursor(nullptr);
        return TRUE;
    }
    if (msg == WM_SETCURSOR && LOWORD(lp) == HTCLIENT && gMenuCross.load()) {
        ::SetCursor(menuRingCursor(gMenuSquare.load()));
        return TRUE;
    }
    return ::CallWindowProcW(gGlfwProc, h, msg, wp, lp);
}

void ForestApp::updateMenuCursor() {
    if (!getWindow() || opt_.background) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (!hwnd) return;
    if (!gGlfwProc)
        gGlfwProc = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(hwnd, GWLP_WNDPROC,
                                                                 reinterpret_cast<LONG_PTR>(&crossProc)));
    // the T box: no pointer (gHideCursor) -- ...BUT ITS /help LIST WANTS ONE (user 2026-11-19: "enable the cursor when typing
    // /help"): a pill is clicked to run it (ui/app_hud.cpp drawConsoleBox)
    const bool helpUp = consoleOpen_ && v2HelpIsOpen();
    const bool hide = !looking_ && consoleOpen_ && !helpUp;
    // (and over [M]'s map: its freed pointer is the cross -- user 2026-10-25, "let the current cursor in map mode become the
    //  cross crosshair")
    // (...AND OVER THE SETTINGS PANEL -- user 2026-11-19: "when using the ui... it keeps the regular cursor... I want the
    //  cross cursor": gCapPanelOpen, Esc's panel)
    // (...AND ON A WEB PAGE -- user 2026-11-19: "when navigating the internet... give me the circle cursor")
    // (...AND OVER [L]'S PANEL -- user 2026-11-22: "give me the circle cursor" on the visual effects: waterPanelOpen_)
    // (...AND OVER ASSET.BAT'S [L] PANEL -- user 2026-11-28: "when on the l panel, make sure you give me the circle cursor":
    //  vrLPanel_, the room's line-up card; its buttons the square, as earth.bat's [L])
    const bool roomPanel = deckVr() && vrLPanel_;
    // (...AND OVER [K]'S CARDS -- user 2026-12-03: "when on the k menu, have the circle cursor still": stackPanelOpen_, the hand
    //  item and stack count cards; the square over their rows and pills, as [L]'s)
    const bool want = !hide && !looking_ &&
                      (biomeMenu_ || menuOpen_ || mapView_ || gCapPanelOpen || waterPanelOpen_ || gSrvPanelOpen || helpUp || (webOpen_ && webFocus_) ||
                       videoEdit_.isOpen() || roomPanel || stackPanelOpen_);   // (...AND IN THE VIDEO EDITOR -- user 2026-11-24: "give me the circle cursor as well")
    // (the square over the panel's buttons -- gPanelHover, ui/app_gui.cpp: set at once, not on the next mouse move)
    const bool square = want && (gCapPanelOpen || waterPanelOpen_ || gSrvPanelOpen || roomPanel || stackPanelOpen_) && gPanelHover;
    if (square != gMenuSquare.load()) {
        gMenuSquare = square;
        if (want && want == gMenuCross.load()) ::SetCursor(menuRingCursor(square));
    }
    if (want == gMenuCross.load() && hide == gHideCursor.load()) return;
    gMenuCross = want;
    gHideCursor = hide;
    POINT p{};
    RECT rc{};
    if (::GetCursorPos(&p)) {
        POINT c = p;
        if (::ScreenToClient(hwnd, &c) && ::GetClientRect(hwnd, &rc) && ::PtInRect(&rc, c)) {
            // -- THE FIRST [TAB] SHOWED THE WRONG POINTER (user 2026-10-07: "when
            //    pressing tab the first time, the cursor isnt displayed correct") ----
            // Windows only re-asks a window for its cursor on a mouse MOVE, so a
            // pointer released with the mouse still kept whatever the system last
            // had -- on the first release of a session, no cursor yet or the launch's
            // "app starting" one -- until the hand moved. So: visible, the cross set
            // now, and the pointer put back where it is, which makes Windows send
            // WM_SETCURSOR at once (crossProc answers it).
            if (want)
                while (::ShowCursor(TRUE) < 0) {}
            ::SetCursor(hide ? nullptr : want ? menuRingCursor(gMenuSquare.load()) : ::LoadCursor(nullptr, IDC_ARROW));
            ::SetCursorPos(p.x, p.y);
        }
    }
}

// THE SHOWCASE'S CURSOR (vr.bat -- see vrCursorFree_): hidden over the window while you watch, shown when Esc freed it or
// anything that wants a pointer is up ([L], [Y], the video editor, the console, a menu). Only on a change, so Windows'
// show count never drifts; a background (test) run never hides it.
void ForestApp::vrCursorApply() {
    // ([L] OPEN = THE POINTER IS YOURS, in either shelf -- 2026-11-28, user: "when I press l to switch to life, I lose the cursor":
    //  the animals' room walks with the game's capture, and leaving the trees' cinema for it took the mouse while [L] was still
    //  up. Whatever took it, it is let go while the panel is open; a click in the room takes it back once [L] is shut)
    if (vrLPanel_ && looking_ && !opt_.background) setCapture(false);
    const bool show = opt_.background || vrCursorFree_ || vrLPanel_ || gCapPanelOpen || videoEdit_.isOpen() || menuOpen_ ||
                      consoleOpen_;
    if (show == vrCursorShown_) return;
    vrCursorShown_ = show;
    if (show)
        while (::ShowCursor(TRUE) < 0) {}
    else
        while (::ShowCursor(FALSE) >= 0) {}
}

void ForestApp::setCapture(bool on) {
    // BACK IN THE WORLD IS BACK AT THE BOTTOM OF THE LADDER. Without
    // this, clicking in after two presses would leave the NEXT ESC on
    // the quit rung -- one press from the CRT collapse, with nothing
    // on screen to say so.
    if (on) escRung_ = 0;
    // A background instance never takes the cursor, whatever it is asked:
    // it exists to be measured, not driven, and the person at the keyboard
    // is using another window.
    if (opt_.background) on = false;
    // ...NOR DOES THE VR SHOWCASE (vr.bat): its mouse drags the camera round the headset, as the page's does -- a free
    // cursor (mouseBody)
    if (vrOrbit()) on = false;   // (the cow's room walks in first person: the game's own capture -- vrOrbit)
    if (on == looking_) return;
    looking_ = on;

    if (!getWindow()) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (on) {
        while (::ShowCursor(FALSE) >= 0) {}
        ::SetCapture(hwnd);
        centreCursor();
    } else {
        ::ReleaseCapture();
        // (THE MENU'S POINTER BEFORE IT IS SHOWN -- user 2026-11-19: "when pressing esc... the regular mouse cursor appears
        //  very briefly": shown here, the pointer was Windows' arrow until the next frame's updateMenuCursor set the
        //  menu's; that is asked now, with looking_ already off, so the first pointer seen is the menu's)
        updateMenuCursor();
        while (::ShowCursor(TRUE) < 0) {}
    }
}

bool ForestApp::applyMouseLook() {
    if (!looking_) return false;

    float rx = 0.0f, ry = 0.0f;
    if (!getWindow()) return false;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    // -- A MINIMISED WINDOW HAS NO CENTRE TO MEASURE AGAINST -----------
    //
    // The look here is a DELTA FROM THE MIDDLE OF THE CLIENT AREA, and a
    // minimised window's client rect is 0 x 0. So the middle is (0, 0) in
    // client space, every cursor position on the desktop is hundreds of
    // pixels away from it, and the camera is turned by that difference on
    // every frame for as long as the window stays down.
    //
    // FOUND BY A CAPTURE THAT CAME BACK BLANK. --room --shot-ui renders
    // minimised (main.cpp minimises any automated capture, deliberately),
    // and the pause room is the one place in this program that TAKES the
    // cursor rather than handing it back -- so those two together spun the
    // camera to pitch -89 and photographed the floor. Three renders of a
    // blank white wall, and the room was never the thing that was wrong.
    //
    // IT IS NOT ONLY THE HARNESS. Anybody who minimises the game with the
    // mouse captured is in the same state, and gets their view thrown at
    // the floor while they are not looking at it.
    if (::IsIconic(hwnd)) return false;
    RECT rc{};
    POINT p{};
    if (::GetClientRect(hwnd, &rc) && ::GetCursorPos(&p)) {
        const int cx = (rc.right - rc.left) / 2, cy = (rc.bottom - rc.top) / 2;
        if (cx <= 0 || cy <= 0) return false;   // ...and a zero-size client, however caused
        ::ScreenToClient(hwnd, &p);
        rx = float(p.x - cx);
        ry = float(cy - p.y);
        if (rx != 0.0f || ry != 0.0f) centreCursor();
    }
    if (rx == 0.0f && ry == 0.0f) return false;

    // -- A GIZMO DRAG TAKES THE MOUSE OFF THE CAMERA --------------------
    //
    // Not a special case bolted on: it is what dragging a handle MEANS.
    // v1 returns out of its mousemove the same way, with the same one-line
    // reason ("suppress camera look while dragging"). Turning your head at
    // the same time as pulling an arrow would move the handle under the
    // pointer and make the drag chase itself.
    //
    // The delta this hands over is the raw pixel pair, +right and +UP --
    // `ry` is already measured that way just below, where v1's browser
    // movementY had to be negated.
    if (edit_.dragging()) {
        edit_.dragBy(rx, ry, yaw_, pitch_);
        return false;   // the view did not move, so nothing to re-accumulate
    }
    // THE CINEMA RIG HAS THE CAMERA -- see ui/app_cinema.inl. Turning the
    // head you are not looking through would only change where the camera
    // comes back to.
    // ...BUT THE LEFT BUTTON HELD DRAGS THE CAMERA ROUND IT (user 2026-12-09: "when in cinema mode, let me drag the camera
    // with the left mouse click/hold. not wasds"): sideways round the subject, up and down over it -- what A/D and W/S did
    // (they no longer steer it, tickCinema) -- at asset.bat's drag rate: half the window's width a full turn, drag down to
    // go over its top. (asset.bat and vr.bat keep their own: app_input.cpp's room drag, vr.bat's keys)
    if (cinemaHoldsPlayer()) {
        if (cinema_ && !deckVr() && getInputState().isMouseButtonDown(Input::MouseButton::Left)) {
            const float w = float(std::max(1L, rc.right - rc.left)), h = float(std::max(1L, rc.bottom - rc.top));
            cineAzUser_ -= rx / w * 12.5664f;
            cineElevGoal_ = clampf(cineElevGoal_ - ry / h * 5.0f, kCineElevMin, kCineElevMax);
            cineSteered_ = true;
            gCineDragPx += fabsf(rx) + fabsf(ry);
        }
        return false;
    }
    // (the cinema's free flight: the mouse moves the steering cursor -- see gCineSteerX; the turn is processInput's)
    // (...BUT THE LEFT BUTTON HELD IS THE GAME'S OWN LOOK -- user 2026-12-01: "have it where when I left click on the circle,
    //  the camera moves with the mouse, just like in game": the cursor back in the middle and still, the view turned by the
    //  mouse at the game's sensitivity (slower through the cinema's zoom); let go and the steering takes over from there)
    const bool cineHeldLook = cinema_ && cineSteerWanted() && getInputState().isMouseButtonDown(Input::MouseButton::Left);
    if (cineHeldLook) gCineSteerX = gCineSteerY = 0.0f;
    if (cinema_ && cineSteerWanted() && !cineHeldLook) {
        const float rad = maxf(40.0f, 0.3f * float(rc.bottom - rc.top));
        float sx = gCineSteerX + rx / rad, sy = gCineSteerY + ry / rad;
        const float m = sqrtf(sx * sx + sy * sy);
        if (m > 1.0f) sx /= m, sy /= m;
        gCineSteerX = sx, gCineSteerY = sy;
        return false;
    }

    // Wrapped rather than left to grow: a long session spinning one way
    // otherwise walks yaw into the thousands, where a float's steps get
    // coarse enough to make the turn visibly notchy.
    // (slower by the sights' zoom -- the same mouse move crosses the same part of the screen)
    const float sens = opt_.sensitivity / adsZoom() / (cineHeldLook ? maxf(1.0f, gCineLens) : 1.0f);
    yaw_ = fmodf(yaw_ + rx * sens, 360.0f);
    if (yaw_ < 0.0f) yaw_ += 360.0f;
    // ...UPSIDE DOWN FACING YOURSELF (user 2026-10-21: "WHEN LOOKING up and down in third person when riding the horse,
    // the mouse direction is inverted"): F5's front view sets the camera out along your look and turns it back at you
    // (app_frame) -- so a look up put it overhead looking DOWN, and the view tilted against the mouse. Facing yourself
    // the vertical is taken the other way, and the picture follows the hand
    const float pitchSign = view_ == 2 ? -1.0f : 1.0f;
    pitch_ = clampf(pitch_ + pitchSign * ry * sens, -89.0f, 89.0f);
    moving_ = true;
    return true;
}

// FRAME WARP'S LATE LOOK -- see app_capture.inl. The same measurement as applyMouseLook (the cursor's offset from the
// client centre, which applyMouseLook put it back to at the top of this frame) and the same sensitivity, but nothing
// is moved: no centreCursor, no yaw_/pitch_.
// V2_FRAMEWARP_TEST_PX=<x>,<y>: a pretend cursor offset in pixels, for a headless run (which never takes the mouse).
bool ForestApp::peekMouseLook(float *dYawDeg, float *dPitchDeg) {
    *dYawDeg = *dPitchDeg = 0.0f;
    if (view_ != 0 || cinema_ || edit_.dragging() || !getWindow()) return false;
    float rx = 0.0f, ry = 0.0f;
    static const bool kTest = [] { const char *e = std::getenv("V2_FRAMEWARP_TEST_PX"); return e && *e; }();
    if (kTest) {
        std::sscanf(std::getenv("V2_FRAMEWARP_TEST_PX"), "%f,%f", &rx, &ry);
    } else {
        if (!looking_) return false;
        HWND hwnd = (HWND)getWindow()->getApiHandle();
        if (::IsIconic(hwnd)) return false;
        RECT rc{};
        POINT p{};
        if (!::GetClientRect(hwnd, &rc) || !::GetCursorPos(&p)) return false;
        const int cx = (rc.right - rc.left) / 2, cy = (rc.bottom - rc.top) / 2;
        if (cx <= 0 || cy <= 0) return false;
        ::ScreenToClient(hwnd, &p);
        rx = float(p.x - cx);
        ry = float(cy - p.y);
    }
    if (rx == 0.0f && ry == 0.0f) return false;
    const float sens = opt_.sensitivity / adsZoom();
    *dYawDeg = rx * sens;
    // (the pitch clamp applyMouseLook will apply, so the warp never looks past straight up or down)
    *dPitchDeg = clampf(pitch_ + ry * sens, -89.0f, 89.0f) - pitch_;
    return true;
}

// THE DRAW'S WORTH (user 2026-10-20: "3 different damage values for the bow and arrow that correspond the amount of time
// the player holds back the bow ... least amount of time = 3 shots. most amount of time is one shot. then the middle
// value as well for 2 shots"): by how long the string was held, on the bow's own three draw frames -- under a third of
// kBowDrawMs (frame 00) 3 shots to kill, under two thirds (01) 2, the full pull on screen (02) 1. `draw` is
// HeldItem::update's (f^2 + 2f)/3 of the held fraction f; this undoes it.
static int bowShots(float draw) {
    const float f = -1.0f + std::sqrt(1.0f + 3.0f * std::max(0.0f, draw));
    return f < 1.0f / 3.0f ? 3 : f < 2.0f / 3.0f ? 2 : 1;
}

bool ForestApp::loose(float draw) {
    const float k = clampf(draw, 0.0f, 1.0f);
    if (k <= 0.0f) return false;
    const Vec3 dir = forward();
    // The bow's own place in the frame, carried out along the view.
    // `carry` is what puts the launch point on the eye-through-bow ray:
    // scale the lateral offsets by however much further out kArrowLaunchM
    // is than the bow itself. Guarded, because a pose with the item at the
    // eye would divide by nothing. NOT called k -- that is the draw, a few
    // lines up, and it is what the shot is worth.
    const Vec3 ho = lastHeld_.cam;
    const float carry = kArrowLaunchM / maxf(0.02f, ho.z);
    const Vec3 from =
        pos_ + camRight() * (ho.x * carry) + camUp() * (ho.y * carry) + dir * kArrowLaunchM;
    const Vec3 aim = pos_ + dir * kArrowAimM;
    Vec3 v = aim - from;
    const float l = sqrtf(maxf(1e-8f, lengthSq(v)));
    v = v * (kArrowSpeed * k / l);
    v.y += kArrowUp * k;
    // STRAIGHT UP COMES STRAIGHT DOWN (user 2026-10-19: "sometimes it hits and sometimes it doesnt"): looking within
    // kArrowZenithDeg of the sky, the shaft goes up the vertical through your head, at the shot's own speed. Measured
    // before (/arrowself): the bow's place off to the right and the last degree the mouse cannot reach (pitch stops at
    // 89) brought a full draw down 9.8 m away and even a weak one 0.6 m off a body 0.52 m wide -- it hit only if you had
    // walked under it. Now it lands on you unless you move.
    static constexpr float kArrowZenithDeg = 5.0f;
    Vec3 from2 = from;
    if (dir.y >= cosf(kArrowZenithDeg * PI / 180.0f)) {
        from2 = Vec3(pos_.x, pos_.y + kArrowLaunchM, pos_.z);
        v = Vec3(0.0f, sqrtf(lengthSq(v)), 0.0f);
    }
    // POINT BLANK (user 2026-10-14: "when I shot a bear with an arrow, it didnt seem to register"): the shaft leaves
    // kArrowLaunchM out from the eye, and a bear biting you has its head nearer than that -- the flight began inside
    // or past it and never crossed its voxels. What stands between the eye and the launch point takes the shot.
    const int shots = bowShots(draw);
    if (const int hit = arrowKill(pos_, from, false, shots); hit != -1) {
        std::printf("v2: arrow away  draw %.2f  -- point blank, %s\n", double(k), hit == -2 ? "a kill" : "a hit");
        std::fflush(stdout);
        return true;
    }
    arrows_.launch(from2, v, shots);
    if (true) {
        std::printf("v2: arrow away  draw %.2f  %.1f m/s  -- %d shot%s to kill\n", double(k),
                    double(kArrowSpeed * k), shots, shots == 1 ? "" : "s");
        std::fflush(stdout);
    }
    return true;
}

// THE HEART AT THE END (user 2026-11-29: "when the player is close to death, play a heartbeat sound, high quality"): a real
// heart, sound/player/heartbeat.wav (Beeld en Geluid, CC BY-SA 3.0 -- tools/audio/heartbeat_loop.py), looping from the
// first frame, heard while one health point is all that is left. A file static, not a member, so blink takes it live
namespace {
// (TEMPORARY -- 2026-11-29, the sand posts along water.bat's river: once after a live reload, a 24 x 24 m patch 10 m
//  ahead of the eye, every 10 cm column's drawn texel, the walk's bare top, the DEM and the beach flag, to a file)
bool gShoreDumpDone = false;
vb::Ambience gHeartbeat;
bool gHeartTried = false;
// (...FROM THE SECOND-TO-LAST POINT, AND FASTER ON THE LAST -- user 2026-11-29: "have the heart beat start on the second to
//  last step. but on the last step, have the heartbeat a little faster": heartbeat.wav (~77 bpm) at 2 points, crossfaded to
//  heartbeat_fast.wav (~97 bpm, the same beats with the quiet between them shortened -- the pitch kept) at 1)
vb::Ambience gHeartFast;
bool gHeartFastTried = false;   // (its own: a live reload keeps gHeartTried set)
constexpr float kHeartGain = 0.85f, kHeartFadePerSec = 2.5f;
}   // namespace

// A CALL OVER 50 ms IN THE INPUT TICK SAYS WHICH (2026-10-30, the flight's 0.5-2 s "input" stalls)
static void slowCall(const char *what, std::chrono::steady_clock::time_point t0) {
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (ms > 50.0) std::printf("slow: %s %.0f ms\n", what, ms), std::fflush(stdout);
}
bool ForestApp::processInput(float dt) {
    // (--profile: GPU scopes over its parts -- 2026-11-28, the optimisation pass found ~3.5 ms of GPU recorded in here)
    std::optional<Falcor::ScopedProfilerEvent> piScope;
    auto piMark = [&](const char *nm) {
        if (!opt_.profile) return;
        piScope.reset();
        piScope.emplace(getRenderContext(), nm);
    };
    piMark("pi:look");
    const Falcor::InputState &in = getInputState();
    // BEFORE THE LOOK. applyMouseLook is what warps the cursor, so asking
    // afterwards would still spend one frame with the pointer in our fist.
    releaseMouseOffFocus();
    updateMenuCursor();   // the cross over the [G] and settings menus
    bool turned = applyMouseLook();
    // THE CINEMA TURNS TOWARD ITS CURSOR (see gCineSteerX): a fresh flight starts with the cursor in the middle
    const bool cineSteer = cinema_ && looking_ && !cinemaHoldsPlayer() && cineSteerWanted();
    {
        static float yawRate = 0.0f, pitchRate = 0.0f;
        if (cineSteer && !gCineSteerOn) gCineSteerX = gCineSteerY = 0.0f, yawRate = pitchRate = 0.0f;
        gCineSteerOn = cineSteer;
        // (the lens eases to the wheel's zoom -- 1 again out of the cinema's free flight)
        if (!cinema_) gCineLensGoal = 1.0f, gCineLens = 1.0f;
        else gCineLens *= powf(gCineLensGoal / gCineLens, 1.0f - expf(-8.0f * dt));
        if (cineSteer) {
            constexpr float kDead = 0.07f, kYawMax = 85.0f, kPitchMax = 55.0f;   // (deg/s at the disc's rim)
            const float m = sqrtf(gCineSteerX * gCineSteerX + gCineSteerY * gCineSteerY);
            const float t = m <= kDead ? 0.0f : (m - kDead) / (1.0f - kDead);
            const float g = m > 1e-4f ? t * t / m : 0.0f;
            const float k = 1.0f - expf(-5.0f * dt);
            // (slower through a long lens: the same push crosses the same share of the picture)
            // (the left button held: the mouse turns the view itself -- applyMouseLook -- and the steering's turn stops at once;
            //  was x2.5 the steering's turn, the same day)
            gCineBoost = in.isMouseButtonDown(Input::MouseButton::Left);
            const float lens = maxf(1.0f, gCineLens);
            if (gCineBoost) yawRate = pitchRate = 0.0f;
            yawRate += (gCineSteerX * g * kYawMax / lens - yawRate) * k;
            pitchRate += (gCineSteerY * g * kPitchMax / lens - pitchRate) * k;
            if (fabsf(yawRate) > 1e-3f || fabsf(pitchRate) > 1e-3f) {
                yaw_ = fmodf(yaw_ + yawRate * dt, 360.0f);
                if (yaw_ < 0.0f) yaw_ += 360.0f;
                pitch_ = clampf(pitch_ + pitchRate * dt, -89.0f, 89.0f);
                moving_ = true;
                turned = true;
            }
        }
    }

    // THE ARROWS NO LONGER SCRUB THE CLOCK (user 2026-10-13: "my fn key + wasds seem to adjust the sun? remove this" --
    // Fn + WASD is the arrows on their keyboard). They held Left/Right 1.5 h a second, Up/Down six times that.

    // (none of them while [M]'s map is up -- user 2026-10-25: "dont let the player handle any of the player controls
    //  while in map mode like the wasds")
    const bool mapHolds = mapView_;
    const bool sprint = bindDown(in, kBindSprint) && !mapHolds;   // the player's keys -- see platform/keybinds.h
    // Space is the editor's play key while it is up.
    const bool jump = bindDown(in, kBindJump) && !videoEdit_.isOpen() && !v2::licenseUnlock().blocking() && !mapHolds;
    // -- CROUCH IS CAPS LOCK, AND IT IS HELD --------------------------
    //
    // Straight off the JS engine's DEFBINDS, which has read
    // `crouch: 'CapsLock'` since 2026-08-05 -- it went C, then left Alt,
    // then here, and ui/keybinds.js still carries the migration that drags
    // saved bindings forward off the two dead keys.
    //
    // POLLED AND NOT TOGGLED, which is the whole reason this reads
    // isKeyDown rather than living in onKeyEvent beside F. Caps Lock
    // LATCHES A LIGHT ON THE KEYBOARD and nothing can stop it -- that
    // engine's input.js says so in as many words next to its
    // preventDefault: "preventDefault cannot stop CAPS LOCK toggling the OS
    // state". So the lamp will disagree with the crouch, and the only way
    // to keep the CROUCH honest is to read the physical key rather than
    // anything derived from it. Hold it down and you are down.
    // MOVING WITH THE SETTINGS UP (user 2026-10-07: "when Im in the settings, let me
    // run around still just like the home screen ui") -- the keys walk you unless a
    // settings field is taking typed text
    // (the web page focused: its keys only while one of its text fields -- or the address -- is typed in; otherwise
    //  W A S D walk, user 2026-11-19: "let me move with the wasds when the internet is open")
    const bool typing = (menuOpen_ && ImGui::GetIO().WantTextInput) ||
                        (webOpen_ && webFocus_ && (webAddrEditing_ || (web_ && web_->typingField())));
    const bool crouch = bindDown(in, kBindCrouch) && !typing && !mapHolds && !craftOpen_;   // (caps moves things in the menus)
    // Q HAS MOVED TO DROP (user 2026-09-07), which is where the JS engine
    // has always had it -- its DEFBINDS name KeyQ as `drop`. Control alone
    // descends in fly mode now; it was always the other half of that pair
    // and is the binding every other engine uses for it.
    // ...AND IT DESCENDS IN FLIGHT TOO, which is why that engine's BINDNAMES
    // calls the row "crouch / fly down" rather than "crouch". Control keeps
    // the job it was given on 2026-09-07; this is a second way down, not a
    // replacement for it.
    const bool down = (in.isKeyDown(Input::Key::LeftControl) && !mapHolds) || crouch;

    // WASD in the horizontal plane only -- looking up must not walk you
    // into the sky. The forward vector is flattened and renormalised rather
    // than used directly, or a steep pitch would shorten every stride.
    const Vec3 f = forward();
    Vec3 flat(f.x, 0.0f, f.z);
    flat = (lengthSq(flat) > 1e-6f) ? normalize(flat) : Vec3(0.0f, 0.0f, -1.0f);
    const Vec3 r = normalize(cross(flat, Vec3(0, 1, 0)));

    Vec3 move(0.0f, 0.0f, 0.0f);
    // A scripted walk drives the player exactly as W would, so the motion
    // vectors, the head bob and the collision are all the real ones.
    {   // ...after V2_WALK_AFTER frames standing, if set -- see the straight-line walk below
        static const int kStand = std::getenv("V2_WALK_AFTER") ? std::atoi(std::getenv("V2_WALK_AFTER")) : 0;
        static int standFrames = 0;
        if (opt_.shotWalk && ++standFrames > kStand) move += flat;
    }
    // ...and nothing while the cinema rig has the camera: a body you cannot
    // see, walking off somewhere the camera then has to fly back to.
    // ...nor behind the buy panel (drawBuyPanel), which holds the world still until it is paid for
    if (!typing && !videoEdit_.isOpen() && !cinemaHoldsPlayer() && !v2::licenseUnlock().blocking() && !mapHolds) {
        if (in.isKeyDown(Input::Key::W)) move += flat;
        if (in.isKeyDown(Input::Key::S)) move -= flat;
        if (in.isKeyDown(Input::Key::A)) move -= r;
        if (in.isKeyDown(Input::Key::D)) move += r;
    }
    if (lengthSq(move) > 1e-6f) move = normalize(move);
    // (the cinema's flight goes WHERE IT LOOKS: W along the whole look, its rise as the climb -- see gCineSteerX)
    player_.flyClimb = 0.0f;
    if (cineSteer && player_.fly && !typing && !videoEdit_.isOpen() && !mapHolds) {
        Vec3 v(0.0f, 0.0f, 0.0f);
        if (in.isKeyDown(Input::Key::W)) v += f;
        if (in.isKeyDown(Input::Key::S)) v -= f;
        if (in.isKeyDown(Input::Key::A)) v -= r;
        if (in.isKeyDown(Input::Key::D)) v += r;
        if (lengthSq(v) > 1e-6f) {
            v = normalize(v);
            move = Vec3(v.x, 0.0f, v.z);
            player_.flyClimb = v.y;
        }
    }
    // ON A HORSE THE KEYS ARE THE REINS (user 2026-10-20: "the w and s button are backwards") -- see rideMove
    if (bunnies_.ridden() >= 0 && !typing && !videoEdit_.isOpen() && !cinemaHoldsPlayer() && !mapHolds)
        move = rideMove(in.isKeyDown(Input::Key::W), in.isKeyDown(Input::Key::S), in.isKeyDown(Input::Key::A),
                        in.isKeyDown(Input::Key::D), dt);
    // IN THE CAR THE KEYS DRIVE IT (player/app_car.cpp, tickCar): read here, and the walk stands still
    if (car_.on) {
        const bool keys = !typing && !videoEdit_.isOpen() && !cinemaHoldsPlayer() && !mapHolds;
        car_.w = keys && in.isKeyDown(Input::Key::W), car_.s = keys && in.isKeyDown(Input::Key::S);
        car_.a = keys && in.isKeyDown(Input::Key::A), car_.d = keys && in.isKeyDown(Input::Key::D);
        // (Q / E turn it on the spot -- the bus, user 2026-11-12; Q's throw is off while you drive, app_input)
        car_.q = keys && in.isKeyDown(Input::Key::Q), car_.e = keys && in.isKeyDown(Input::Key::E);
        // (...but E LEAVES A BOAT, it does not turn it -- user 2026-11-28: "also make it e to leave the boat. not turn it")
        if (carSpec_.boat()) car_.e = false;
        car_.e = car_.e || (keys && carSpec_.heli() && in.isKeyDown(Input::Key::Space));   // (a helicopter climbs on SPACE too -- tickHeli)
        car_.boostKey = keys && (in.isKeyDown(Input::Key::LeftShift) || in.isKeyDown(Input::Key::RightShift));   // (the boost)
        car_.fire = keys && deathAtMs_ < 0.0 && !craftOpen_ && !menuOpen_ && in.isMouseButtonDown(Input::MouseButton::Left);   // (a jet's guns)
        car_.missileKey = keys && deathAtMs_ < 0.0 && in.isKeyDown(Input::Key::CapsLock);   // (...and its missiles)
        if (!carScript_.empty()) {   // (/car's held keys -- a test's)
            const auto has = [&](char k) { return carScript_.find(k) != std::string::npos; };
            car_.w = has('w'), car_.s = has('s'), car_.a = has('a'), car_.d = has('d'), car_.q = has('q'), car_.e = has('e');
            car_.boostKey = has('b');   // (b: Shift's boost)
            car_.fire = has('f');       // (f: the left button -- a jet's guns)
            car_.missileKey = has('m');   // (m: Caps Lock -- a jet's missiles)
        }
        move = Vec3(0.0f, 0.0f, 0.0f);
    }

    // -- AND A DEAD BODY ANSWERS TO WASD AND NOTHING ELSE ------------
    //
    // (user 2026-09-21: "the player can still control the player with the
    //  wasd keys. only the wasds should work breifly before being
    //  respawned".)
    //
    // GATED HERE RATHER THAN IN Player::update, which is the difference
    // between "the keys do nothing" and "the keys are not read". Sprint,
    // jump, the descent and the crouch all have a vertical or a speed in
    // them and the rise owns the vertical now -- see Player::dead -- so
    // they are dropped at the door. `move` survives untouched, which is
    // the whole of what was asked for.
    const bool dead = player_.dead || car_.on;   // (in the car: no sprint, jump or crouch either -- tickCar seats you)
    piMark("pi:move");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    const Vec3 before = player_.eyePosition();
    // V2_WALK_LOOPS=1: a TEST knob -- walk in slow widening loops from where you stand, sprinting, for the sink watch
    // below to meet every slope round a spot (user 2026-10-13: "I just sank in the ground full body ... I was walking")
    static const bool kWalkLoops = std::getenv("V2_WALK_LOOPS") != nullptr;
    if (kWalkLoops) {
        static float loopT = 0.0f;
        loopT += dt;
        const float a = 0.35f * loopT * (1.0f - 0.006f * loopT > 0.4f ? 1.0f - 0.006f * loopT : 0.4f);
        move = Vec3(cosf(a), 0.0f, sinf(a));
    }
    // (the plain walk -- no animal walls since 2026-10-17, user: "remove the barrier between the player and the life. remove
    //  the hitbox relationship that was implemented ealier": you walk through the life, as before 10-13)
    // ...THE LIFE ARE WALLS AGAIN, VOXEL FOR VOXEL (user 2026-10-19) -- see walkWorldWithLife
    WalkWorld lifeW = walkWorldWithLife();
    // ON THE DECK THE DECK IS THE FLOOR (clampToStage): the Tahoe ground under its x/z can stand above it
    if (world_.staged()) lifeW.terrain = nullptr, lifeW.edits = nullptr;
    // ...AND ON REDSTONE.BAT THE DECK IS THE WALKER'S GROUND TOO, as earth.bat's terrain is (user 2026-12-12: "the players
    // movement seems off. make sure to port the movement from earth.bat into redstone.bat"): with no terrain the walk found
    // no floor every step ("walked off a ledge" -- air grip, the fall clock running) and clampToStage only put the body
    // back after it. A flat standable solid at the deck's top, reaching well past its edges (the floor clampToStage
    // already keeps there), so the walk stands, steps, jumps and lands as on the ground. Not under it: flight ended below
    // the deck keeps its own floor (clampToStage's stageHoldY_)
    std::vector<Solid> deckWalk;
    if (world_.staged() && (redstoneOn() || gHomeRoom) && !player_.fly && player_.pos.y >= World::stageFloorY() - 0.05f) {   // (and the player's room's floor -- setHomeRoom)
        if (lifeW.solids && lifeW.solidCount > 0) deckWalk.assign(lifeW.solids, lifeW.solids + lifeW.solidCount);
        Solid deckFloor;
        deckFloor.cx = World::stageMinX() + 8.0f, deckFloor.cz = World::stageMinZ() + 8.0f;
        deckFloor.hx = deckFloor.hz = 1000.0f;
        deckFloor.top = World::stageFloorY();
        deckFloor.standable = true;
        deckWalk.push_back(deckFloor);
        lifeW.solids = deckWalk.data();
        lifeW.solidCount = int(deckWalk.size());
    }
    // V2_JUMP_LOOPS=1: a TEST knob -- and jump at every landing (the cabin's eave and walls, user 2026-10-30: "I keep getting
    // stuck in the corner of the cabin on the balcony")
    static const bool kJumpLoops = std::getenv("V2_JUMP_LOOPS") != nullptr;
    // HELD ON THE CABIN'S FLOOR UNTIL THE WALK HAS IT (user 2026-10-31: "when I spawn I seem to spawn through the floor and
    // fall to the ground to take damage. rather then spawning on the platform correctly"): a launch's spawn is placed
    // during the load, and the house's solids come with its voxels -- the first frames had no floor under the platform and
    // the body fell its 20.7 m. Stood on the spot, no fall, until the walk finds the floor there ten frames running (or
    // 20 s, whatever happens)
    // ...AND AFTER A TELEPORT, UNTIL THE PLACE IS IN (teleportTo's wait): the feet held where it put them; the place
    // settled (the loading screen's own test) eight frames running and a second gone, or kTpHoldMaxS, lets go -- onto the
    // ground the walk has there now (a /tp's height and the cabin's floor kept when they stand within reach of it)
    if (tpHoldS_ >= 0.0 && clip_.ok) {
        constexpr double kTpHoldMinS = 1.0, kTpHoldMaxS = 8.0;
        // (a later /tp y or /home's floor moves the body after teleportTo returns -- the held height follows it)
        if (std::fabs(float(double(player_.pos.x) + clip_.originX - tpHoldWX_)) < 0.01f &&
            std::fabs(float(double(player_.pos.z) + clip_.originZ - tpHoldWZ_)) < 0.01f)
            tpHoldY_ = player_.pos.y;
        const Vec3 feet(float(tpHoldWX_ - clip_.originX), tpHoldY_, float(tpHoldWZ_ - clip_.originZ));
        const bool settled = clip_.settled && gmesh_.queued == 0 && trees_.pendingRegions == 0 && trees_.grassReady();
        tpHoldRun_ = settled ? tpHoldRun_ + 1 : 0;
        const double age = nowSeconds() - tpHoldS_;
        player_.pos = feet, player_.vy = 0.0f, player_.onGround = true;
        if ((tpHoldRun_ >= 8 && age >= kTpHoldMinS) || age >= kTpHoldMaxS) {
            const float g = player_.groundHeight(lifeW, feet.x, feet.z, feet.y + 2.0f);
            if (std::isfinite(g) && g > feet.y - 3.0f) player_.pos.y = g + 0.02f;   // (onto it, not falling to it)
            pos_ = player_.eyePosition();
            std::printf("v2: teleport -- the place is in after %.2f s (%s)%c", age, tpHoldRun_ >= 8 ? "settled" : "the cap", 10);
            std::fflush(stdout);
            tpHoldS_ = -1.0;
        }
    }
    if (houseHoldMs_ >= 0.0 && clip_.ok) {
        const Vec3 feet(float(houseHoldWX_ - clip_.originX), houseHoldY_, float(houseHoldWZ_ - clip_.originZ));
        const float g = player_.groundHeight(lifeW, feet.x, feet.z, feet.y + 0.3f);
        houseHoldOk_ = std::fabs(g - (feet.y - 0.02f)) < 0.25f ? houseHoldOk_ + 1 : 0;
        player_.pos = feet, player_.vy = 0.0f, player_.onGround = true;
        if (houseHoldOk_ >= 10 || simMs_ - houseHoldMs_ > 20000.0) {
            std::printf("v2: on the cabin's floor -- %s\n", houseHoldOk_ >= 10 ? "the walk has it" : "gave up waiting (20 s)");
            std::fflush(stdout);
            houseHoldMs_ = -1.0;
        }
    }
    // IN A LEVEL (fps.bat -- user 2026-11-14: "have sprinting be the default... and shift is to slide"): you sprint
    // whenever you move, but not down the sights; the sprint key is the slide (Player::slideKey)
    const bool levelRun = world_.levelOn();
    const bool runNow = levelRun ? (held_.adsAmount() < 0.5f) : (sprint || kWalkLoops);
    player_.slideKey = levelRun && sprint && !dead;
    {   // V2_SLIDE_AT=<frame>: a TEST knob -- the slide key held from that frame for five
        static const int kSlideAt = std::getenv("V2_SLIDE_AT") ? std::atoi(std::getenv("V2_SLIDE_AT")) : -1;
        static int slideFrame = 0;
        ++slideFrame;
        if (kSlideAt >= 0 && slideFrame >= kSlideAt && slideFrame < kSlideAt + 5) player_.slideKey = levelRun;
    }
    const bool slidWas = player_.sliding();
    player_.update(lifeW, move, dead ? false : runNow, dead ? false : (jump || (kJumpLoops && player_.onGround)),
                   dead ? false : down, dead ? false : crouch, dt);
    if (player_.sliding() != slidWas) {
        std::printf("v2: slide %s at %.1f m/s\n", slidWas ? "over" : "STARTED", double(player_.speed())), std::fflush(stdout);
    }
    { const auto tq0_ = std::chrono::steady_clock::now(); pushOutOfLife(lifeW); slowCall("pushOutOfLife(life", tq0_); }
    {   // V2_PLAYER_TRACE=1: a MEASURING switch -- each frame the body's height, its rise, its footing and bounces, the
        // cave keep-out's move (2026-10-28: a walk in a cave rose 125 m up through the rock)
        static const bool kTrace = std::getenv("V2_PLAYER_TRACE") != nullptr;
        const float yWas = player_.pos.y;
        caveKeepOut();   // ...and never inside a cave's rock (world/app_cave.cpp)
        if (kTrace)
            std::printf("  ptrace   t %.0f ms feet %.2f vy %.2f onGround %d bounces %d inside %d step %.2f keepOut %+.2f\n",
                        double(simMs_), double(player_.pos.y), double(player_.vy), int(player_.onGround),
                        player_.bounceCount(), int(caveInside_), double(player_.stepUp), double(player_.pos.y - yWas));
    }
    // A FALLING TREE HURTS (user 2026-10-19: "add a mechanic where if the tree falls down on the player, the player takes
    // damage"): a felled tree's own voxels in your body's box, moving faster than kCrushMinV -- a log lying beside you
    // or one you walk into is ~0 m/s and does nothing. The faster the wood, the harder: 1 point at a walking pace, a
    // point more every kCrushPerPointV, so the top of a tall tree coming down (15 m/s and more) kills. Once a tree.
    // Asked every frame -- World::felledCrush keeps each body's last pose for the speed.
    {
        static constexpr float kCrushMinV = 2.5f, kCrushPerPointV = 3.0f;
        const float hw = player_.halfWidth;
        const Vec3 lo(player_.pos.x - hw, player_.pos.y + 0.05f, player_.pos.z - hw);
        const Vec3 hi(player_.pos.x + hw, player_.pos.y + player_.eyeHeight() + 0.1f, player_.pos.z + hw);
        Vec3 at;
        float v = 0.0f;
        double born = 0.0;
        const int s = world_.felledCrush(lo, hi, dt, &at, &v, &born);
        // (V2_CRUSH_LOG=1: every frame a felled tree is near -- what the crush test saw)
        static const bool kCrushLog = std::getenv("V2_CRUSH_LOG") != nullptr;
        if (kCrushLog) {
            float nearM = 0.0f;
            const int n = world_.felledNear(player_.pos, &nearM);
            if (n > 0 && nearM < 40.0f)
                std::printf("v2: crush probe -- %d felled, nearest centre %.1f m; in your box: %s at %.1f m/s  (feet %.2f, hp %d)\n",
                            n, double(nearM), s >= 0 ? "YES" : "no", double(v), double(player_.pos.y), vitals_.hp);
        }
        if (s >= 0 && v > kCrushMinV && !dead) {
            bool already = false;
            for (const auto &c : crushedBy_) already |= c.first == s && c.second == born;
            if (!already) {
                if (crushedBy_.size() >= 64) crushedBy_.erase(crushedBy_.begin());
                crushedBy_.emplace_back(s, born);
                const int points = std::min(kVitHpMax, 1 + int((v - kCrushMinV) / kCrushPerPointV));
                const int hp0 = vitals_.hp;
                vitals_.hurt(points * kVitDmgPerPoint, "a falling tree crushed you");
                std::printf("v2: a falling tree hit you at %.1f m/s -> %d hp lost (%d left)\n", double(v), hp0 - vitals_.hp,
                            vitals_.hp);
                std::fflush(stdout);
            }
        }
    }
    // THE SINK WATCH (user 2026-10-13: "I just sank in the ground full body. I didnt drop out of the world ... I was
    // walking"): standing, and the feet more than 30 cm under the ground DRAWN at their column (level 0's texel) -- one
    // line in the log, every ground under them, at most every 2 s; what it was is then in run.log
    // (...NOT IN A CAVE, where the feet are under the drawn hillside by design -- it fired every 2 s there, each time
    //  gathering every collider near for its report: a hitch every 2 s, user 2026-10-27 "Im experiencing hitching")
    if (clip_.ok && !player_.fly && !dead && player_.onGround && !caveInside_) {
        static double lastSinkMs = -1e9;
        const int fi = int(std::floor(player_.pos.x / VOXEL_M)), fj = int(std::floor(player_.pos.z / VOXEL_M));
        uint32_t tv = 0;
        if (clip_.texel0(std::llround(clip_.originX / VOXEL_M) + fi, std::llround(clip_.originZ / VOXEL_M) + fj, &tv) &&
            ClipGround::texelWater(tv) == 0) {
            const float drawn = clip_.datumY + float(tv & 0xFFFFu) * VOXEL_M;
            if (player_.pos.y < drawn - 0.3f && simMs_ - lastSinkMs > 2000.0) {
                lastSinkMs = simMs_;
                const double wx = clip_.originX + double(player_.pos.x), wz = clip_.originZ + double(player_.pos.z);
                const int rt = trees_.ok ? trees_.rockTopVox(wx, wz) : INT_MIN;
                const WalkWorld ww = walkWorld();
                std::printf("v2: SINK -- feet %.2f m under the drawn ground at world (%.2f, %.2f): feet %.2f drawn %.2f walk column %.2f "
                            "walk ground %.2f bare %.2f boulder %s | moving (%.2f, %.2f) at %.1f m/s\n",
                            double(drawn - player_.pos.y), wx, wz, double(player_.pos.y), double(drawn),
                            double(clip_.topAt(player_.pos.x, player_.pos.z)), double(walkGroundM(ww, player_.pos.x, player_.pos.z)),
                            double(clip_.datumY + float(clip_.bareTopVox(fi, fj) + 1) * VOXEL_M),
                            rt == INT_MIN ? "none" : std::to_string(clip_.datumY + float(rt) * VOXEL_M).c_str(), double(move.x),
                            double(move.z), double(std::sqrt((player_.eyePosition().x - before.x) * (player_.eyePosition().x - before.x) +
                                                             (player_.eyePosition().z - before.z) * (player_.eyePosition().z - before.z)) /
                                                   std::max(dt, 1e-4f)));
                std::fflush(stdout);
            }
        }
    }
    // A HARD LANDING HURTS (user 2026-10-18: "add realistic fall damage") -- Player measures the drop, Vitals::fall
    // prices it
    if (player_.fallCount() != playerFalls_) {
        playerFalls_ = player_.fallCount();
        const int hp0 = vitals_.hp;
        vitals_.fall(player_.lastFallM());
        std::printf("v2: fell %.1f m -> %d hp lost (%d left)\n", double(player_.lastFallM()), hp0 - vitals_.hp,
                    vitals_.hp);
        std::fflush(stdout);
    }
    {   // ...and a slide down a too-steep slope, logged where it starts and stops (see Player's steep_)
        static float slideFromY = 0.0f;
        static bool sliding = false;
        if (!sliding && player_.slideSpeed() > 0.0f) {
            sliding = true;
            slideFromY = player_.pos.y;
            std::printf("v2: slide starts, feet %.2f\n", double(player_.pos.y));
            std::fflush(stdout);
        } else if (sliding && player_.slideSpeed() <= 0.0f) {
            sliding = false;
            std::printf("v2: slide stops, feet %.2f (%.2f m down)\n", double(player_.pos.y), double(slideFromY - player_.pos.y));
            std::fflush(stdout);
        }
    }
    // THE MUSHROOM GIVES UNDER YOU -- see World::bounceMushroom
    if (player_.bounceCount() != mushBounces_) {
        mushBounces_ = player_.bounceCount();
        if (player_.bounceSlot() >= 0) world_.bounceMushroom(player_.bounceChunk(), player_.bounceSlot());
    }
    {   // V2_MUSH_TEST=1: bounce the nearest mushroom every 2 s and log its frames
        static const bool mushTest = std::getenv("V2_MUSH_TEST") != nullptr;
        static int mushFrame = 0;
        if (mushTest && ++mushFrame % 120 == 60) world_.bounceNearestMushroom(player_.eyePosition());
    }
    piMark("pi:bounces");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); world_.tickBounces(); slowCall("world_.tickBounces", tq0_); }
    // V2_WALK_MPS=v with --shot-walk: a TEST knob -- the scripted walk as a
    // straight line at v m/s along the starting heading, on the ground and
    // through anything in the way. The collided walk parks against the
    // first trunk and --fly crosses a wood in seconds; neither measures
    // what a walker meets (see V2_MARCH_STATS's sighting line).
    if (opt_.shotWalk) {
        static const float kWalkMps = std::getenv("V2_WALK_MPS") ? float(std::atof(std::getenv("V2_WALK_MPS"))) : 0.0f;
        static bool began = false;
        // IN WORLD METRES, not local: the streamed ground re-bases the local frame
        // every kRebaseM, and a local line kept here ran away past it -- each
        // frame put the player back where the OLD frame had them, a re-base again,
        // thousands of km in a 300 m/s test (2026-10-10)
        static double wx = 0, wz = 0;
        static float wdx = 0, wdz = 0;
        // V2_WALK_AFTER=<frames>: stand that long first -- the load's settling
        // and the walk measured apart (2026-10-06 lows pass)
        static const int kWalkAfter = std::getenv("V2_WALK_AFTER") ? std::atoi(std::getenv("V2_WALK_AFTER")) : 0;
        static int walkFrames = 0;
        // V2_WALK_STOP=<frames>: and stop after that many (counted from the start, as AFTER) -- the frame rate AFTER a fast
        // flight measured against before it (2026-11-15, user: "when flying in a jet the games fps gets dropped alot")
        static const int kWalkStop = std::getenv("V2_WALK_STOP") ? std::atoi(std::getenv("V2_WALK_STOP")) : 0;
        if (kWalkMps > 0.0f && ++walkFrames > kWalkAfter && (kWalkStop <= 0 || walkFrames <= kWalkStop)) {
            const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
            // (V2_WALK_SIDE=1: to the right, the look held -- a camera sliding past a thing, as an orbit does; 2026-10-30, the cabin's shimmer)
            static const bool kSide = std::getenv("V2_WALK_SIDE") != nullptr;
            if (!began) began = true, wx = double(player_.pos.x) + ox, wz = double(player_.pos.z) + oz, wdx = kSide ? r.x : flat.x, wdz = kSide ? r.z : flat.z;
            // ROUND THE TRUNKS, NOT THROUGH THEM (2026-10-10, user: "your running into
            // trees"): the heading turns 30 degrees at a time until the next step is
            // clear of every trunk, and eases back to the starting heading once it is
            static float bdx = 0.0f, bdz = 0.0f;
            if (bdx == 0.0f && bdz == 0.0f) bdx = wdx, bdz = wdz;
            {
                const float step = kWalkMps * dt, body = 0.45f;
                float best = 0.0f;
                bool clear = false;
                for (int k = 0; k < 13 && !clear; ++k) {
                    const float ang = (k == 0 ? 0.0f : (k & 1 ? 1.0f : -1.0f) * float((k + 1) / 2) * 0.5236f);
                    const float c = std::cos(ang), s = std::sin(ang);
                    // turn from the STARTING heading, so the walk keeps its line through the trees
                    const float tx = bdx * c - bdz * s, tz = bdx * s + bdz * c;
                    if (!trees_.trunkAt(wx + double(tx * step * 4.0f), wz + double(tz * step * 4.0f), body)) {
                        best = ang, clear = true;
                    }
                }
                const float c = std::cos(best), s = std::sin(best);
                const float ndx = bdx * c - bdz * s, ndz = bdx * s + bdz * c;
                wdx += (ndx - wdx) * 0.35f, wdz += (ndz - wdz) * 0.35f;
                const float l = std::sqrt(wdx * wdx + wdz * wdz);
                if (l > 1e-4f) wdx /= l, wdz /= l;
            }
            wx += double(wdx * kWalkMps * dt);
            wz += double(wdz * kWalkMps * dt);
            const float lx = float(wx - ox), lz = float(wz - oz);
            // V2_WALK_ALT=<m>: the same line FLOWN that high over the ground (a TEST knob:
            // 2026-10-10, "when flying really fast over the terrain, chunks seem to go missing")
            static const float kWalkAlt = std::getenv("V2_WALK_ALT") ? float(std::atof(std::getenv("V2_WALK_ALT"))) : 0.0f;
            player_.pos = Vec3(lx, walkGroundM(groundWorld(), lx, lz) + kWalkAlt, lz);
            if (kWalkAlt > 0.0f) player_.fly = true;   // (flown: no 300 m "fall" and death mid-test, 2026-10-31)
        }
    }
    clampToStage();
    clampToLevel();
    holdInDome();   // the Kebler prototype's dome -- after every move, the scripted walk included
    tickButtons(dt);
    pos_ = player_.eyePosition();
    // ON A HORSE: the eye on the saddle as the horse stands, and gliding on or off it (rideViewShift)
    rideShift_ = rideViewShift(dt);
    pos_ = pos_ + rideShift_;
    piMark("pi:car");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickCar(dt); slowCall("tickCar", tq0_); }   // the car: driven, drawn, and its chase camera (player/app_car.cpp)
    piMark("pi:aiveh");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickAiVehicles(dt); slowCall("tickAiVehicles", tq0_); }   // the AI's sailboat, car and plane (North Cascades -- app_car.cpp)
    piMark("pi:editor");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickEditor(dt); slowCall("tickEditor", tq0_); }   // the map editor and its objects (player/app_mapedit.cpp)
    tickCraft(dt);   // the crafting grid follows the eye just placed -- see ForestApp::tickCraft
    tickDiscovery(dt);   // ...and a discovery's words and trophy (ui/app_hud.cpp)
piMark("pi:3dui");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    tickConsole3d();     // ...and the T console's line in the world (ui/app_hud.cpp)
    tickChat3d();        // ...and the chat log over it (player/app_net.cpp)
    piMark("pi:campfires");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickCampfires(); slowCall("tickCampfires", tq0_); }     // ...and the placed campfires' flames (ui/app_room.cpp)
    tickPlacedTorches();   // ...and the placed torches' (ui/app_room.cpp)
    tickBarrels();         // ...and the placed barrels' (ui/app_room.cpp)
    piMark("pi:houses");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickHouses(); tickHouseAxes(); slowCall("tickHouses", tq0_); }        // ...and [B]'s placed cottages (player/app_actions.cpp)
    piMark("pi:caves");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickCaves(); slowCall("tickCaves", tq0_); }         // ...and the caves' slots (world/app_cave.cpp)
    piMark("pi:tunnels");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickTunnels(); slowCall("tickTunnels", tq0_); }   // ...and the road tunnels (world/app_tunnel.cpp)
    piMark("pi:crops");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickCrops(); slowCall("tickCrops", tq0_); }         // ...and the seeds grown into wheat (ui/app_room.cpp)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickEggs(); slowCall("tickEggs", tq0_); }          // ...and the hens' eggs hatching (ui/app_room.cpp)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickHearts(); slowCall("tickHearts", tq0_); }        // ...and a couple's hearts rising (ui/app_room.cpp)
    piMark("pi:nighteyes");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickNightEyes(); slowCall("tickNightEyes", tq0_); }     // ...and the life's eyes after dark (ui/app_room.cpp)
piMark("pi:campath");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    tickCamPath();   // --cam-path owns the eye, after everything that moves the body

    // -- THE TWO BARS -------------------------------------------------
    //
    // (user 2026-09-19: "import the damage/hunger mechanics from v1 into
    //  v2".)
    //
    // AFTER the move and AFTER the two clamps, because the drain is
    // charged off the REAL position delta -- being shoved, sliding or
    // swimming all count honestly, and a clamp that pushed the body back
    // is ground it did not cover. Unconditionally, never inside a movement
    // branch: v1's own note says its tick once sat inside `if (P.fly)` and
    // silently stopped the moment fly mode engaged.
    // THE FPS MAP HAS NO HUNGER -- see Vitals::hunger. Set every frame off
    // the world's own state rather than latched at the door, so stepping
    // out of the map puts it back without anybody having to remember.
    // NO HUNGER (user 2026-11-12: "remove the hunger effects"): off everywhere -- the bar held full, no drain, no
    // starving, none of its rims or flashes. Was !world_.levelOn() (on in the open world)
    vitals_.hunger = false;
    vitals_.frozen = cinema_;   // no damage, hunger or death in cinema -- see Vitals::frozen
    vitals_.regen = !world_.levelOn();   // the wood's stepped self-heal; the fps maps heal their own way (fightHealYou)
    vitals_.tick(dt, player_.pos, player_.onGround, player_.fly, player_.swimming(),
                 sprint, player_.submerged());
    // -- ...AND THE SPINES, WHICH ARE v1's -----------------------------
    //
    // (user 2026-09-20: "have the cactus cause damage like in v1".)
    //
    // ONE POINT ON A COOLDOWN, AND THE FIRST ONE IS IMMEDIATE. v1's shape
    // exactly, including the part that is easy to get backwards: the timer
    // RESTS PRIMED rather than at zero, so brushing a saguaro bites on the
    // frame you touch it instead of costing nothing for the first 0.9 s.
    // Its own note argues that at length -- "this is a thing you brush
    // PAST, and it has to bite once" -- against the lava timer, which does
    // ramp and is deliberately not like this.
    //
    // NOT WHILE FLYING, which v1 also gates (`!P.fly`); Vitals::hurt
    // refuses everything in fly mode anyway, so this is belt and braces
    // and costs a compare.
    if (!player_.fly && touchingCactus()) {
        cactT_ += dt;
        if (cactT_ >= kCactusHurtSec) {
            cactT_ = 0.0f;
            vitals_.hurt(1, "the cactus spines got you");
        }
    } else {
        cactT_ = kCactusHurtSec;
    }
    piMark("pi:vitals");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)
    { const auto tq0_ = std::chrono::steady_clock::now(); drainVitals(); slowCall("drainVitals", tq0_); }
    { const auto tq0_ = std::chrono::steady_clock::now(); tickBootLoad(); slowCall("tickBootLoad", tq0_); }   // the boot's 3D finish (ui/app_room.cpp)
    { const auto tq0_ = std::chrono::steady_clock::now(); tickTravel(); slowCall("tickTravel", tq0_); }   // the compass's jump (ui/app_room.cpp)
    piMark("pi:rest");   // (V2 --profile: processInput's GPU by its parts -- the 11-28 pass)

    // -- THE GRASS UNDERFOOT ------------------------------------------
    //
    // (user 2026-09-20: "can you add the footstep sounds from v1 into v2.
    //  its the grass footstep sound".)
    //
    // v1's arrangement exactly: ONE looping element whose gain says
    // whether you can hear it, rather than a sample fired per footfall.
    // Its own note is the argument -- "stopping dead on the frame the
    // player releases a key clicks, and starting dead drops you into the
    // middle of a footfall" -- and because the element keeps running while
    // faded out, starting to walk again rejoins the stride you left.
    //
    // MEASURED FROM THE GROUND COVERED, not from the keys: being shoved,
    // sliding down a bank or walking into a wall all read honestly, which
    // is the same rule the hunger drain uses two lines up.
    //
    // NOT ON SAND AND NOT IN THE AIR. It is the grass recording and the
    // desert has its own floor; `sandAt` is the question the life already
    // asks about the same ground, so the two cannot disagree about where
    // the sand starts.
    if (steps_.active()) {
        const Vec3 nowAt = player_.pos;
        const float dx = nowAt.x - stepLastX_, dz = nowAt.z - stepLastZ_;
        const float moved = std::sqrt(dx * dx + dz * dz);
        stepLastX_ = nowAt.x;
        stepLastZ_ = nowAt.z;
        const float speed = moved / maxf(dt, 1e-4f);
        // (not at the wheel -- user 2026-11-12: "remove the footsteps when driving the car": tickCar carries you, the feet don't move)
        const bool afoot = player_.onGround && !player_.fly && !player_.swimming() && !car_.on && !player_.sliding() &&
                           speed > kStepMoveMs && moved < kVitTeleportM;
        // (not on a [B] cabin -- user 2026-10-30: "im also still hearing grass and dirt footsteps on the wood cabin": this
        //  loop is the grass's rustle and asked only the sand, so it ran under the wooden footfalls on every floor of it)
        const bool grass = !sandAt(nowAt.x, nowAt.z) && !houseUnderfoot(nowAt);
        // TWICE THE CADENCE WHEN SPRINTING -- v1's, and the seam of the
        // loop stays where it was because the cut is a property of the
        // audio rather than of the rate.
        steps_.setRate(speed > player_.walk * 1.35f ? 2.0f : 1.0f);
        steps_.update(dt, (afoot && grass) ? 1.0f : 0.0f);
    }

    // -- THE BREATHING (user 2026-11-28 -- see breathIdle_): measured from the ground covered, as the footsteps are. Still
    //    (or seated, or flying) the calm loop; on foot the walking one; past the sprint line the running one -- and after a
    //    run the panting stays as long as you are winded (breathHard_). None under water: the breath is held
    if (breathIdle_.active() || breathWalk_.active() || breathRun_.active()) {
        const Vec3 at = player_.pos;
        const float dx = at.x - breathLastX_, dz = at.z - breathLastZ_;
        const float moved = std::sqrt(dx * dx + dz * dz);
        breathLastX_ = at.x, breathLastZ_ = at.z;
        const float speed = moved < kVitTeleportM ? moved / maxf(dt, 1e-4f) : 0.0f;
        const bool afoot = !car_.on && !player_.fly && speed > kStepMoveMs;
        const bool running = afoot && speed > player_.walk * 1.35f;
        breathHard_ = running ? std::min(1.0f, breathHard_ + dt / kBreathWindS) : std::max(0.0f, breathHard_ - dt / kBreathRecoverS);
        // (NOTHING STANDING STILL, NOTHING IN FLIGHT -- user 2026-11-29: "how about idle theres no breath" + "when flying theres
        //  no breath": the still loop stays loaded but silent; flying silences all three -- a sprint's panting fades as it did)
        const bool held = player_.submerged() || player_.fly;
        // (NO PANTING ON AFTER THE RUN -- user 2026-11-29: "when going from running to walking, the sound still plays for far too
        //  long": breathHard_ held it up to kBreathRecoverS (8 s) past the last running step; now it stops with the run, the
        //  loop's own fade -- kBreathFadePerSec -- taking it out over ~0.6 s)
        const float runT = held ? 0.0f : running ? 1.0f : 0.0f;
        const float rest = held ? 0.0f : 1.0f - runT;
        constexpr float kBreathLevel = 0.75f * 0.75f * 0.5f * 0.75f;   // (user 2026-11-29: "decrase the breathing volume by 25%", then "do another 25%", then "make the breathing sound 50% more silent"; 2026-12-03: "make the breath sounds reduced in volume by 25%")
        breathRun_.update(dt, runT * kBreathLevel);
        // (...AND NONE WALKING -- user 2026-11-29: "remove the breath from walking, just have it when running": the walk loop
        //  stays loaded, silent; only the run's -- and a sprint's fading pant -- is heard)
        (void)rest;
        breathWalk_.update(dt, 0.0f);
        breathIdle_.update(dt, 0.0f);
    }

    static const int kShoreDumpAt = std::getenv("V2_SHORE_DUMP") ? std::atoi(std::getenv("V2_SHORE_DUMP")) : 0;
    static int shoreDumpFrame = 0;
    if (!gShoreDumpDone && clip_.ok && kShoreDumpAt > 0 && ++shoreDumpFrame >= kShoreDumpAt) {
        gShoreDumpDone = true;
        const char *path = std::getenv("V2_SHORE_DUMP_FILE") ? std::getenv("V2_SHORE_DUMP_FILE") : "shore_dump.txt";
        if (FILE *fp = std::fopen(path, "w")) {
            const Vec3 fw = forward();
            const float fl = std::sqrt(fw.x * fw.x + fw.z * fw.z);
            const float cx = player_.pos.x + (fl > 1e-3f ? fw.x / fl : 0.0f) * 10.0f, cz = player_.pos.z + (fl > 1e-3f ? fw.z / fl : 0.0f) * 10.0f;
            std::fprintf(fp, "# player %.2f %.2f %.2f centre %.2f %.2f datumY %.3f originX %.3f originZ %.3f datumAsl %.3f\n",
                         double(player_.pos.x), double(player_.pos.y), double(player_.pos.z), double(cx), double(cz), double(clip_.datumY),
                         clip_.originX, clip_.originZ, double(clip_.demDatumAsl()));
            std::fprintf(fp, "# i j fam top water bare demAsl beach\n");
            // (V2_SHORE_DUMP_HALF=n: n voxels each side, round the player itself -- a test's wider look; default 120 round a point
            //  10 m ahead)
            static const int kHalf = std::getenv("V2_SHORE_DUMP_HALF") ? std::max(20, std::atoi(std::getenv("V2_SHORE_DUMP_HALF"))) : 120;
            const float ccx = kHalf != 120 ? player_.pos.x : cx, ccz = kHalf != 120 ? player_.pos.z : cz;
            const int i0 = int(std::floor(ccx / VOXEL_M)) - kHalf, j0 = int(std::floor(ccz / VOXEL_M)) - kHalf;
            const int64_t oi = std::llround(clip_.originX / VOXEL_M), oj = std::llround(clip_.originZ / VOXEL_M);
            for (int j = j0; j < j0 + 2 * kHalf; ++j)
                for (int i = i0; i < i0 + 2 * kHalf; ++i) {
                    uint32_t tv = 0;
                    if (!clip_.texel0(oi + i, oj + j, &tv)) continue;
                    const double wx = clip_.originX + (double(i) + 0.5) * VOXEL_M, wz = clip_.originZ + (double(j) + 0.5) * VOXEL_M;
                    std::fprintf(fp, "%d %d %u %u %u %d %.2f %d\n", i, j, (tv >> 19) & 7u, tv & 0xFFFFu, ClipGround::texelWater(tv),
                                 clip_.bareTopVox(i, j), double(clip_.demHeightM(wx, wz)), clip_.beachAt(wx, wz) ? 1 : 0);
                }
            std::fclose(fp);
            std::printf("v2: shore dump -> %s\n", path), std::fflush(stdout);
        }
    }

    // -- THE HEARTBEAT (see gHeartbeat): two points of health left (the fast one at one) and alive -- it fades in over ~0.5 s, and out the same on
    //    eating or dying
    if (!gHeartTried) {
        gHeartTried = true;
        if (gHeartbeat.open(audio_, opt_.soundDir + "/player/heartbeat.wav", kHeartGain))
            gHeartbeat.setFade(kHeartFadePerSec, /*square=*/false);
    }
    if (!gHeartFastTried) {
        gHeartFastTried = true;
        if (gHeartFast.open(audio_, opt_.soundDir + "/player/heartbeat_fast.wav", kHeartGain))
            gHeartFast.setFade(kHeartFadePerSec, /*square=*/false);
    }
    {
        const float g = kHeartGain * opt_.sfx * clampf(opt_.volume, 0.0f, 1.0f);
        const bool on = vitals_.alive() && !cinema_;
        if (gHeartbeat.active()) {
            gHeartbeat.setMasterGain(g);
            // (...AND SOFTLY AT 3 -- user 2026-11-29: "can you make 3 a more silent heart beat": the same beat at 0.2, ~-14 dB -- "but faint")
            gHeartbeat.update(dt, !on ? 0.0f : vitals_.hp == 2 ? 1.0f : vitals_.hp == 3 ? 0.2f : 0.0f);
        }
        if (gHeartFast.active()) {
            gHeartFast.setMasterGain(g);
            gHeartFast.update(dt, on && vitals_.hp <= 1 ? 1.0f : 0.0f);
        }
    }

    // -- THE FISHING REEL (user 2026-10-25): heard while its crank turns -- forward, reeling in (right button: tickRodLine
    //    sets rodCrankDir_ 1), the reel's own crank; back, a cast pulling line off it (-1), the clicker running. A crank
    //    last turned over 90 ms ago is still: both fade out (also when the rod is put away mid-reel)
    {
        const bool turning = simMs_ - rodCrankAtMs_ < 90.0;
        if (reelIn_.active()) reelIn_.update(dt, turning && rodCrankDir_ > 0 ? 1.0f : 0.0f);
        if (reelOut_.active()) reelOut_.update(dt, turning && rodCrankDir_ < 0 ? 1.0f : 0.0f);
    }

    // -- ...OR A FOOTFALL PER STEP (player/footsteps.h) -----------------
    //
    // THE STRIDE FOLLOWS THE SPEED, the way legs do: stride = 0.35 v + 0.45
    // metres, so a 1.4 m/s stroll is ~1.5 steps a second, the 4.97 walk
    // ~2.2, a sprint ~2.4 with a far longer stride. Distance, not time:
    // like the loop above it is measured from the ground covered, so a
    // shove or a slide reads honestly, and stopping mid-stride holds the
    // phase at 0.6 -- the next walk's first foot lands after 40 % of a
    // stride, promptly but not on the key press.
    //
    // A LANDING is the step the loop could never make: the vertical speed
    // on the frame before touching down picks its weight, from a hop (4 m/s,
    // silent -- a normal step covers it) to a 14 m/s drop.
    // V2_MUSH_LOG=1 (a MEASURING switch, 2026-10-11): each mushroom bounce, sound or no sound
    static const bool kMushLog = std::getenv("V2_MUSH_LOG") != nullptr;
    static int mushLogged = 0;
    if (kMushLog && player_.bounceCount() != mushLogged) {
        mushLogged = player_.bounceCount();
        std::printf("[mush] BOUNCE %d  chain %.2f  vy %.1f m/s at %.1f %.1f %.1f\n", mushLogged, double(player_.bounceChain()),
                    double(player_.vy), double(player_.pos.x), double(player_.pos.y), double(player_.pos.z));
        std::fflush(stdout);
    }
    if (feet_.ready()) {
        const Vec3 at = player_.pos;
        const float dx = at.x - stepLastX_, dz = at.z - stepLastZ_;
        const float moved = std::sqrt(dx * dx + dz * dz);
        stepLastX_ = at.x;
        stepLastZ_ = at.z;
        const float speed = moved / maxf(dt, 1e-4f);
        // (seated in a car or plane is never on the ground: no footfalls while driving -- user 2026-11-12)
        const bool grounded = player_.onGround && !player_.fly && !player_.swimming() && !car_.on;
        const bool afoot = grounded && !player_.sliding() && speed > kStepMoveMs && moved < kVitTeleportM;   // (a slide: no steps)

        // THE GROUND UNDERFOOT, asked only when a foot is about to land
        auto underfoot = [&]() -> Footsteps::Ground {
            VoxelTerrain &t = world_.terrain;
            // ON A BOAT'S DECK, ITS WOOD (user 2026-11-20: "when walking on the boat your showing water footstep sounds when
            // you should play the wood sounds like when walking on the cabin"): the lake is under the hull, not your feet
            if ((!car_.on && onBoatDeck(car_, carSpec_)) || onAiBoatDeck()) return Footsteps::kWood;
            const float wt = waterTopAt(at.x, at.z);
            if (wt > -1.0e29f && wt > at.y + 0.03f) return Footsteps::kWater;   // wading
            if (world_.levelOn()) return Footsteps::kStone;
            // A PLACED [B] HOUSE: its wood (ForestApp::houseUnderfoot)
            if (houseUnderfoot(at)) return Footsteps::kWood;
            // THE STREAMED WORLD (Tahoe, user 2026-10-11: "when walking on granite or rock, play a high
            // quality walking sound for that material"): the terrain above is an empty facade here, so the
            // ground is asked of what draws it -- a boulder's body under the feet, else the clipmap's own
            // 10 cm columns round the foot (3 x 3, by majority, so one stone in the dirt is not a rock
            // step): its snow, its granite, its sand, its duff, its earth
            // ...AND IN A CANYON, BARE STONE UNDERFOOT (user 2026-10-30: "in the canyons world, can you play footsteps that
            // would make sense on the canyon. maybe like a stone floor?"): a canyon-strata map's every dry step -- its rock,
            // its sand and soil on the rock, its boulders -- is the canyon bank; only its snow and its water are their own
            // (...and in the canyon laid into a bigger map, inside its square -- place.h inCanyon, user 2026-10-31)
            const bool canyon = clip_.ok ? inCanyon(double(at.x) + clip_.originX, double(at.z) + clip_.originZ) : place().rock == 3;
            if (clip_.ok) {
                const double wx = double(at.x) + clip_.originX, wz = double(at.z) + clip_.originZ;
                const int body = trees_.rockTopVox(wx, wz);
                if (body != INT_MIN && std::fabs(at.y - (clip_.datumY + float(body + 1) * VOXEL_M)) < 0.35f)
                    return canyon ? Footsteps::kCanyon : Footsteps::kRock;
                const int64_t ci = int64_t(std::floor(wx / double(VOXEL_M))), cj = int64_t(std::floor(wz / double(VOXEL_M)));
                int n[8] = {}, seen = 0, snow = 0;
                for (int dj = -1; dj <= 1; ++dj)
                    for (int di = -1; di <= 1; ++di) {
                        uint32_t v = 0;
                        if (!clip_.texel0(ci + di, cj + dj, &v)) continue;
                        ++seen;
                        if (ClipGround::texelSnow(v)) ++snow;
                        else ++n[(v >> 19) & 7u];
                    }
                if (seen > 0) {
                    if (snow * 2 > seen) return Footsteps::kSnow;
                    if (canyon && n[ClipGround::kWaterFam] * 2 <= seen) return Footsteps::kCanyon;
                    int best = 0;
                    for (int f = 1; f < 8; ++f)
                        if (n[f] > n[best]) best = f;
                    switch (best) {
                    case ClipGround::Rock: return n[best] * 2 > seen ? Footsteps::kRock : Footsteps::kDirt;
                    case ClipGround::Sand: return Footsteps::kSand;
                    case ClipGround::Soil: return Footsteps::kDirt;
                    case ClipGround::Litter: return Footsteps::kNeedles;
                    case ClipGround::kWaterFam: return Footsteps::kWater;
                    default: return Footsteps::kGrass;   // grass, moss
                    }
                }
            }
            if (t.desertMix(at.x, at.z) >= 0.5f) return Footsteps::kSand;
            if (t.snowDepthM(at.x, at.z) >= 0.05f) return Footsteps::kSnow;
            const int ci = int(std::floor(at.x / VOXEL_M)), cj = int(std::floor(at.z / VOXEL_M));
            TerrainMemo memo;
            const uint8_t m = t.topMaterial(ci, cj, t.heightVox(ci, cj, memo), memo);
            if (isSnow(m)) return Footsteps::kSnow;
            if (isIce(m)) return Footsteps::kIce;
            if (isSand(m)) return Footsteps::kSand;
            // the tropics' WET beach is ground ids, not the sand family (see topMaterial)
            if (t.hasTropicsMap() && t.tropicsAt(at.x, at.z) && t.tropicsBeach(at.x, at.z)) return Footsteps::kSand;
            if (m == mat::ROCK || m == mat::BEDROCK || (m >= mat::STONE_0 && m < mat::STONE_0 + mat::STONE_COUNT))
                return Footsteps::kStone;
            if (isLitter(m)) return Footsteps::kLeaves;
            if (m == mat::DIRT || m == mat::SILT || m == mat::TILLED || isSoil(m) || isSeed(m))
                return Footsteps::kDirt;
            // THE FOREST FLOOR: under a wood the imagery's ground ramp is
            // needles under pine and leaf litter under broadleaf
            if (forestGain() > 0.4f)
                return (t.woodBit(at.x, at.z) & (kWoodPine | kWoodSwamp)) ? Footsteps::kNeedles
                                                                          : Footsteps::kLeaves;
            return Footsteps::kGrass;
        };

        // A MUSHROOM: the player never touches down on one -- the landing
        // IS the launch -- so it is its own event, not a landing.
        if (player_.bounceCount() != feetBounces_) {
            feetBounces_ = player_.bounceCount();
            feet_.bounce(player_.bounceChain());
        }
        // ON A HORSE, ITS HOOVES, NOT YOUR FEET (user 2026-11-20: "can you add horse footsteps to the horse instead of my
        // own"): four strikes a stride -- a strike every 0.11 v + 0.23 m: ~4 a second at the walk's 1.7 m/s, ~8 at a 10 m/s
        // gallop -- off the same ground underfoot; no landing thud of yours
        const bool riding = bunnies_.ridden() >= 0;
        if (riding) {
            if (afoot) {
                stepPhase_ += moved / (0.11f * speed + 0.23f);
                if (stepPhase_ >= 1.0f) {
                    stepPhase_ -= std::floor(stepPhase_);
                    feet_.hoof(underfoot(), speed > 6.0f);
                }
            } else if (grounded) {
                stepPhase_ = 0.6f;
            }
        } else if (grounded && !feetWasGround_ && feetAirVy_ < -4.0f) {
            feet_.land(underfoot(), (-feetAirVy_ - 4.0f) / 10.0f);
            stepPhase_ = 0.3f;   // the landing WAS a footfall
        } else if (afoot) {
            const bool run = speed > player_.walk * 1.35f;
            stepPhase_ += moved / (0.35f * speed + 0.45f);
            if (stepPhase_ >= 1.0f) {
                stepPhase_ -= std::floor(stepPhase_);
                feet_.step(underfoot(), run);
            }
        } else if (grounded) {
            stepPhase_ = 0.6f;
        }
        if (!grounded) feetAirVy_ = car_.on ? 0.0f : player_.vy;   // (stepping out of the car is not a landing)
        feetWasGround_ = grounded;
        feet_.tick(dt);
    }

    // -- the swing -------------------------------------------------------
    //
    // POLLED, NOT LATCHED FROM THE EVENT, for the reason the X modifier on
    // the wheel is polled: a button-up swallowed by an alt-tab -- or by the
    // menu, which takes the mouse and returns before this file ever sees
    // the release -- would leave a flag set and the axe swinging by itself
    // for the rest of the session. The input state reports the button now,
    // and a window without focus reports it released.
    //
    // Holding it swings over and over. Each repeat re-arms the impact, so
    // the blow still lands 250 ms into whichever swing is running -- see
    // HeldItem::update.
    {
        // (not with [TAB]'s teleport menu up: its left click picks a place -- 2026-10-07)
        // ...AND NOTHING WHILE DEAD (user 2026-10-07: "I just shot and killed a bear even after
        // I died. make sure none of the buttons work after death") -- every mouse button
        // read below carries deathAtMs_ < 0.0
        const bool lmb = opt_.swingHold ||
                         (!cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 && !biomeMenu_ && !creditsOpen_ && !craftOpen_ &&   // (the grid: no tool to swing)
                          // (...NOR ON A WEB PAGE, nor the T box's /help list -- user 2026-11-19: "when left clicking on the
                          //  internet... the hand auto hits repeatedly": the click is the page's, but the held button was read
                          //  here every frame all the same; the settings panel's clicks are its own too)
                          // (...and none while a page is up at all -- "the hand keeps hitting repeatedly when opening up the
                          //  internet": the click that took the page was read as a held swing here)
                          // (...NOR WITH THE ESC PANEL UP -- user 2026-12-02: "fix the esc ui from letting the player hit
                          //  when clicking outiside of it": pauseOpen_ keeps the mouse captured, so a click off its buttons
                          //  was read as a held swing here)
                          !pauseOpen_ &&
                          !webOpen_ && !(consoleOpen_ && v2HelpIsOpen()) && !gCapPanelOpen && !gSrvPanelOpen &&
                          in.isMouseButtonDown(Input::MouseButton::Left));
        // (RE-ARMED ONLY ON THE BUTTON'S REAL RELEASE -- user 2026-12-02: "when Im in the ui's and I hit outside the ui, dont
        //  make the player hit": `lmb` reads false all the while a menu is up, so the swing re-armed under it and the click
        //  that put the menu away swung the moment it was gone, the button still down)
        if (!in.isMouseButtonDown(Input::MouseButton::Left)) swingArmed_ = true;
        // (...AND A PRESS UNDER A MENU DISARMS IT -- user 2026-12-02, the ESC panel: a click off it put it away with the button
        //  still down, and the swing, armed from before, struck the frame the panel was gone)
        else if (!lmb) swingArmed_ = false;
        // -- A GUN DOES NOT SWING -------------------------------------
        //
        // (user 2026-09-17: "currently the gun hits when left clicking.
        // instead of that happening, have it shoot bullets".)
        //
        // THE TOOL DECIDES, NOT THE BUTTON. Everything else in the kit is
        // swung at what is in front of it, so the left button drives the
        // swing curve and the bite that HeldItem::update times off it. The
        // rifle takes the same button and spends it differently, and the
        // one thing that must not happen is BOTH -- a gun that also lands
        // an axe blow at 250 ms would carve whatever it is pointed at
        // twice, once from the swing and once from the round.
        // ONE DEFINITION, in app_actions.inl -- [R] asks the same question
        // and a second copy of it is a copy that drifts.
        //
        // EITHER GUN SUPPRESSES THE SWING; only the rifle pulls a trigger
        // below. See holdingGun for why those are two questions.
        const int gun = heldGun();
        const bool gunInHand = gun >= 0;
        // -- THE LAMP IN HAND EDITS THE MAP, IT DOES NOT SWING ----------
        //
        // (user 2026-09-17: "left click to remove the bulb and right click
        // to place a bulb".)
        //
        // ON THE EDGE, NOT WHILE HELD. The swing and the rifle both repeat
        // while the button is down, and both should: you keep chopping and
        // you keep firing. An EDIT must not -- holding the button for a
        // third of a second would hang a dozen lamps in a line, and each
        // one costs a full remesh of the level. `bulbArmed_` is the same
        // latch `swingArmed_` is, for the opposite reason.
        const bool bulbInHand = bulbTool_ >= 0 && held_.ready() &&
                                held_.selected() == bulbTool_ && held_.carrying() &&
                                world_.levelOn();
        if (bulbInHand && (looking_ || opt_.swingHold) && !menuOpen_) {
            const bool rmb = (!cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 && in.isMouseButtonDown(Input::MouseButton::Right));
            if (!lmb && !rmb) bulbArmed_ = true;
            if (bulbArmed_ && (lmb || rmb)) {
                bulbArmed_ = false;
                // WHERE THE PLAYER IS POINTING, through the one ray that
                // decides what a blow lands on. A miss is a miss: reaching
                // past the level's own geometry would hang a lamp in the
                // sky.
                const Swing sw = swingRay(wideWalkWorld(kArrowSolidsM), pos_, forward());
                if (sw.hit) {
                    if (lmb) {
                        if (world_.removeLevelBulbNear(sw.point, kBulbPickM))
                            std::printf("v2: bulb removed -- %zu left\n",
                                        world_.levelBulbs().size());
                    } else if (world_.placeLevelBulb(sw.point)) {
                        std::printf("v2: bulb placed -- %zu now\n",
                                    world_.levelBulbs().size());
                    }
                    std::fflush(stdout);
                }
            }
        } else {
            bulbArmed_ = true;
        }
        // FOOD SWINGS TOO (user 2026-10-17: "let me hit with the raw steak or any hand held item. the seeds got it right") --
        // it used to be eaten with the left button and so never swung; the bite is the right button's now (below)
        // A LEFT CLICK ON A CARROT PULLS IT UP (user 2026-10-20: "have it where when the player left clicks the carrot,
        // the player picks it up" -- "not right click"): on the press, before any swing -- and the press is that and
        // nothing else (swingArmed_, until the button comes up)
        // ...NOW ON THE BLOW, NOT THE PRESS (user 2026-10-21: "let the player hit the carrot first, and then the carrot
        // pops up"): the press swings as any other, and the impact lifts it -- see spentOnLife below
        // -- THE FISHING ROD'S BUTTONS AND THE SPEAR'S THROW (user 2026-10-24) -------------------------------------
        // The rod: the LEFT button draws it back and flings it on the release, the RIGHT reels the line in while it is
        // out (user 2026-10-24: "hold down left click to flint the fishing rod. make reeling in holding right click");
        // the rod does not swing -- tickRodLine reads these. The spear: the right button cocks it over the shoulder,
        // the release throws it (throwSpear); the left still stabs.
        const bool handFree = !cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 && looking_ && !menuOpen_ && !craftOpen_;
        const bool rmbHeld = handFree && in.isMouseButtonDown(Input::MouseButton::Right) && !rmbUsed_;
        const bool rodSel = rodTool_ >= 0 && held_.ready() && held_.carrying() && held_.selected() == rodTool_;
        rodCastBtn_ = rodSel && handFree && lmb;
        rodReelBtn_ = rodSel && rmbHeld;
        // THE FLINT AND STEEL STRIKES while the right button is held (user 2026-10-26) -- see flintFrames_
        {
            static const bool kFlintTest = std::getenv("V2_FLINT_TEST") != nullptr;   // a TEST knob: struck from the start
            const bool strike = flintTool_ >= 0 && held_.ready() && held_.carrying() && held_.selected() == flintTool_ &&
                                (rmbHeld || kFlintTest);
            if (strike && !flintStriking_) flintStrikeAtMs_ = simMs_;
            flintStriking_ = strike;
        }
        // V2_ROD_TEST=1: a TEST knob -- the buttons scripted from the first frame the rod is in hand: the cast held
        // 10-11.3 s (a full draw) and let go, the reel held 16-30 s, then the spear taken up at 32 s and
        // cocked 33-33.4 s and thrown -- so a headless run casts, reels and throws exactly as the mouse would
        bool spearTestRmb = false;
        if (static const bool kRodTest = std::getenv("V2_ROD_TEST") != nullptr; kRodTest) {
            static double t0 = -1.0;
            if (t0 < 0.0 && rodSel) t0 = simMs_;
            const double s = t0 < 0.0 ? -1.0 : (simMs_ - t0) * 0.001;
            if (rodSel) rodCastBtn_ = s >= 10.0 && s < 11.3, rodReelBtn_ = s >= 16.0 && s < 30.0;
            static bool took = false;
            if (!took && s >= 32.0 && spearTool_ >= 0) took = true, held_.select(spearTool_);
            spearTestRmb = s >= 33.0 && s < 33.4;
        }
        // V2_FISH_TEST=1: a TEST knob -- a full cast 10-11.3 s after the rod is in hand, then the reel held only once a
        // fish has bitten (rodFish_ 3: the hook set; 4: reeled in) -- a headless run fishes as a player would
        // -- and first, 3 s in, it walks you to the nearest lake shore it can see (rings out to 2 km), 3 m back from the
        // water's edge, facing the water; the cast is 10 s after that
        if (static const bool kFishTest = std::getenv("V2_FISH_TEST") != nullptr; kFishTest && rodSel) {
            static double t0 = -1.0;
            static bool moved = false;
            if (t0 < 0.0) t0 = simMs_;
            static double nextLook = 3000.0;
            if (!moved && simMs_ - t0 > nextLook && lakeShown_ && clip_.showWater) {   // (once the water is on)
                nextLook += 2000.0;
                // the nearest column that is not like yours: water from the land, the land from the water
                bool found = false, here = false;
                surfaceAt(pos_.x, pos_.z, &here);
                float qx = 0.0f, qz = 0.0f;
                for (float rr = 10.0f; rr <= 2000.0f && !found; rr += 10.0f)
                    for (int k = 0, n = std::max(8, int(rr * 0.6f)); k < n && !found; ++k) {
                        const float a = 6.2831853f * float(k) / float(n);
                        bool wet = false;
                        surfaceAt(pos_.x + rr * std::cos(a), pos_.z + rr * std::sin(a), &wet);
                        if (wet != here) found = true, qx = pos_.x + rr * std::cos(a), qz = pos_.z + rr * std::sin(a);
                    }
                if (found) {
                    const float wx = here ? pos_.x : qx, wz = here ? pos_.z : qz;   // a point of water
                    const float lx = here ? qx : pos_.x, lz = here ? qz : pos_.z;   // ...and one of land
                    const float dx = lx - wx, dz = lz - wz, d = std::max(1e-3f, std::sqrt(dx * dx + dz * dz));
                    float sx = wx, sz = wz;
                    for (float m = 0.0f; m < d; m += 0.5f) {   // from the water toward the land: its first dry ground
                        bool wet = true;
                        sx = wx + dx / d * m, sz = wz + dz / d * m;
                        surfaceAt(sx, sz, &wet);
                        if (!wet) break;
                    }
                    // (V2_FISH_TEST=edge: at the very edge, the float to come in from under the tip -- and reeled at
                    // once, no fish: the reel that could not finish, 2026-10-24)
                    const float back = std::strcmp(std::getenv("V2_FISH_TEST"), "edge") == 0 ? 0.3f : 3.0f;
                    sx += dx / d * back, sz += dz / d * back;
                    teleportTo(sx, sz);
                    yaw_ = std::atan2(-dx, dz) * 57.29578f, pitch_ = 5.0f;
                    std::printf("[fish] water at %.0f %.0f -- standing at %.1f %.1f facing it%c", wx, wz, sx, sz, 10);
                    moved = true, t0 = simMs_;
                } else {
                    std::printf("[fish] no lake within 2 km (yet)%c", 10);
                }
                std::fflush(stdout);
            }
            const double s = moved ? (simMs_ - t0) * 0.001 : 0.0;
            // ...the bite left to pull 3 s before the hook is set, and the hooked fish let fight 3 s before the reel
            static int stWas = 0;
            static double stAt = 0.0;
            if (rodFish_ != stWas) stWas = rodFish_, stAt = simMs_;
            rodCastBtn_ = s >= 10.0 && s < 11.3, rodReelBtn_ = rodFish_ >= 3 && simMs_ - stAt > 3000.0;
            if (std::strcmp(std::getenv("V2_FISH_TEST"), "edge") == 0) rodReelBtn_ = s >= 13.0 && rodCast_ == 2;
        }
        // V2_SPEAR_TEST=1: a TEST knob -- 5 s after the kit is in hand, the nearest trunk 3..25 m off is faced (a metre
        // and a half up it), the spear taken up and thrown (cocked 6-6.4 s), and where every shaft is printed at 9 s and
        // 14 s -- "stuck" both times is a spear that stays in the tree
        if (static const bool kSpearTest = std::getenv("V2_SPEAR_TEST") != nullptr; kSpearTest && held_.ready()) {
            static double t0 = -1.0;
            static int said = 0;
            if (t0 < 0.0) t0 = simMs_, arrows_.log = true;
            const double s = (simMs_ - t0) * 0.001;
            static bool aimed = false;
            if (!aimed && s >= 5.0 && clip_.ok && trees_.ok && spearTool_ >= 0) {
                aimed = true;
                std::vector<Solid> tr;
                trees_.trunksNear(clip_.originX + pos_.x, clip_.originZ + pos_.z, 25.0f, clip_.originX, clip_.originZ,
                                  clip_.datumY, &tr);
                float best = 1e30f;
                Vec3 at{0, 0, 0};
                for (const Solid &q : tr) {
                    const float d2 = (q.cx - pos_.x) * (q.cx - pos_.x) + (q.cz - pos_.z) * (q.cz - pos_.z);
                    if (d2 < 9.0f || d2 >= best) continue;
                    best = d2, at = Vec3(q.cx, surfaceAt(q.cx, q.cz, nullptr) + 1.5f, q.cz);
                }
                if (std::strcmp(std::getenv("V2_SPEAR_TEST"), "ground") == 0) {   // (=ground: a shallow throw at the ground)
                    pitch_ = -14.0f;
                    held_.select(spearTool_);
                    std::printf("[spear] throwing at the ground ahead, 14 deg down%c", 10);
                } else if (best < 1e29f) {
                    const float dx = at.x - pos_.x, dz = at.z - pos_.z, h = std::sqrt(dx * dx + dz * dz);
                    yaw_ = std::atan2(dx, -dz) * 57.29578f, pitch_ = std::atan2(at.y - pos_.y, h) * 57.29578f;
                    held_.select(spearTool_);
                    std::printf("[spear] aiming at the trunk at %.1f %.1f %.1f, %.1f m off%c", at.x, at.y, at.z, h, 10);
                } else {
                    std::printf("[spear] no trunk within 25 m%c", 10);
                }
                std::fflush(stdout);
            }
            spearTestRmb = spearTestRmb || (s >= 6.0 && s < 6.4);
            if ((said == 0 && s >= 9.0) || (said == 1 && s >= 14.0)) {
                std::printf("[spear] %.0f s:%c", s, 10);
                arrows_.describe();
                std::fflush(stdout);
                ++said;
            }
        }
        const bool spearSel = spearTool_ >= 0 && held_.ready() && held_.carrying() && held_.selected() == spearTool_;
        if (spearSel && (rmbHeld || spearTestRmb)) {
            spearCockS_ += float(dt);
        } else {
            if (spearSel && spearCockS_ >= kSpearMinS) throwSpear(std::min(1.0f, spearCockS_ / kSpearWindS));
            spearCockS_ = 0.0f;
        }
        {   // ...the spear up over the shoulder, eased (the web game's spE): its head levels forward, lifted and reaching
            const float w = std::min(1.0f, spearCockS_ / kSpearWindS), e = w * w * (3.0f - 2.0f * w);
            if (spearSel && e > 0.0f) {
                held_.nudgeTool = spearTool_;
                held_.nudgeX = 0.0f, held_.nudgeY = 4.2f * e, held_.nudgeZ = 1.45f * e, held_.nudgePitch = 1.15f * e;
            } else if (held_.nudgeTool == spearTool_) {
                held_.nudgeTool = -1;
            }
        }
        const bool swinging = !gunInHand && !bulbInHand && !rodSel && spearCockS_ <= 0.0f &&   // (the rod's left casts)
            (opt_.swingHold || (lmb && swingArmed_ && looking_ && !menuOpen_ && !craftOpen_));   // (no swing over the showcase)
        // THE WIND-UP DOES THE FIRST BLOW'S HOMEWORK -- see
        // World::prepareCarve. Asked on the press, 250 ms before impact.
        // ...and again every quarter second while held, for the next tree.
        if (swinging && (!swingWasDown_ || ++swingPrepTick_ % 15 == 0)) {
            const Swing pre = swingRay(wideWalkWorld(kSwingWorldM), pos_, forward());
            if (pre.hit && (pre.kind == Swing::Trunk || pre.kind == Swing::Rock)) {
                const auto prT0 = std::chrono::steady_clock::now();
                world_.prepareCarve(pre.solid);
                const double prMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - prT0).count();
                if (World::hitTiming() && prMs > 2.0)
                    std::printf("  windup   [f%d] prepareCarve %.1f ms (kind %d)%c", frameTick_, prMs, int(pre.kind), 10);
            }
        }
        swingWasDown_ = swinging;
        // -- ...IT FIRES, AND IT KEEPS FIRING -------------------------
        //
        // AUTOMATIC, because it is an assault rifle and because the swing
        // it replaces repeats while the button is held -- a weapon that
        // needed a click per round would be the one thing in the kit that
        // behaves differently on the same button.
        //
        // GATED ON `looking_` like the swing and the draw: the pointer has
        // to be ours, or a click on the settings panel empties a magazine
        // into the wall behind it.
        // --swing-hold FIRES IT TOO, which is not a special case: that
        // flag means "the left button is down" for every other tool in the
        // kit, and it is the only way to photograph a thing that happens
        // while a mouse button is held. See its note beside opt_.swingHold.
        // EITHER GUN, AT ITS OWN RATE (user 2026-09-18: "left clicking the
        // pistol is not fireing bullets. fix that"). This used to name the
        // rifle, which is why the pistol held a model and nothing else --
        // see heldGun, which is the one place either of them is named now.
        if (gun >= 0 && lmb && (looking_ || opt_.swingHold) && !menuOpen_ &&
            simMs_ - lastShotMs_ >= gunIntervalOf(gun)) {
            // THE CLOCK IS STAMPED BY A ROUND LEAVING, not by the trigger
            // being pulled. fireRifle refuses while the gun is reloading,
            // and stamping anyway would hold the first shot of the fresh
            // magazine back by another whole interval -- for no reason the
            // player could see, on the one press that has been waited for.
            if (fireGun()) lastShotMs_ = simMs_;
        }
        // THE RIGHT BUTTON DRAWS, and only while the pointer is ours --
        // the same gate the swing has, and the JS engine's `locked`.
        // A SCRIPTED DRAW LETS GO ON A NAMED FRAME. --draw-hold alone pulls
        // and never fires, which photographs the draw; --shot-loose N is
        // what fires it, so a still of an arrow leaving is reproducible.
        const bool scripted =
            opt_.drawHold && (opt_.shotLoose < 0 || shotFrames_ < opt_.shotLoose);
        // (a press that laid a steak on a campfire is that and nothing else -- rmbUsed_, until the button comes up)
        if (!in.isMouseButtonDown(Input::MouseButton::Right)) rmbUsed_ = false;
        // THE PRESS THAT GETS ON A HORSE, OR OFF IT (user 2026-10-20) -- rideClick; and then it is that press's only
        // job (rmbUsed_: no draw, no bite, no sights)
        {
            static bool rideRmbWas = false;
            const bool rideRmb = !cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 &&
                                 in.isMouseButtonDown(Input::MouseButton::Right) && looking_ && !menuOpen_;
            // (...and the car's: in it, or out -- player/app_car.cpp carClick)
            if (rideRmb && !rideRmbWas && !rmbUsed_ && (carClick() || rideClick())) rmbUsed_ = true;
            rideRmbWas = rideRmb;
        }
        const bool drawing = scripted || ((!cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 && in.isMouseButtonDown(Input::MouseButton::Right)) &&
                                          looking_ && !menuOpen_ && !holdLook_ && !rmbUsed_);
        // -- WHAT THE RIGHT BUTTON IS DOING, ON THE FRAME IT GOES DOWN ---
        //
        // (user 2026-09-20: "when right clicking the wheat in hand, the red
        //  voxel turned grey".)
        //
        // Right-click with wheat should do NOTHING -- the three claims on
        // this button are bow, ads and food, and wheat is none of them --
        // so reading the code says the colour cannot change and the screen
        // says it does. This prints which of the three the engine thinks it
        // has, and the palette table the hand is resolving against, so one
        // press settles which of those two is wrong. V2_HELD_PROBE=1.
        {
            const bool rmbNow = (!cinema_ && !editOn_ && !videoEdit_.isOpen() && deathAtMs_ < 0.0 && in.isMouseButtonDown(Input::MouseButton::Right));
            if (rmbNow && !rmbWas_ && held_.ready() && std::getenv("V2_HELD_PROBE")) {
                const int selT = held_.selected();
                const Tool &ht = held_.tool(selT);
                std::printf("[held] RMB on '%s'  bow %d  ads %d  food %d  model %d\n",
                            ht.name, int(ht.bow), int(ht.ads), int(ht.food), held_.model());
                std::fflush(stdout);
            }
            rmbWas_ = rmbNow;
        }
        // -- ...AND THE SAME BUTTON TAKES A BITE ----------------------
        //
        // (user 2026-09-17: "import the eating mechanics from v1 onto all
        //  of the food.")
        //
        // THE THREE CLAIMS ON THE RIGHT BUTTON ARE EXCLUSIVE and the tool
        // decides which one it is: `bow` draws, `ads` sights, `food` eats.
        // A tool is one of the three or none, which is why they are three
        // flags and not one enum with a value nobody set.
        //
        // HELD, NOT CLICKED. kEatMs is 900 ms of holding it down, and
        // letting go early loses the bite -- the model is visibly half
        // eaten while the button is down, so springing back whole is
        // exactly the feedback that says it did not count.
        // ...AND NOT AT ALL WHEN FULL AND WELL (user 2026-09-28: "dont let
        // the player eat unless the player is hungry or damaged"). The bite
        // used to run and use the food up, and only then report "nothing
        // to gain"; now it does not start.
        const bool canEat = vitals_.hp < kVitHpMax || vitals_.food < kVitFoodMax;
        // -- ...AND THE BUTTON, HELD, KEEPS EATING (user 2026-09-30: "hold down left click to continously eat food until
        //    there are no ill effects left") -- bite after bite while it is down, and it stops by itself the moment health
        //    and hunger are both full (canEat) or the stack runs out. THE RIGHT BUTTON ONLY since 2026-10-17: the left one
        //    swings food like everything else in the hand (see `swinging` above).
        const int eatingTool = held_.selected();   // (asked BEFORE the swallow: the last of a pile moves the hand)
        const bool swallowed = held_.wantEat(drawing && canEat, simMs_);
        // THE CHEW GOES WITH THE BITE STARTING, not with it finishing --
        // see ToolSounds::eat. AFTER wantEat, because that is what raises
        // the edge; reading it first would play last frame's bite.
        if (held_.bitNow()) toolSfx_.eat();
        if (swallowed) {
            // ONE MOUTHFUL, PAID ON THE FRAME IT FINISHES. wantEat has
            // already taken it off the stack; this is the report.
            //
            // ...AND NOW IT IS WORTH SOMETHING. Until vitals.h this branch
            // printed a line and dropped the food on the floor -- there was
            // no bar for it to fill. One point of health and one of hunger,
            // v1's flat number for both; see Vitals::eat for why the
            // refusal is "nothing to gain" rather than "hunger is full".
            // A COOKED STEAK FILLS TWO HUNGER (user 2026-10-15: "make the cooked steak heal 2 hunger points vs the
            // raws one"); health one, as every food
            const bool cooked = eatingTool >= 0 && eatingTool == cookedSteakTool_;
            // ...AND TWO HEARTS NOW (user 2026-12-03: "make the cooked steak heal 2 hearts instead of 1 that the raw steak
            // heals"; kVitHpMax 5: a heart a point)
            const bool used = vitals_.eat(cooked ? 2 : 1, cooked ? 2 : 1);
            if (used && cooked) vitals_.wellFed(2);   // ...and those two last twice as long (Vitals::slowFood)
            std::printf("v2: ate one -- hp %d/%d, food %d/%d%s\n", vitals_.hp, kVitHpMax,
                        vitals_.food, kVitFoodMax, used ? "" : "  (nothing to gain)");
            std::fflush(stdout);
        }
        float draw = 0.0f;
        const bool released = held_.update(dt, swinging, player_.bobAmp, drawing, &draw);
        // -- THE MAGAZINE ARRIVES WHEN THE ANIMATION DOES -------------
        //
        // (user 2026-09-18: "the gun then reloads. there are animations for
        // the reload cycle.")
        //
        // IMMEDIATELY AFTER held_.update, which is the frame the clock this
        // asks about has just been advanced on. reloadDone() is an EDGE and
        // it consumes itself -- see its note -- so this refills once and
        // the badge pops once.
        //
        // NOT GATED ON THE GUN BEING IN HAND. It cannot be running unless
        // it was: scrolling off the rifle cancels the cycle outright
        // (HeldItem::cancelReload), which is the one thing that has to be
        // true for this line to be safe.
        // -- THE CYCLE, ONE LINE PER DRAWN FRAME ----------------------
        //
        // BEFORE reloadDone SO THE PHASE IS THE ONE THAT WAS ON SCREEN
        // this frame, and not the one the boundary has just moved to.
        // See App::lastReloadStrip_ for why an order needs a log at all.
        if (opt_.swingLog) {
            const int st = held_.reloadStrip();
            if (st != lastReloadStrip_) {
                lastReloadStrip_ = st;
                if (st >= 0) {
                    std::printf("v2: reload frame %02d  %s  (%d round(s) left)\n", st,
                                held_.reloadPhaseName(), held_.reloadLeft());
                    std::fflush(stdout);
                }
            }
        }
        if (held_.reloadDone()) {
            // WHICHEVER GUN IS IN THE HAND -- and it cannot be a different
            // one from the gun that started the cycle, because changing
            // hands cancels it (HeldItem::cancelReload).
            //
            // ONCE PER TURN OF THE STRIP, not once per reload: a revolver
            // gets a round per turn and the badge steps 1, 2, 3 as the
            // chambers fill, which is the animation being the mechanic
            // rather than a picture of one. A magazine gun's strip turns
            // once and loads the lot. See Tool::reloadRounds.
            // A ROUND IS IN THE GUN. Before the count, because this is
            // the same moment whichever gun it is and does not depend on
            // any of the bookkeeping below -- and once per ROUND, so the
            // revolver ticks six times and the rifle once. See
            // ToolSounds::gunLoaded for why it is the pickup's own voice.
            toolSfx_.gunLoaded();
            const int back = heldGun();
            if (back >= 0) {
                const int per = held_.tool(back).reloadRounds;
                const int now = per > 0 ? mini(gunMagOf(back), gunAmmoOf(back) + per)
                                        : gunMagOf(back);
                setGunAmmo(back, now);
                if (opt_.swingLog) {
                    // reloadLeft() RATHER THAN reloading(): the gun is still
                    // busy on the last round -- the cylinder has yet to swing
                    // shut -- but no more rounds are coming, and that is what
                    // this line is reporting. See HeldItem::reloadLeft.
                    std::printf("v2: %s loaded -- %d of %d%s\n", held_.tool(back).name, now,
                                gunMagOf(back),
                                held_.reloadLeft() > 0 ? "" : "  (reload done)");
                    std::fflush(stdout);
                }
            }
        }
        // THE STRING STARTS CREAKING WITH THE PULL, and is cut the instant
        // it is let go -- whether or not a shaft left, so a half-draw never
        // rings on over the release. The JS engine's playBowStretch and
        // stopBowStretch, on the same two edges.
        if (held_.drewNow()) toolSfx_.draw();
        if (released) {
            toolSfx_.release();
            // AN ARROW IS AWAY. What it is worth is how far the bow was
            // pulled, which is what `draw` carries -- and the whoosh goes
            // with the SHAFT, not with the release: a bow that whooshed on
            // an empty loose would be lying about what happened, which is
            // that engine's own note on the line this comes from.
            if (loose(draw)) {
                toolSfx_.loosed();
                // ...AND THE FIRST ONE IS A DISCOVERY. Inside the same
                // test as the whoosh, which is the point v1 makes about
                // where this belongs: both are things that only happened
                // if a shaft actually left the string.
                unlockProjectile();
            }
        }
        // ...and the re-nock when the bow settles back to rest with a fresh
        // arrow on the string. Silent until sound/bow/reload.mp4 exists --
        // see ToolSounds::open.
        if (held_.nockedNow()) toolSfx_.nocked();
        // WHICH ANIMAL IS UNDER THE CROSSHAIR THIS FRAME -- the exact
        // pass only, so the memory is of what you actually pointed at. See
        // kStickyM in ai/lifehit.h.
        if (world_.flyersLoaded()) {
            const int onNow = lifeHits_.aimExact(world_, pos_, forward());
            if (onNow >= 0) recentAim_ = onNow, recentAimMs_ = simMs_;
        }
        // A GROWN WHEAT PLANT TAKES THE BLOW (user 2026-10-17: "when I left click the wheat with my hand, the hand doesnt
        // swing"): the click used to harvest on the press and cancel the swing, as a campfire pickup does; now the hand
        // swings like any blow and the plant crumbles AT THE IMPACT -- and that is all the blow does (harvestCrop: true
        // when a plant was under the crosshair), so it never goes on into the bed behind it
        // ...AND A REED BED THE SAME (user 2026-10-18: "let the reeds in the water able to be hit down like the wheat"):
        // cutReed crumbles it into wheat pieces and spends the blow
        // ...and a lily pad (user 2026-10-18: "let the lillypads be broken and absorbed as well") -- breakLilyPad
        // ...AND ONLY WHILE YOU ARE ALIVE (user 2026-10-18: "the player seemed to have killed the shark even on the player
        // death"): a blow lands at the swing's impact, a quarter second after the click, and the input gate stops new
        // swings at the death -- not one already in the air: the bite that killed you and your last blow killed each other
        if (held_.struck() && deathAtMs_ < 0.0 && !harvestCrop() && !cutReed() && !breakLilyPad()) {
            // THE IMPACT FRAME. What a bite would be spent on; for now it
            // is the verdict and nothing else -- see the header of
            // render/helditem.h for why there is nothing to carve.
            lastSwing_ = swingRay(wideWalkWorld(kSwingWorldM), pos_, forward());
            // ...A FLOWER-LAYER PLANT NEARER TAKES IT, a chunk out as a bush's (user 2026-11-24: "when hitting this
            // fower/bush it instantly dissapears... it should only take a chunk out like everything else")
            plantSwing(pos_, forward(), lastSwing_.hit ? lastSwing_.dist : swingReachM(forward()), &lastSwing_);
            // ...A HOUSE IN THE WAY TAKES THE BLOW (user 2026-11-17: "make the buildings able to be hit with tools, just like
            // the environment"): the map's buildings (world/app_bridge.cpp) -- nearer than whatever the swing found, a bite
            // out of the wall with any tool or the bare hand, the knock, and nothing behind it struck
            {
                Vec3 hp;
                float hd = 0.0f;
                const float reach = swingReachM(forward());
                if (houseRay(pos_, forward(), reach, &hp, &hd) && (!lastSwing_.hit || hd <= lastSwing_.dist + 0.05f) &&
                    houseChip(hp, forward(), 4) > 0) {
                    toolSfx_.knock();
                    lastSwing_ = Swing{};
                }
            }
            // ...BUT A BOULDER'S TOP IS GROUND TO THE WALK (ClipGround::bodyTopVox -- so you can stand on it), and the
            // swing's ground march met THOSE columns first: /handtest, 6 boulders x 5 aims, 20 of 30 blows "struck the
            // ground" at the rock's own distance (user 2026-10-13: "hitting a rock with the hand only works
            // sometimes"). A ground hit inside a boulder's footprint (and under its top) is the boulder.
            // (asked of the boulders THEMSELVES, not of swingRayModels: that one tests a model's bottom 2 m only, so a
            //  high blow at a tall boulder found nothing -- the second /handtest still had 16 of 30 as ground)
            if (clip_.ok && lastSwing_.hit && lastSwing_.kind == Swing::Ground) {
                const WalkWorld ww = wideWalkWorld(kSwingWorldM);
                const Vec3 &gp = lastSwing_.point;
                for (int k = 0; k < ww.solidCount; ++k) {
                    const Solid &rock = ww.solids[k];
                    if (rock.ownerChunk != World::kStreamTreeOwner || !rock.standable) continue;   // (a boulder: rocksNear)
                    if (std::fabs(gp.x - rock.cx) > rock.hx + 0.3f || std::fabs(gp.z - rock.cz) > rock.hz + 0.3f) continue;
                    if (gp.y > rock.top + 0.3f || gp.y < rock.baseY - 0.3f) continue;
                    lastSwing_.kind = Swing::Rock;
                    lastSwing_.solid = rock;
                    lastSwing_.soft = lastSwing_.anyTool = false;
                    break;
                }
            }
            // ...AND ON THE STREAMED GROUND, WHAT IT IS MADE OF (2026-10-13): the clipmap's own material -- granite,
            // soil, the peaks' snow -- as the shaft reads it (clipSpoil), so the pick and the hand know stone
            if (clip_.ok && lastSwing_.hit && lastSwing_.kind == Swing::Ground) {
                // ...READ IN THE GROUND, NOT OVER IT (user 2026-10-13: "when hitting dirt with the hand, sometimes it plays
                // the cant do it sound"): a blow landing on a grass blade, or exactly on a column's top face, put the point
                // in the air over the column -- clipSpoil found nothing solid there, the material stayed unknown, the hand
                // took it as soil the soil rule did not know, and the blow KNOCKED (and dug nothing). Down into the top voxel.
                // ...IN THE COLUMN THE RAY STOPPED IN (user 2026-10-18: "make the stone tools more accurate across the board.
                // im finding that sometimes the tools are not hitting the right chunk"): the hit point lies on the struck
                // voxel's face -- on a step's SIDE, exactly between its column and the lower one in front -- so topAt read
                // either, and the lower one pulled the bite down into the ground under the face. The struck voxel's own
                // middle across, its column's top for the height.
                if (lastSwing_.gvoxOk) {
                    lastSwing_.point.x = (float(lastSwing_.gvox[0]) + 0.5f) * VOXEL_M;
                    lastSwing_.point.z = (float(lastSwing_.gvox[2]) + 0.5f) * VOXEL_M;
                    lastSwing_.point.y = std::min(lastSwing_.point.y, (float(lastSwing_.gvox[1]) + 0.5f) * VOXEL_M);
                }
                const float top = clip_.topAt(lastSwing_.point.x, lastSwing_.point.z);
                if (top > -1e29f && lastSwing_.point.y > top - 0.5f * ClipGround::kCell0)
                    lastSwing_.point.y = top - 0.5f * ClipGround::kCell0;
                std::vector<uint8_t> probe;
                int pn = 0;
                Vec3 pa{0.0f, 0.0f, 0.0f};
                if (const uint8_t m = clipSpoil(clip_, lastSwing_.point, 0, &probe, &pn, &pa)) lastSwing_.material = m;
            }
            // -- ...AND THE THINGS THAT ARE NOT PART OF THE WORLD ANY MORE -
            //
            // "when a tree falls ... the player is unable to interact with
            // that felled object." swingRay walks the terrain and
            // `w.solids`, which is the list of things PLACED in the world,
            // and a felled tree left that list the moment it came down.
            // Nothing the tool asked could see it.
            //
            // Asked here rather than folded into swingRay because the ray
            // lives in render/helditem.h, which knows about a world you can
            // walk on and nothing about the debris band -- and because the
            // answer is compared on DISTANCE like any other: a log in front
            // of a rock wins, a rock in front of a log does not.
            // ...AND THE CAVE'S ROCK, nearer than whatever that found (world/app_cave.cpp: "I cant use any of the stone
            // tools on the cave walls") -- its own voxels, which neither the ground's march nor the models' pass sees
            caveSwing(&lastSwing_);
            // ...AND A [B] HOUSE'S WOOD, the same way (houseSwing: "the axe should take chunks out just like trees")
            houseSwing(&lastSwing_);
            // THE HAMMER HEALS WHERE IT LANDS (user 2026-10-31: "let the hammer hit the broken area, and then it heals. play
            // the animation first"): the click swings it as any tool, and at this impact what the cabin lost round where it
            // lands goes back (hammerMend) -- the blow spent on that; nothing to mend there, it knocks as ever
            if (hammerMend()) lastSwing_ = Swing{};
            lastDebris_ = DebrisHit{};
            {
                const Vec3 eye = pos_, dir = forward();
                DebrisHit dh;
                // ...A CHUNK LYING ON THE GROUND WINS OVER THE GROUND UNDER IT (user 2026-10-18: "sometimes the tools are
                // not hitting the right chunk"): a loose body rests on the solver's ground patch, sampled every 4 voxels
                // and smoother than the drawn 10 cm columns, so it sits a little INTO them -- the ray met a column's top
                // first and the pick dug the ground beside the chunk it was aimed at. Within kLooseOverGroundM behind a
                // GROUND hit, the chunk is what was meant (a model or another body still wins on distance alone).
                constexpr float kLooseOverGroundM = 0.15f;
                const float slack = (lastSwing_.hit && lastSwing_.kind == Swing::Ground) ? kLooseOverGroundM : 0.0f;
                if (world_.debrisRay(eye, dir, swingReachM(dir) + slack, &dh) &&
                    (!lastSwing_.hit || dh.t < lastSwing_.dist + slack)) {
                    lastDebris_ = dh;
                    lastSwing_ = looseSwing(dh, eye, dir);
                }
            }
            felled_ = false;   // per blow, not per fell -- see the swing log
            // -- ...AND A LIVING THING UNDER THE CROSSHAIR TAKES IT FIRST -
            //
            // (user 2026-09-14: "when hitting life, it turns an emmisive
            // red".)
            //
            // AHEAD OF EVERYTHING, which is v1's order -- its left click
            // calls tryKillCreature before the world bite. A rabbit
            // standing on grass is nearer than the grass, and a swing has
            // to spend itself on the first thing it meets or you dig a pit
            // through the animal you were aiming at.
            //
            // SPENDING THE SWING IS WHAT SILENCES THE REST. An emptied
            // lastSwing_ takes the tool knock, the amber sparks and the
            // whole bite chain with it -- the same idiom breakWheat and
            // tillGround use below, and the reason a blow on flesh throws
            // v1's RED embers instead of the rocks' amber ones rather than
            // both.
            // -- ...AND THE SPEND HAS TO SURVIVE THE RE-ASK BELOW -----
            //
            // (user 2026-09-15: "your still creating regular broken life
            // peices upon being killed ... the regular peices are getting
            // absorbed by the player".)
            //
            // EMPTYING lastSwing_ IS NOT ENOUGH ON ITS OWN. Forty lines
            // down, "A TOOL THAT WAS REFUSED ASKS AGAIN" re-runs the ray
            // against the MODELS whenever toolTakes says no -- and an
            // emptied swing is a refusal by definition (`if (!s.hit) return
            // false`). So every kill was followed by the tool re-aiming at
            // whatever stood behind the animal and carving it: a second set
            // of pieces, ordinary ones, which the player then absorbed.
            //
            // The flag says what happened rather than leaving it to be
            // inferred from an empty struct, which is the mistake above in
            // one word.
            // (...or on a spider web in front of it -- strikeWeb: the blow tears it down, nothing else)
            // ...OR ON A CARROT OR AN ONION (user 2026-10-21: "let the player hit the carrot first, and then the carrot
            // pops up. currently its instant and the player never swings its fist"): the blow lifts it out to hover
            // (pickCarrot), on the impact frame, and nothing behind it is dug
            // (...THE CARROT, THE ONION AND THE FOREST'S APPLES ON THE RIGHT BUTTON since 2026-11-21 -- user: "let the player
            //  pick up the apple by right clicking... make the carrot pickup also right click instead of left click":
            //  pickCarrot is in the right button's chain, app_input.cpp, after the tree fruit)
            const bool spentOnLife = strikeLife() || strikeWeb() || caveStrikeWeb() || strikePlant();   // (+ the foliage, 2026-11-23)
            if (spentOnLife) lastSwing_ = Swing{};
            // -- AND A CHUNK COMES OUT OF IT ------------------------------
            //
            // The impact frame is where the JS engine takes its bite, and
            // this is the same moment. What v2 cannot do is make the HOLE:
            // -- AND A CHUNK COMES OUT OF IT -----------------------------
            //
            // Ground and rock are the two that give. A trunk is an
            // instanced model rather than terrain, so it needs the private
            // copy the volume was kept for and is not wired here yet.
            // A TOOL TAKES ITS OWN MATERIAL AND NOTHING ELSE. The pick is
            // for stone, the axe is for wood, and swinging the wrong one
            // lands the blow and the sound but moves no voxels. Takes is
            // declared on the Tool (render/helditem.h) rather than guessed
            // from its name here, so a new tool states what it bites.
            //
            // BEDROCK IS NOT STONE FOR THIS PURPOSE. It is the floor of the
            // world -- see the note over mat::BEDROCK -- and a pick that
            // could take it out would open a hole into nothing.
            size_t dug = 0;
            // A TOOL THAT WAS REFUSED ASKS AGAIN, WITHOUT THE GROUND.
            //
            // swingRay reports the NEAREST thing under the crosshair, and
            // beside a boulder the terrain frequently is nearer -- stand
            // against a rock, aim a little down, and the ground march
            // answers first. The blow comes back as Ground on grass, the
            // pick refuses it because grass is not stone, and the rock you
            // were plainly aiming at goes untouched. Which rocks that
            // happens on depends on where you stand, not on the rock.
            //
            // So when the tool has been refused, the models are asked on
            // their own -- same ellipses, same reach, just without the
            // ground winning on distance. If one is there, that is what the
            // blow was for.
            // ...AND IT ASKS WHENEVER IT WOULD OTHERWISE DO NOTHING, not
            // only when the ground won. A swing can also come back as NO
            // hit at all -- the collider ellipse is measured over the
            // bottom two metres of a model, so a ray passing over a
            // boulder's shoulder misses it entirely while the stone is
            // plainly under the crosshair. Both cases end the same way,
            // with the blow doing nothing, so both ask the same question.
            // THE TEST IS "WAS IT REFUSED", SAID IN ONE WORD. It used to be
            // spelled out as "not a rock and not a trunk" plus the two
            // wants below, which came to the same thing for four kinds and
            // to the wrong thing for the fifth: an axe that had already
            // found a felled tree would ask again and be handed the
            // STANDING tree behind it, because Loose is not Trunk.
            // -- THE BARE HAND TAKES A SMALL CHUNK OF A TREE ------------
            //
            // (user 2026-10-13: "have the hand be able to take out a small
            //  chunk of a tree. make the chunk twice as small as the chunk
            //  when the axe hits it".)
            //
            // The empty slot's arm (Tool::bare) takes Nothing, so toolTakes
            // refuses it everywhere -- this is the one exception, a standing
            // trunk, at kHandRadiusVox: 5 voxels across to the axe's 7 (half
            // of 7 is not a voxel). A pickup that landed in that slot is a
            // tool again, hence models.empty().
            // ...AND STONE (user 2026-10-13: "have the hand able to take chunks
            // out of stone. whether the stone is in a rock, or the ground"):
            // what the PICK calls stone (toolTakes Stone -- a boulder, stone
            // ground; never bedrock), but not a mushroom cap, a bush or a hive.
            // handAs says what the hand bites a swing as, Nothing if it does not.
            constexpr int kHandRadiusVox = 2;
            const bool bareHand = held_.ready() && held_.tool(held_.selected()).bare >= 0 &&
                                  held_.tool(held_.selected()).models.empty();
            // ...AND NOW EVERYTHING (user 2026-10-13: "let the player take chunks out of the terrain too. whether its
            // dirt, stone, clay, grass ... just let the player be able to take a small chunk out of everything for
            // now"): a trunk as wood, a boulder as stone, a cap or a bush as a plant, a loose body as what it is, the
            // ground as stone or soil by its material -- all but BEDROCK, the world's floor (see toolTakes' pick).
            // What it is decides only the sound; the chunk is kHandRadiusVox whatever it is.
            const auto handAs = [&](const Swing &s) {
                if (!bareHand || !s.hit) return Takes::Nothing;
                switch (s.kind) {
                    case Swing::Trunk: return Takes::Wood;
                    case Swing::Rock: return (s.soft || s.anyTool) ? Takes::Wood : Takes::Stone;
                    case Swing::Loose: return s.takesAs != Takes::Nothing ? s.takesAs : Takes::Stone;
                    case Swing::Ground:
                        if (s.material == mat::BEDROCK || s.ore) return Takes::Nothing;   // (a cave's ore: a tool's -- caveSwing)
                        return isStoneMat(s.material) ? Takes::Stone : Takes::Soil;
                    default: return Takes::Nothing;
                }
            };
            if (!spentOnLife && !toolTakes(held_.takes(), lastSwing_) &&
                handAs(lastSwing_) == Takes::Nothing) {
                const Takes tk = held_.takes();
                const bool wantStone =
                    tk == Takes::Stone &&
                    !(lastSwing_.kind == Swing::Ground && pickTakesMat(lastSwing_.material));
                // ...AND AN AXE NOW WANTS A MUSHROOM AS WELL AS A TRUNK,
                // so the model re-ask below cannot test for Trunk alone:
                // aim down at a cap growing on a bank and the terrain wins
                // on distance every time, which is the exact failure the
                // note above describes for a pick beside a boulder.
                const bool wantWood = tk == Takes::Wood;
                // ...AND ANY TOOL WANTS A BUSH (Swing::anyTool), so every
                // tool asks the models again, and a bush answers all of them.
                // ...AND SO DOES THE BARE HAND, for a trunk behind the ground.
                if (wantStone || wantWood || tk != Takes::Nothing || bareHand) {
                    const Vec3 eye = player_.eyePosition(), dir = forward();
                    Swing best;
                    const Swing ms = swingRayModels(wideWalkWorld(kSwingWorldM), eye, dir);
                    if (ms.hit && (ms.anyTool || (wantStone && ms.kind == Swing::Rock) ||
                                   handAs(ms) != Takes::Nothing ||
                                   (wantWood && (ms.kind == Swing::Trunk ||
                                                 (ms.kind == Swing::Rock && ms.soft)))))
                        best = ms;
                    // ...AND THE LOOSE BODIES ON THE SAME TERMS, which is
                    // the case that matters most: a log is ON THE GROUND,
                    // so the terrain march wins on distance more often than
                    // not and the axe was refused for grass while the log
                    // was plainly under the crosshair.
                    DebrisHit dh;
                    if (world_.debrisRay(eye, dir, swingReachM(dir), &dh)) {
                        const Swing ls = looseSwing(dh, eye, dir);
                        if ((toolTakes(tk, ls) || handAs(ls) != Takes::Nothing) && (!best.hit || ls.dist < best.dist)) {
                            best = ls;
                            lastDebris_ = dh;
                        }
                    }
                    if (best.hit) lastSwing_ = best;
                }
            }
            // ...AND WHAT IT SOUNDED LIKE, decided on the swing that is
            // finally going to be acted on. The tool declares what it can
            // take (Takes, in render/helditem.h) and the blow decides the
            // rest, exactly as toolTakesFor and playToolHit split the job in
            // the engine this comes from.
            //
            // AFTER THE SECOND ASK, NOT BEFORE IT. It used to ring off the
            // first swingRay, which is a verdict the block above exists to
            // overturn -- so a tool that was refused by the ground and then
            // accepted by the rock behind it played the WRONG-TOOL knock
            // over a blow that carved. "A sound that disagrees with the
            // swing is worse than no sound, because it teaches the player
            // the wrong thing about their tool" -- and it is a felled log,
            // which is nearly always lying ON something, that made it
            // happen every time instead of occasionally.
            // -- ...EXCEPT THE HOE'S, WHICH WAITS FOR THE TILL ---------
            //
            // (user 2026-09-24: "the hoe is still playing the block.mp4
            //  sometimes".)
            //
            // blow() judges ONE voxel -- the one the ray touched -- and the
            // till turns every tillable column within kTillRadiusM of it. A
            // swing that landed on a stray un-tillable voxel (the ground
            // ramp, a seed, a pebble) still turned the dirt around it, and
            // knocked as it did. So the hoe is not asked here: breakWheat
            // and tillGround below play the dirt take when they change
            // something, and only a hoe blow that changed NOTHING is
            // judged by blow() -- where the knock is the truth.
            const bool hoeBlow = held_.takes() == Takes::Earth;
            const Swing hoeSwing = lastSwing_;
            // the bare hand's bite sounds like what it took -- wood as the axe's does, stone as the pick's
            const Takes handT = handAs(lastSwing_);
            const bool handBite = handT != Takes::Nothing;
            // A MUSHROOM SOUNDS LIKE ITS BOUNCE (user 2026-10-19: "give the mushroom a hit sound that matches the mushrooms
            // jumping sound"): every blow that lands on one -- fist or tool -- plays the bounce's boing, not the knock
            const bool mushHit = lastSwing_.hit && (lastSwing_.solid.bouncy || (lastSwing_.solid.ownerChunk == World::kStreamTreeOwner &&
                                                                               trees_.isMushroomKind(lastSwing_.solid.modelIndex)));
            const bool boing = mushHit && feet_.ready() && feet_.hasBounce();
            if (boing) feet_.bounce(0.0f);
            // (...and with no bounce take to play -- a clone without sound/nature, a headless run -- still a soft blow, never
            //  the tool's rock or wood take: user 2026-10-27, "mushroom are not playing the right sound either")
            Swing mushSoft = lastSwing_;
            mushSoft.foliage = true;
            // A /BENCH SOUNDS LIKE WOOD (user 2026-11-29: "when hitting the bench... play the wooden sounds"): a blow that lands
            // in a bench's box -- its voxels are the model's own ids, which no take knows as wood -- plays the wood takes, as a
            // cabin's walls do (player/app_mapedit.cpp benchHolds)
            const bool benchStruck = lastSwing_.hit && benchHolds(lastSwing_.point);
            Blow heard = benchStruck     ? (toolSfx_.woodAt(1.0f), Blow::Wood)
                       : hoeBlow || boing ? Blow::Silent
                       : mushHit         ? toolSfx_.blow(held_.takes(), mushSoft)
                                         : toolSfx_.blow(handBite ? handT : held_.takes(), lastSwing_);
            // -- ...AND FOUR SPARKS OFF IT ---------------------------
            //
            // (user 2026-09-14: "everytime a tool hits something, play 4
            // sparks just like in v1. you can import the v1 spark
            // settings.")
            //
            // BESIDE THE SOUND AND FOR THE SAME REASON THE SOUND IS HERE:
            // this is the one line every landed swing passes through, after
            // the second ask has settled WHAT was struck. Fired on the
            // blow rather than on the bite, so a tool that rings off stone
            // it cannot cut still throws sparks -- which is what sparks
            // are, and v1 fires them above its own wound/kill split for
            // exactly that reason.
            if (lastSwing_.hit) particles_.toolSparks(lastSwing_.point, simMs_);
            // Hoisted out of the block below so the log can say WHICH of
            // these refused the blow -- see the NO BITE line.
            const bool stone =
                lastSwing_.kind == Swing::Rock ||
                (lastSwing_.kind == Swing::Ground && pickTakesMat(lastSwing_.material));
            const bool wood = lastSwing_.kind == Swing::Trunk;
            // ...AND THE LOOSE GROUND, WHICH IS ONLY EVER TERRAIN. Stone
            // has two homes -- a boulder and a hillside -- and needs the
            // Rock arm above to cover both. Soil has one: nothing this
            // world places as a model is made of it, so there is no second
            // arm here and a shovel swung at a rock or a trunk simply
            // knocks. See isSoilMat.
            const bool soil =
                lastSwing_.kind == Swing::Ground && isSoilMat(lastSwing_.material);
            // -- THE WHEAT BREAKS FIRST, AND FOR ANY TOOL -------------
            //
            // (user 2026-09-14: "when the player left clicks the wheat, the
            // wheat breaks, and the seeds and wheat drop.")
            //
            // AHEAD OF THE BITE CHAIN, because a blade is nearer than the
            // ground it grows on and the swing has to spend itself on the
            // first thing it meets. Without that, standing in a field and
            // swinging a shovel would dig a pit THROUGH the wheat, which is
            // the ground winning an argument it should not have been in.
            //
            // AND FOR ANY TOOL, which is why this is not a Takes. `left
            // clicks the wheat` is the whole condition -- straw does not
            // care whether you brought an axe -- and an empty hand works
            // too, since the swing is what lands, not the head on it.
            //
            // A MISS IS ORDINARY. mow() returns zero on a column with
            // nothing standing on it, and this then falls through to the
            // ordinary blow below exactly as if the wheat had not been
            // asked about. That is also what stops one plant paying out
            // twice: the second swing finds it already cut.
            // -- ...AND A HOE TURNS THE EARTH INSTEAD OF BREAKING IT ---
            //
            // BESIDE THE WHEAT AND FOR THE SAME REASON: both are swings
            // that spend themselves without taking a bite, so both have to
            // be settled before the chain below decides what came out of
            // the ground. The hoe is FIRST of the two -- a hoe swung at a
            // stand of wheat should turn the earth under it, not harvest
            // it, because that is the tool you chose.
            // -- THE WHEAT IS ASKED FIRST NOW, AND ONLY THE HOE CUTS IT -
            //
            // (user 2026-09-14: "make it where only the hoe can break the
            // wheat. if any other tool does it, play the antibreak sound.")
            //
            // THE ORDER IS THE OTHER WAY ROUND FROM YESTERDAY, and the note
            // that stood here argued for the old one: "a hoe swung at a
            // stand of wheat should turn the earth under it, not harvest
            // it, because that is the tool you chose." That was written
            // when ANY tool harvested, so the hoe needed protecting from
            // the wheat. Now the hoe is the only thing that harvests, and a
            // hoe swung at a stand of wheat is a player harvesting -- there
            // would be no other way to do it.
            //
            // Ground with nothing standing on it still tills, because
            // breakWheat answers false there and the chain falls through.
            // -- THE FRUIT IS NOT TAKEN HERE ANY MORE -----------------
            //
            // (user 2026-09-17: "when the player right clicks on a apple or
            //  orange, the model appears in the right hand".)
            //
            // pickFruit USED TO SIT AT THE FRONT OF THIS CHAIN, and it was
            // wrong twice over. It answered at the impact frame, a quarter
            // of a second after the click, judging an aim the swing itself
            // had already moved -- and it put its 0.9 m gate in front of
            // every axe stroke, so an apple near the line was picked
            // instead of the trunk being chopped. It is on the right button
            // now; see the mouse handler.
            if (breakWheat()) {
                lastSwing_ = Swing{};   // the blow is spent
                if (hoeBlow) heard = Blow::Soil;   // breakWheat played it
            } else if (tillGround()) {
                lastSwing_ = Swing{};
                heard = Blow::Soil;   // tillGround played it
            } else if (hoeBlow) {
                heard = toolSfx_.blow(Takes::Earth, hoeSwing);   // see hoeBlow
            }
            if (lastSwing_.hit) {
                const Takes t = held_.takes();
                // ONE RULE, AND THE AUDIO ASKS THE SAME ONE. This was
                // three comparisons written out here and three more written
                // out in ToolSounds::blow -- see toolTakes in
                // render/helditem.h, which is now the only place either of
                // them asks. The three bools above survive as the LOG's
                // explanation of a refusal, not as the decision.
                if (toolTakes(t, lastSwing_) || handBite) {
                    // V2_HIT_TIMING: where a blow's main-thread time goes, carve / fell / chip / hangers (user
                    // 2026-10-13: "sometimes right as I punch a rock with my fist, the game freezes/hitches really bad")
                    const auto impT0 = std::chrono::steady_clock::now();
                    double impCarve = 0.0, impFell = 0.0, impChip = 0.0;
                    // A BOULDER AND A HILLSIDE BREAK DIFFERENTLY. Terrain is
                    // a chunk to re-mesh; a rock is an INSTANCE that has to
                    // leave its shared model first. Same swing, same radius,
                    // two different edit paths -- see World::carveModel.
                    // BOTH ARMS BRACED, AND NOTHING BETWEEN THEM. This
                    // has now broken twice in the same way and both times
                    // the symptom was identical -- a rock that breaks and
                    // gives back no chunk, while the hillside behind it
                    // gets dug instead.
                    //
                    // The first time the else was unbraced and took only
                    // the assignment. The second time a felling test was
                    // added BETWEEN the two arms, which quietly re-bound
                    // the else to that test: every blow on a rock then ran
                    // dig() as well, which carved the terrain and
                    // overwrote the spoil with air on its way past.
                    //
                    // So the decision is one statement with two braced
                    // arms, and anything that wants to run afterwards runs
                    // AFTER it.
                    // A FELLED TREE IS A THIRD EDIT PATH, and it goes at
                    // the FRONT of the chain for the reason the note above
                    // gives: anything squeezed between the arms re-binds
                    // the else. A body has no chunk, no instance and no
                    // stump to leave -- what it has is its own voxels, and
                    // World::carveDebris takes the bite out of those and
                    // then asks whether what is left is still one thing.
                    // That question is the "break": see World::breakDebris.
                    gSpoilBase = 0u;   // the spoil's table: the wood's, unless a path below says otherwise
                    bool caveDug = false;   // (the cave arm's -- see the undermine ask below)
                    bool houseDug = false;   // (the house arm's -- its hangers wear its table)
                    if (lastSwing_.kind == Swing::Loose) {
                        gSpoilBase = world_.debrisMatBase(lastDebris_.slot);   // (a chip keeps its body's colours)
                        dug = world_.carveDebris(physics_, lastDebris_, handBite ? kHandRadiusVox : toolDigR(held_, kDigRadiusVox), simMs_,
                                                 &spoilVol_, &spoilN_, &spoilAt_, &spoilYaw_)
                                  ? 1u
                                  : 0u;
                    } else if (houseHit_.on && lastSwing_.kind == Swing::Trunk &&
                               std::fabs(lastSwing_.point.x - houseHit_.point.x) + std::fabs(lastSwing_.point.y - houseHit_.point.y) +
                                       std::fabs(lastSwing_.point.z - houseHit_.point.z) < 1e-4f) {
                        // A [B] HOUSE'S WOOD (houseSwing): its own voxels, a bite as a tree's -- on the model's own table
                        gSpoilBase = world_.flyerMatBase(houseKinds_[size_t(houses_[size_t(houseHit_.house)].kind)].model);
                        dug = houseCarve(handBite ? kHandRadiusVox : toolDigR(held_, kDigRadiusVox), &spoilVol_, &spoilN_, &spoilAt_, &spoilYaw_)
                                  ? 1u
                                  : 0u;
                        houseDug = true;
                    } else if (lastSwing_.kind == Swing::Rock ||
                               lastSwing_.kind == Swing::Trunk) {
                        // -- A BLOW ON THE HIVE IS A BLOW ON THE SWARM --
                        //
                        // (user 2026-09-16.) A hive is decor kind 5 and
                        // arrives here as a Swing::Rock like every other
                        // model, so modelKind is the only thing that can
                        // tell it from a boulder. Asked BEFORE the carve,
                        // because the carve can destroy the hive outright
                        // and then there is nothing left to identify.
                        if (lastSwing_.solid.modelKind == 5)
                            bees_.anger(lastSwing_.point, kBeeAngerM);
                        dug = world_.carveModel(lastSwing_.solid, lastSwing_.eye,
                                                lastSwing_.dir, lastSwing_.reach,
                                                handBite ? kHandRadiusVox : toolDigR(held_, kDigRadiusVox),
                                                &spoilVol_, &spoilN_,
                                                &spoilAt_, &spoilYaw_)
                                  ? 1u
                                  : 0u;
                    } else if (caveHit_.on && lastSwing_.kind == Swing::Ground &&
                               std::fabs(lastSwing_.point.x - caveHit_.point.x) + std::fabs(lastSwing_.point.y - caveHit_.point.y) +
                                       std::fabs(lastSwing_.point.z - caveHit_.point.z) < 1e-4f) {
                        // A CAVE'S ROCK (caveSwing): its own voxels, its own chunk -- on the hit tile's own colour table
                        spoilYaw_ = 0.0f;
                        gSpoilBase = 0u;
                        dug = caveDig(handBite ? kHandRadiusVox : toolDigR(held_, kDigRadiusVox), &spoilVol_, &spoilN_, &spoilAt_, /*ore=*/!handBite,
                                      &gSpoilBase)
                                  ? 1u
                                  : 0u;
                        caveDug = true;
                    } else {
                        spoilYaw_ = 0.0f;   // terrain is not turned
                        const int digR = handBite ? kHandRadiusVox : toolDigR(held_, kDigRadiusVox);
                        // the streamed ground's chunk, read before the dig takes it -- the clipmap's dig throws
                        // nothing (World::dig), so without this a blow left a hole and no chunk (as the shaft's)
                        // (...in the ground's own colours, on the earth swatch's table -- gSpoilBase)
                        if (clip_.ok) clipSpoil(clip_, lastSwing_.point, digR, &spoilVol_, &spoilN_, &spoilAt_, &gSpoilBase);
                        dug = world_.dig(lastSwing_.point, digR, &spoilVol_, &spoilN_, &spoilAt_);
                        // ...AND THE SWAYING BLADES OVER THE HOLE GO WITH IT, not left in the air (TreeStream::grassDug)
                        if (dug && clip_.ok)
                            trees_.grassDug(world_, clip_, clip_.originX + double(lastSwing_.point.x),
                                            clip_.originZ + double(lastSwing_.point.z), float(digR) * VOXEL_M + 0.1f);
                    }
                    // ...AND DIGGING COSTS, THE WAY SWINGING DOES. v1's
                    // vitOnMine, a twentieth of a blow's charge -- see
                    // player/vitals.h. Every carve, not only the ones that
                    // took something: a swing at rock you cannot break is
                    // still work.
                    impCarve = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - impT0).count();
                    vitals_.onMine();

                    // ...AND IF THAT BLOW WAS THE ONE THAT CUT THROUGH, THE
                    // TREE COMES DOWN. Asked of the instance the carve just
                    // edited -- see World::fellTree, which decides by how
                    // much of the tree is no longer standing on anything
                    // rather than by counting blows.
                    // ...AND WHATEVER THAT LEFT STANDING ON NOTHING COMES
                    // DOWN. Asked after every carve on a model, rock or
                    // tree alike -- see World::fellTree, which decides by
                    // what is still connected to the model's bottom rather
                    // than by what kind of thing it is.
                    if (dug && physics_.available() &&
                        (lastSwing_.kind == Swing::Trunk || lastSwing_.kind == Swing::Rock)) {
                        felled_ = world_.fellTree(physics_, lastSwing_.solid, lastSwing_.dir,
                                                  simMs_);
                        if (felled_) birds_.startle(lastSwing_.point, 30.0f);
                    }

                    // ...AND SO DOES WHATEVER WAS STANDING ON THE GROUND
                    // THAT JUST LEFT. The rule above is about one model's
                    // own voxels and seeds from its bottom row, which
                    // assumes there is ground under that row -- so digging
                    // the ground away instead of the model was the one way
                    // to leave a tree hanging that nothing ever asked
                    // about. See World::dropUndermined.
                    // THE GROUND AND ONLY THE GROUND. This was the else of
                    // the test above, which used to mean "anything that is
                    // not a model" and now would also mean a body -- and
                    // asking what a felled log has undermined is asking the
                    // terrain about a hole that is not in it.
                    // ...NOT A CAVE'S (user 2026-10-29: "when hitting the purple crystals in a cave, it was playing the
                    // mushroom sound and also the tree hitting the floor sound"): a cave dig is a Swing::Ground too, and
                    // over a cave the walk cut takes every column to the cave's bottom -- so the woods' mushroom on the
                    // hillside overhead read as standing on nothing and was felled by a blow on a crystal below it, its
                    // landing thud heard in the cave. caveDig drops what its own bite cut loose (its flood)
                    else if (dug && physics_.available() && !caveDug &&
                             lastSwing_.kind == Swing::Ground) {
                        world_.dropUndermined(physics_, lastSwing_.point, simMs_);
                        // ...AND THE SCATTER, WHICH THAT ONE CANNOT SEE.
                        //
                        // (user 2026-09-14: "flowers are still floating
                        // sometimes".) dropUndermined walks the COLLIDERS,
                        // and a flower has none -- it is drawn and walked
                        // through. Same question, second list. See
                        // World::dropScatterUndermined.
                        world_.dropScatterUndermined(
                            physics_, lastSwing_.point,
                            float(toolDigR(held_, kDigRadiusVox)) * VOXEL_M + 0.4f, simMs_);
                    }

                    impFell = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - impT0).count();
                    // ...AND IT DOES NOT SIMPLY VANISH. The piece that came
                    // out becomes a rigid body: thrown a little back toward
                    // the person who swung, tumbling, and -- if it is small
                    // enough to carry -- collected a moment later. See
                    // World::spawnDebris and the absorb note beside it.
                    if (dug && physics_.available()) {
                        // IT POPS OUT WHERE IT WAS. It does not fly at you,
                        // and it is not hurled either -- v1 gives a chip a
                        // small shove ALONG the swing (away from the person
                        // who threw it) and lets gravity do the rest, and a
                        // separated piece gets no launch at all. What makes
                        // it come to you is the timer, not the throw: it
                        // tumbles where it fell for kAbsorbWaitMs and only
                        // then lifts. See World::updateDebris.
                        //
                        // NO THROW, NO SPIN, NO NUDGE CLEAR.
                        //
                        // ...AND IT IS STILL COLLECTED, mushroom or not
                        // (user 2026-09-14: "the chunks themselves obey the
                        // physics temporarily before getting absorbed from
                        // the player, just like it was before"). Nothing
                        // here marks the body scenery -- only the hanger
                        // spawn below does, because only the thing that
                        // came OFF the ground is the mushroom rather than a
                        // piece of it. See World::markScenery.
                        //
                        // It stops being part of the rock and starts being
                        // a body in the same instant and in the same place,
                        // and gravity is the only thing that touches it
                        // after that -- which is what v1 does. Every
                        // previous version of this line pushed the piece
                        // somewhere: along the swing (into the stone), back
                        // out of the face (it walked out along the cut), up
                        // (it floated at you). All of that was working
                        // around a collider that could not have the hole in
                        // it; the piece is stopped by the rock's own voxels
                        // now, so it needs no help getting clear.
                        const Vec3 at = spoilAt_;
                        const Vec3 kNoVel{0.0f, 0.0f, 0.0f};
                        const Vec3 kNoSpin{0.0f, 0.0f, 0.0f};
                        // THE ROCK IT CAME OUT OF, so the piece can be
                        // stopped by that rock's own voxels -- which have
                        // the hole in them. See World::updateDebris.
                        const Solid *srcRock =
                            (lastSwing_.kind == Swing::Rock ||
                             lastSwing_.kind == Swing::Trunk)
                                ? &lastSwing_.solid
                                : nullptr;
                        // ...AND WHAT IT IS MADE OF GOES WITH IT, so the
                        // chip can be hit by the tool that cut it and not
                        // by the other one. Nothing in the spoil could say:
                        // the materials in it are the MODEL's palette ids,
                        // and a boulder's grey is not mat::ROCK. The swing
                        // knows, and this is the only moment it is asked.
                        // A MUSHROOM IS ASKED BEFORE THE KIND IS, because
                        // a cap arrives as Swing::Rock and the Rock arm
                        // would call it stone -- which would leave a chip
                        // of mushroom that only the pick could break up,
                        // off a cap that both tools had just cut.
                        const uint8_t spoilTakes =
                            lastSwing_.kind == Swing::Loose  ? lastDebris_.takes
                            : lastSwing_.soft                 ? uint8_t(kDebrisSoft)
                            : lastSwing_.kind == Swing::Trunk ? uint8_t(kDebrisWood)
                            : lastSwing_.kind == Swing::Rock  ? uint8_t(kDebrisStone)
                            : isSoilMat(lastSwing_.material)  ? uint8_t(kDebrisSoil)
                                                              : uint8_t(kDebrisStone);
                        // (a metal tool's big bite in the standard chunks -- spawnSpoilChunks; a stone tool's, whole)
                        (void)kNoVel, (void)kNoSpin;
                        // A CHUNK OF THE STREAMED GROUND stands on its window's voxels, never on the coarse patch
                        // (user 2026-10-18 -- see v2PatchVsGroundChip in physics.h) -- every piece of it (spawnSpoilChunks)
                        const int chipSlot = spawnSpoilChunks(world_, physics_, spoilVol_, spoilN_, at, simMs_, spoilYaw_, srcRock,
                                                              spoilTakes, kAbsorbAnywhere, gSpoilBase,
                                                              clip_.ok && lastSwing_.kind == Swing::Ground);
                        if (chipSlot >= 0 && clip_.ok && lastSwing_.kind == Swing::Ground)
                            physics_.markGroundChip(world_.debrisBody(chipSlot));
                    }
                    impChip = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - impT0).count();
                    // ...AND THE GROUND THE BITE UNDERCUT COMES DOWN AS A
                    // BODY, not as a deletion. dropTerrainHangers finds
                    // the stone a blow cut loose from bedrock; before this
                    // it was carved away in place and simply vanished.
                    // A tree already did the right thing here, which is
                    // why this read as "only the terrain disappears".
                    {
                        const std::vector<uint8_t> *hv = nullptr;
                        int hn = 0;
                        Vec3 hat{0.0f, 0.0f, 0.0f};
                        float hyaw = 0.0f;
                        // AND THIS IS THE BODY THAT WAS FLYING. A model
                        // smaller than dropModelHangers' 39-voxel box has
                        // its whole severed half taken as hangers -- the
                        // wall never seeds, only the model's own floor does
                        // -- so cutting a mushroom's stem sends the entire
                        // cap down THIS path and never reaches fellTree.
                        // Called stone, it was a small chip of stone, and
                        // small chips are collected: half a second on the
                        // ground and then a curve into the player's hands.
                        if (world_.takeHangers(&hv, &hn, &hat, &hyaw)) {
                            // A PLANT IS BUILT THE WAY A TREE'S PIECE IS,
                            // not as a chip -- see World::spawnCutPlant,
                            // which is the whole of "it gets slingshot
                            // everywhere" (user 2026-09-23).
                            world_.spawnHangerBody(
                                physics_, *hv, hn, hat, hyaw,
                                lastSwing_.soft ? uint8_t(kDebrisSoft)
                                : isSoilMat(lastSwing_.material)
                                    ? uint8_t(kDebrisSoil)
                                    : uint8_t(kDebrisStone),
                                lastSwing_.soft, simMs_,
                                houseDug ? gSpoilBase   // (a house's piece: its table)
                                : (lastSwing_.kind == Swing::Rock || lastSwing_.kind == Swing::Trunk || lastSwing_.soft)
                                    ? world_.matBaseOf(lastSwing_.solid)   // (a mushroom's cap: its own colours)
                                    : 0u);
                            // ...AND A MUSHROOM THAT CAME OFF THE GROUND
                            // STAYS ON IT. This is the body that was
                            // flying: a model smaller than
                            // dropModelHangers' 39-voxel box never seeds
                            // from the box WALL, only from its own floor,
                            // so the whole severed cap arrives here in one
                            // piece -- and small enough to be collected.
                            //
                            // THE BITE IS NOT MARKED AND THIS IS, which is
                            // the whole distinction: what a blow knocks
                            // OUT is loot, what a blow cuts FREE is the
                            // mushroom.
                            //
                            // EVERY SOFT HANGER, NOT THE BIG ONES ONLY,
                            // and a size test is what that replaces: the
                            // bite is a radius-3 sphere, 113 voxels, and
                            // a small cap is about a hundred -- they
                            // overlap, so no threshold can tell a crumb
                            // from a cap. In practice there are no crumbs.
                            // Hangers appear only where a bite DISCONNECTS
                            // something, and a cap has been solid since it
                            // stopped being hollow, so the one place a
                            // mushroom comes apart is the stem. If a rim
                            // ever does nick off, it lies on the ground
                            // instead of being collected -- which is the
                            // safe way round to be wrong.
                            //
                            // (spawnHangerBody marks it.)
                            //
                            // THE CAP, NOT ITS CHUNKS. When it breaks on
                            // its clock the pieces are loot, the same as a
                            // felled tree's -- see PendingChunk in World.
                        }
                    }
                    if (World::hitTiming()) {
                        const double all = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - impT0).count();
                        std::printf("  impact   [f%d] kind %d%s: %.1f ms -- carve %.1f  fell %.1f  chip %.1f  hangers %.1f%s%c", frameTick_,
                                    int(lastSwing_.kind), handBite ? " (fist)" : "", all, impCarve, impFell - impCarve,
                                    impChip - impFell, all - impChip, felled_ ? "  TIMBER" : "", 10);
                        std::fflush(stdout);
                    }
                }
            }

            if (opt_.swingLog) {
                static const char *kWhat[] = {"air", "ground", "trunk", "rock", "loose"};
                static const char *kHeard[] = {"silent", "wood", "rock", "knock", "soil", "leaf"};   // (Blow's order)
                // The FRAME, so a --swing-log run can be replayed one frame
                // at a time with --shot-frame and the terrain compared
                // across the blow. Correlating them by eye does not work:
                // a swing lands about every thirty frames.
                std::printf("v2: [f%d] swing -> %s", frameTick_,
                            kWhat[int(lastSwing_.kind)]);
                // How many chunks that blow asked to be re-meshed. A disc
                // that lands a slab at a time is this number against the
                // adopt budget -- see World::remesh.
                if (world_.lastRemesh)
                    std::printf("  [remesh %d chunks]", world_.lastRemesh);
                if (lastSwing_.hit) std::printf("  %.2f m", lastSwing_.dist);
                if (caveInside_) {   // (where from, which way, and whether the cave's own pass claimed it)
                    const Vec3 fw = forward();
                    std::printf("  [eye %.2f %.2f %.2f dir %.2f %.2f %.2f%s]", pos_.x, pos_.y, pos_.z, fw.x, fw.y, fw.z,
                                caveHit_.on ? (caveHit_.plant >= 0 ? " cave plant" : " cave rock") : " not the cave");
                }
                std::printf("  %s -> %s%s", held_.name(), boing ? "boing" : kHeard[int(heard)], mushHit && !boing ? " (a mushroom; no bounce take loaded)" : "");
                if (dug) std::printf("  DUG %zu chunk(s)", dug);
                if (felled_) std::printf("  TIMBER");
                // WHY NOTHING HAPPENED, when nothing happened. "the pick is
                // not working 100% of the time" is three different failures
                // wearing one face -- the tool refused the material, the
                // carve moved no voxels, or the piece could not be spawned
                // -- and they are told apart here rather than guessed at.
                else if (lastSwing_.hit)
                    std::printf("  NO BITE: takes=%d stone=%d wood=%d soil=%d mat=%u",
                                int(held_.takes()), int(stone), int(wood), int(soil),
                                unsigned(lastSwing_.material));
                if (dug) {
                    int solid = 0;
                    for (uint8_t v : spoilVol_)
                        if (v != mat::AIR) ++solid;
                    std::printf("  spoil=%d/%d loose=%d rockcol=%d/%d", solid, spoilN_,
                                world_.looseCount(), physics_.convexMade(),
                                physics_.convexTried());
                }
                std::printf("\n");
                std::fflush(stdout);
            }
        }
    }

    // The BOB counts as movement. It shifts the eye every frame while
    // walking, so the accumulated samples describe a viewpoint that no
    // longer exists -- exactly as if the camera had been flown.
    const bool camMoved = lengthSq(pos_ - before) > 1e-10f;
    moving_ = moving_ || camMoved;
    // A MOVING TOOL COUNTS AS MOVEMENT, for exactly the reason the bob
    // does: the samples already in the film were drawn for a viewmodel that
    // is now somewhere else, and averaging them with the new ones smears
    // the axe rather than converging it. It is bounded -- animating() goes
    // false a moment after the swing ends and the hand settles -- so a
    // still player still gets a converged frame.
    return camMoved || turned || held_.animating() || arrows_.inFlight() > 0;
}

void ForestApp::checkDemodulation(Falcor::RenderContext *ctx) {
    std::printf("  check    demodulation round trip, 1 spp\n");
    tracer_.setDenoising(false);
    tracer_.setDemodulate(true);
    tracer_.resize(opt_.r.width, opt_.r.height, opt_.r.width, opt_.r.height);

    Camera cam;
    const float groundY = world_.terrain.heightM(opt_.camX, opt_.camZ);
    cam.origin = Vec3(opt_.camX, groundY + opt_.eye, opt_.camZ);
    cam.target = cam.origin + Camera::direction(opt_.yaw, opt_.pitch) * 50.0f;
    cam.fovDeg = opt_.fov;
    cam.aperture = opt_.aperture;
    cam.focusDist = opt_.focus > 0.0f ? opt_.focus : 40.0f;

    RenderSettings r = opt_.r;
    r.spp = 1;
    r.samplesPerFrame = 1;
    world_.flushFlyerInstancesNow();   // (see World::flushFlyerInstances)
    tracer_.renderSample(ctx, cam.gpu(tracer_.width(), tracer_.height()), r);
    tracer_.demodulate(ctx);
    tracer_.remodulatePassthrough(ctx);
    ctx->submit(true);

    const std::vector<uint8_t> aRaw =
        ctx->readTextureSubresource(tracer_.color().get(), 0);
    const std::vector<uint8_t> bRaw =
        ctx->readTextureSubresource(tracer_.remodulated().get(), 0);
    const std::vector<uint8_t> alRaw =
        ctx->readTextureSubresource(tracer_.demodAlbedo().get(), 0);
    const float *A = reinterpret_cast<const float *>(aRaw.data());
    const float *B = reinterpret_cast<const float *>(bRaw.data());

    const size_t n = size_t(opt_.r.width) * size_t(opt_.r.height);
    double sumAbs = 0.0, sumRef = 0.0, worst = 0.0;
    size_t worstAt = 0, floored = 0, compared = 0;
    // The albedo texture is RGBA16F, so it is read back as halves and the
    // epsilon test has to be made against the value the SHADER saw.
    const uint16_t *AL = reinterpret_cast<const uint16_t *>(alRaw.data());
    auto half2float = [](uint16_t h) -> float {
        const uint32_t sign = uint32_t(h >> 15) << 31;
        uint32_t exp = (h >> 10) & 0x1F, man = h & 0x3FF;
        if (exp == 0) {
            if (man == 0) { const uint32_t b = sign; float f; std::memcpy(&f, &b, 4); return f; }
            exp = 1;
            while (!(man & 0x400)) { man <<= 1; --exp; }
            man &= 0x3FF;
        } else if (exp == 31) {
            const uint32_t b = sign | 0x7F800000u | (man << 13);
            float f; std::memcpy(&f, &b, 4); return f;
        }
        const uint32_t b = sign | ((exp + 112) << 23) | (man << 13);
        float f; std::memcpy(&f, &b, 4); return f;
    };

    for (size_t i = 0; i < n; ++i) {
        const float amin = minf(minf(half2float(AL[i * 4 + 0]), half2float(AL[i * 4 + 1])),
                                half2float(AL[i * 4 + 2]));
        if (amin < 2e-3f) { ++floored; continue; }
        ++compared;
        for (int c = 0; c < 3; ++c) {
            const double a = A[i * 4 + c], b = B[i * 4 + c];
            const double d = fabs(a - b);
            sumAbs += d;
            sumRef += fabs(a);
            const double rel = d / (fabs(a) + 1e-4);
            if (rel > worst) { worst = rel; worstAt = i; }
        }
    }

    const double meanRel = sumRef > 0.0 ? sumAbs / sumRef : 0.0;
    std::printf("  compared %zu of %zu px (%zu under the albedo floor)\n", compared, n,
                floored);
    std::printf("  mean rel %.6f %%   worst %.4f %% at px (%zu, %zu)\n", meanRel * 100.0,
                worst * 100.0, worstAt % size_t(opt_.r.width),
                worstAt / size_t(opt_.r.width));
    // Half precision on the split channels is the floor on what this can
    // reach: a 10-bit mantissa is about 0.1 % per channel, and the identity
    // sums three of them.
    const bool pass = meanRel < 0.005 && worst < 0.05;
    std::printf("  %s\n", pass ? "PASS -- the split is lossless"
                                : "FAIL -- demodulation is not inverting");
}

// -- --cam-path FILE: A SCRIPTED CAMERA (2026-10-11, user: "create me a 1 minute
// game trailer"). One key a line, '#' starts a comment:
//     t  x  z  y  yaw  pitch
// t in seconds of VIDEO -- the recorder's own clock, so a slow frame cannot
// stretch a move -- x/z in WORLD metres (the DEM centred on 0, not local), y an
// elevation ASL ("2050") or metres over the ground under that key ("g12", read
// from the DEM tiles so a far key needs nothing streamed). A Hermite spline
// through the keys, one-sided tangents at the ends, so a two-key shot is a
// straight line at constant speed. The BODY is flown along it, so the ground
// streams round the camera as it would round a player. Held at the first key
// until the take starts and at the last once it has ended. Cinema is switched
// on with it: no hand, no crosshair.
//
// A line reading `cut` (2026-11-15, the website's cinematic takes) ends a SHOT: the spline never runs across it (each
// shot's tangents are its own, so a two-key shot stays a straight constant-speed line), and in the time between one
// shot's last key and the next shot's first the camera WAITS at the next shot's first key -- the ground and the
// trees stream in and the denoiser settles there, and that stretch is trimmed out of the take afterwards.
//
// AN OPTIONAL 7TH COLUMN, THE HOUR (2026-12-13, user: "a cinematic shot of a full day ... in one minute and 30 second
// clip ... the beginning of the clip to capture the sunrise"): the time of day at that key, in hours, unwrapped (5.0
// .. 28.8 runs through midnight into the next morning). With it the path OWNS THE CLOCK: the hour is read linearly
// between keys, and the cycle speed is set to that stretch's rate, so the clouds (dt x cycleSpeed) cross the sky as
// fast as the sun does. Held at the first key's hour through the warm-up, so the take starts on the hour it says.
void ForestApp::tickCamPath() {
    if (opt_.camPath.empty() || !clip_.ok) return;
    struct Key { double t, x, z, y, yaw, pitch; bool agl; int seg; double hour; };
    static std::vector<Key> keys;
    static bool loaded = false;
    if (!loaded) {
        loaded = true;
        if (FILE *f = std::fopen(opt_.camPath.c_str(), "r")) {
            char line[256];
            int seg = 0;
            while (std::fgets(line, sizeof line, f)) {
                if (char *h = std::strchr(line, '#')) *h = 0;
                if (std::strncmp(line, "cut", 3) == 0) { ++seg; continue; }
                Key k{};
                k.hour = -1.0;
                char ys[32] = {};
                if (std::sscanf(line, "%lf %lf %lf %31s %lf %lf %lf", &k.t, &k.x, &k.z, ys, &k.yaw, &k.pitch, &k.hour) < 6) continue;
                k.agl = ys[0] == 'g';
                k.y = std::atof(ys + (k.agl ? 1 : 0));
                k.seg = seg;
                keys.push_back(k);
            }
            std::fclose(f);
        }
        DemTiles *tiles = clip_.demTilesForMesh();
        for (size_t i = 0; i < keys.size(); ++i) {
            Key &k = keys[i];
            k.y = k.agl ? double(tiles->heightM(k.x, k.z)) + k.y : k.y - double(tiles->datum);
            if (i) {   // the short way round
                while (k.yaw - keys[i - 1].yaw > 180.0) k.yaw -= 360.0;
                while (k.yaw - keys[i - 1].yaw < -180.0) k.yaw += 360.0;
            }
        }
        std::printf("v2: cam-path %s -- %zu keys, %.1f s\n", opt_.camPath.c_str(), keys.size(),
                    keys.empty() ? 0.0 : keys.back().t);
        std::fflush(stdout);
        if (!cinema_ && !keys.empty()) toggleCinema();
    }
    if (keys.empty()) return;
    const size_t n = keys.size();
    double t = recorder_.recording() ? recorder_.elapsed() : (recStarted_ ? keys.back().t : keys.front().t);
    // (V2_CAMPATH_SIM=<s>, a TEST: the path flown on the game's own clock from <s> seconds in, with no take -- a jet's
    //  speed over the wood for a headless still, 2026-11-22: the tree LODs' bare squares)
    if (const char *e = std::getenv("V2_CAMPATH_SIM")) t = simMs_ * 0.001 - std::atof(e);
    t = std::clamp(t, keys.front().t, keys.back().t);
    size_t i = 0;
    while (i + 2 < n && t > keys[i + 1].t) ++i;
    size_t j = std::min(i + 1, n - 1);
    if (keys[i].seg != keys[j].seg) i = j;   // between two shots: wait at the next one's first key
    const double h = keys[j].t - keys[i].t, u = h > 0.0 ? (t - keys[i].t) / h : 0.0;
    auto tangent = [&](size_t k, double Key::*m) {
        size_t lo = k ? k - 1 : k, hi = std::min(k + 1, n - 1);
        if (keys[lo].seg != keys[k].seg) lo = k;   // (a shot's tangents never see the shot next to it)
        if (keys[hi].seg != keys[k].seg) hi = k;
        const double dt = keys[hi].t - keys[lo].t;
        return dt > 0.0 ? (keys[hi].*m - keys[lo].*m) / dt : 0.0;
    };
    auto at = [&](double Key::*m) {
        const double u2 = u * u, u3 = u2 * u;
        return (2 * u3 - 3 * u2 + 1) * keys[i].*m + (u3 - 2 * u2 + u) * h * tangent(i, m) +
               (-2 * u3 + 3 * u2) * keys[j].*m + (u3 - u2) * h * tangent(j, m);
    };
    Vec3 eye(float(at(&Key::x) - clip_.originX), float(at(&Key::y)), float(at(&Key::z) - clip_.originZ));
    eye.y = std::max(eye.y, clip_.topAt(eye.x, eye.z) + 0.5f);   // never inside the ground
    player_.fly = true;
    player_.pos = eye - (player_.eyePosition() - player_.pos);
    pos_ = eye;
    yaw_ = float(std::fmod(at(&Key::yaw) + 720.0, 360.0));
    pitch_ = clampf(float(at(&Key::pitch)), -89.0f, 89.0f);
    if (keys[i].hour >= 0.0 && keys[j].hour >= 0.0) {   // the 7th column: the path owns the clock
        const double hr = keys[i].hour + (keys[j].hour - keys[i].hour) * std::clamp(u, 0.0, 1.0);
        const double day = hr / 24.0;
        clock_.paused = false;
        clock_.tday = float(day - std::floor(day));
        clock_.cycleSpeed = h > 0.0 ? float((keys[j].hour - keys[i].hour) / h * double(DAY_SECONDS) / 24.0) : 0.0f;
        // before the take, the hour held: no speed, so the warm-up's frames cannot run the clock on
        if (!recorder_.recording()) clock_.cycleSpeed = 0.0f;
    }
}

}  // namespace v2
