// ---------------------------------------------------------------------------
// app_window.cpp -- the BODIES of the ForestApp methods declared in platform/app_window.inl.
//
// The class is still declared in platform/app.h with platform/app_window.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "world/world_campflame.h"   // campFlameStop at shutdown
#include "platform/app_unit.h"
#include "world/world_wind.h"
#include "platform/args.h"   // settingsFile

namespace v2 {

std::string ForestApp::windowStateFile() const {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return std::string();
    // THE SEPARATOR NEEDS A DOUBLED BACKSLASH, and for a long time it did
    // not have one. A single backslash followed by a v is the VERTICAL TAB
    // escape, 0x0B -- so this built a path with a control character where
    // the separator should be, and fopen refused it every time. Silently,
    // because neither the save nor the load has anywhere to report to.
    //
    // The effect was that window placement NEVER PERSISTED. Every launch
    // failed to read a file that had never been written, fell through to
    // the centred default, and looked like it was working -- because
    // centring a window is a reasonable-looking answer.
    return std::string(base) + "\\voxelbit-window.txt";
}

auto ForestApp::frameMargin(HWND hwnd) -> FrameMargin {
    FrameMargin m;
    RECT wr{}, fr{};
    if (!::GetWindowRect(hwnd, &wr)) return m;
    if (::DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &fr, sizeof(fr)) != S_OK)
        return m;
    m.l = fr.left - wr.left;
    m.t = fr.top - wr.top;
    m.r = wr.right - fr.right;
    m.b = wr.bottom - fr.bottom;
    return m;
}

auto ForestApp::fitToWorkArea(RECT want, const RECT &work) -> RECT {
    const long ww = work.right - work.left, wh = work.bottom - work.top;
    const long w = want.right - want.left, h = want.bottom - want.top;
    if (w > ww || h > wh) return work;
    long dx = 0, dy = 0;
    if (want.left < work.left) dx = work.left - want.left;
    if (want.right + dx > work.right) dx = work.right - want.right;
    if (want.top < work.top) dy = work.top - want.top;
    if (want.bottom + dy > work.bottom) dy = work.bottom - want.bottom;
    return RECT{want.left + dx, want.top + dy, want.right + dx, want.bottom + dy};
}

// -- DOCKED IN THE VOXELBIT WINDOW -------------------------------------------
// (user 2026-12-18, the voxelbit window -- .bat files\browser.bat -- running
// earth.bat in its Home panel: "your also adding the top game bar which is
// wrong remove it" ... "the game should launch within the launcher panel
// itself" -> "Yes, change the engine")
//
// VOXELBIT_EMBED=1 is set by the voxelbit window when its PLAY starts
// earth.bat, and by nothing else: an ordinary launch is untouched.
//
// THE TITLE BAR CANNOT BE CUT OFF FROM OUTSIDE. The window tried: a window
// region round the client area. Windows took it (GetWindowRgnBox said so) and
// the caption stayed on screen anyway -- the swap chain's presentation does
// not go through it. So the window has no caption of its own here: WS_POPUP,
// no frame, exactly as applyFullscreen makes it.
//
// ...AND ONLY THE VOXELBIT WINDOW PLACES IT. Stripping the caption by style
// is what sent the first try round in circles (2026-12-18, "check the game
// panel, its glitching out"): GLFW still believes the window is decorated,
// so every WM_SIZE Falcor answers with glfwSetWindowSize grows the window by
// a caption, round and round. The same hook applyFullscreen uses (fsWndProc)
// refuses every move and size that comes from THIS thread -- GLFW's resize,
// restoreWindowPlacement, the loading screen's maximise -- and lets through
// the ones SENT from another thread, which here is only the voxelbit window
// laying the game on its panel. GLFW never gets as far as being wrong.
//
// Not saved either (saveWindowPlacement): the panel is not where the game
// lives when it is started the ordinary way.
static bool dockedRun() {
    static const bool on = [] {
        const char *e = std::getenv("VOXELBIT_EMBED");
        return e && *e && *e != '0';
    }();
    return on;
}

void ForestApp::restoreWindowPlacement() {
    // NO WINDOW, NO WINDOW WORK. --out renders offline and there is no
    // window to ask; without this the null deref took the whole flag out.
    if (!getWindow()) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (!hwnd) return;
    // DOCKED: the voxelbit window says where (see DOCKED IN THE VOXELBIT WINDOW) -- the frame off, the hook on, nothing moved
    if (dockedRun()) {
        FsHook &k = fsHook();
        if (!k.prev) k.prev = (WNDPROC)::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)&fsWndProc);
        if (!k.prev) return;
        const LONG_PTR st = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        const LONG_PTR want = (st & ~LONG_PTR(WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)) | LONG_PTR(WS_POPUP);
        if (want != st) {
            ::SetWindowLongPtrW(hwnd, GWL_STYLE, want);
            ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            std::printf("docked: in the voxelbit window -- no title bar, placed by it alone\n");
        }
        return;
    }

    RECT want{};
    bool have = false;
    const std::string path = windowStateFile();
    if (!path.empty()) {
        if (FILE *f = std::fopen(path.c_str(), "rb")) {
            // VERSIONED, because the numbers used to mean the window rect
            // and now mean the visible frame. Reading an old file as a new
            // one would reintroduce the very offset this fixes, so anything
            // without the marker is ignored and the window is centred once.
            int ver = 0;
            long l = 0, t = 0, w = 0, h = 0;
            if (std::fscanf(f, "v%d %ld %ld %ld %ld", &ver, &l, &t, &w, &h) == 5 && ver == 2 &&
                w > 120 && h > 120) {
                want = RECT{l, t, l + w, t + h};
                have = ::MonitorFromRect(&want, MONITOR_DEFAULTTONULL) != nullptr;
            }
            std::fclose(f);
        }
    }

    if (!have) {
        RECT cur{};
        // (a HIDDEN window -- the game's, until its first frame -- has no visible frame to ask: its plain
        //  rect then, or it was never centred and Windows' default spot, the screen's left, stood; user
        //  2026-10-12: "you keep opening my game to the left side")
        if (!visibleFrame(hwnd, &cur) && !::GetWindowRect(hwnd, &cur)) return;
        const long w = cur.right - cur.left, h = cur.bottom - cur.top;
        const long sw = ::GetSystemMetrics(SM_CXSCREEN), sh = ::GetSystemMetrics(SM_CYSCREEN);
        want = RECT{(sw - w) / 2, (sh - h) / 2, 0, 0};
        want.right = want.left + w;
        want.bottom = want.top + h;

        // TEN PIXELS ABOVE DEAD CENTRE.
        //
        // ONLY ON THE CENTRED DEFAULT, and that restriction is the whole
        // of the design. This function runs on EVERY launch and
        // saveWindowPlacement writes the result back on every shutdown, so
        // a nudge applied to the restored rect would be saved, restored,
        // and nudged again -- the window would walk ten pixels up the
        // screen per run until it went off the top. Applied here it moves
        // a window that has no remembered position, once, and the moment
        // the window is moved by hand that placement is what comes back.
        want.top -= kLaunchNudgeUpPx;
        want.bottom -= kLaunchNudgeUpPx;
    }

    // -- FIT THE SCREEN IT IS ON ---------------------------------------
    //
    // (user 2026-09-24, a friend's laptop: "the window of the game is too
    // big when it appears" -- "make the game recognize the size of the
    // screen the player is using and autoadjust".) The default size is
    // defaults::kWidth x kHeight, 3820 x 1990, picked on a 7680 x 2160
    // monitor; on a 1080p laptop that is bigger than the screen. A saved
    // placement from a bigger monitor has the same problem.
    {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (::GetMonitorInfoA(::MonitorFromRect(&want, MONITOR_DEFAULTTOPRIMARY), &mi))
            want = fitToWorkArea(want, mi.rcWork);
    }

    const FrameMargin m = frameMargin(hwnd);
    ::SetWindowPos(hwnd, nullptr, want.left - m.l, want.top - m.t,
                   (want.right - want.left) + m.l + m.r,
                   (want.bottom - want.top) + m.t + m.b, SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK ForestApp::fsWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    FsHook &k = fsHook();
    // DOCKED (see DOCKED IN THE VOXELBIT WINDOW): a move or size of our own thread's is dropped; one sent from another
    // thread -- the voxelbit window's -- goes through.
    // ...AND NOT ONE MADE WHILE ANSWERING A SIZE (user 2026-12-18: "check the current screen, its glitching out"): GLFW's
    // glfwSetWindowSize runs INSIDE the WM_SIZE the voxelbit window's move brought, and InSendMessage still says "sent from
    // another thread" there -- so it went through, and the window grew a caption a round, 2445 x 1451 to 3189 x 3435, every
    // second. A move or size that starts while WM_WINDOWPOSCHANGED / WM_SIZE are being answered is ours, whoever asked first.
    if (dockedRun()) {
        static int answering = 0;
        if (msg == WM_WINDOWPOSCHANGING) {
            if (!::InSendMessage() || answering > 0) {
                WINDOWPOS *p = (WINDOWPOS *)lp;
                p->flags |= SWP_NOMOVE | SWP_NOSIZE;
            }
            return ::CallWindowProcW(k.prev, h, msg, wp, lp);
        }
        if (msg == WM_WINDOWPOSCHANGED || msg == WM_SIZE) {
            ++answering;
            const LRESULT r = ::CallWindowProcW(k.prev, h, msg, wp, lp);
            --answering;
            return r;
        }
    }
    // NOT WHILE MINIMISED. --background lives its whole life iconic and
    // alt-tab does the same by hand; forcing the rect there would leave a
    // window that refuses to minimise.
    if (k.on && msg == WM_WINDOWPOSCHANGING && !::IsIconic(h)) {
        WINDOWPOS *p = (WINDOWPOS *)lp;
        // A pure z-order message moves and sizes nothing, so it has nothing
        // to correct.
        if (!((p->flags & SWP_NOSIZE) && (p->flags & SWP_NOMOVE))) {
            p->x = k.rect.left;
            p->y = k.rect.top;
            p->cx = k.rect.right - k.rect.left;
            p->cy = k.rect.bottom - k.rect.top;
            p->flags &= ~(SWP_NOSIZE | SWP_NOMOVE);
        }
    }
    return ::CallWindowProcW(k.prev, h, msg, wp, lp);
}

void ForestApp::applyFullscreen(bool on) {
    if (!getWindow()) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (!hwnd) return;
    if (dockedRun()) return;   // (the panel is its size -- see DOCKED IN THE VOXELBIT WINDOW)
    if (on == fsOn_) return;
    FsHook &k = fsHook();

    if (on) {
        // WHAT TO COME BACK TO, and the style with it.
        if (!::GetWindowRect(hwnd, &fsWas_)) return;
        fsStyle_ = ::GetWindowLongPtrW(hwnd, GWL_STYLE);

        HMONITOR mon = ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (!mon || !::GetMonitorInfoW(mon, &mi)) return;

        // HOOKED ONCE AND LEFT HOOKED. It is a pass-through whenever `on`
        // is false, and swapping a window procedure back and forth is the
        // one part of this that could race a message already in flight.
        if (!k.prev)
            k.prev = (WNDPROC)::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)&fsWndProc);
        if (!k.prev) return;

        // rcMonitor IS THE WHOLE SCREEN; rcWork is the screen minus the
        // taskbar, and the ask says whole screen.
        k.rect = mi.rcMonitor;
        // ARMED BEFORE THE MOVE, so the hook rewrites our own SetWindowPos
        // as well -- to the same rectangle, which costs nothing and leaves
        // one place that decides where a fullscreen window goes.
        k.on = true;
        // WS_POPUP, AND WS_VISIBLE KEPT. Clearing WS_VISIBLE would hide the
        // window; the caption, the border and the resize grip all go, which
        // is what lets the client area reach the glass.
        ::SetWindowLongPtrW(hwnd, GWL_STYLE,
                            (fsStyle_ & ~(WS_CAPTION | WS_THICKFRAME)) | WS_POPUP);
        // SWP_FRAMECHANGED, or the style change is not applied until
        // something else moves the window -- which, since this is the thing
        // moving it, is never.
        ::SetWindowPos(hwnd, nullptr, k.rect.left, k.rect.top, k.rect.right - k.rect.left,
                       k.rect.bottom - k.rect.top,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        fsOn_ = true;
    } else {
        // DISARMED FIRST, or the hook rewrites the restore straight back to
        // the monitor and nothing happens.
        k.on = false;
        // -- ...BUT NOT THE VISIBILITY IT HAD THEN (user 2026-10-01: "when I
        //    went from full screen mode to windowed mode, my screen turned
        //    black ... the sound was still playing") ---------------------
        // The installed game goes fullscreen on its FIRST frame (see
        // app_frame.inl), while the window is still hidden behind the
        // loading screen -- so fsStyle_ was a style WITHOUT WS_VISIBLE, and
        // writing it back made the window invisible: the game ran on (the
        // sound is its own thread) and nothing was drawn. The visibility is
        // the window's NOW; only the frame bits come from what it was.
        const LONG_PTR now = ::GetWindowLongPtrW(hwnd, GWL_STYLE);
        ::SetWindowLongPtrW(hwnd, GWL_STYLE, (fsStyle_ & ~LONG_PTR(WS_VISIBLE)) | (now & LONG_PTR(WS_VISIBLE)));
        ::SetWindowPos(hwnd, nullptr, fsWas_.left, fsWas_.top, fsWas_.right - fsWas_.left,
                       fsWas_.bottom - fsWas_.top,
                       SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                           ((now & LONG_PTR(WS_VISIBLE)) ? SWP_SHOWWINDOW : 0u));
        fsOn_ = false;
    }
}

void ForestApp::saveWindowPlacement() {
    const std::string path = windowStateFile();
    if (path.empty()) return;
    if (!getWindow()) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (!hwnd) return;
    // A minimised or maximised window reports a position that is not the
    // one to come back to -- --background runs minimised for its whole
    // life, and saving that would move the window to the corner of the
    // world on the next ordinary launch.
    // ...AND NEITHER IS A FULLSCREEN ONE. It is the whole monitor, which
    // is not a window position to come back to -- and Options::fullscreen
    // is not persisted, so the next launch would open windowed at the size
    // of the screen with no frame to grab. Same rule, one more case.
    if (::IsIconic(hwnd) || ::IsZoomed(hwnd) || fsOn_ || dockedRun()) return;   // (docked: the panel, not a place to come back to)
    // ...NOR A WINDOW NOBODY CAN SEE (2026-10-12, user: "you keep opening my game to the left side"): since
    // FALCOR_WINDOW_NO_SHOW a background run's window is never shown -- not iconic either -- so the
    // autobuild's shader warm-ups wrote their invisible window's default spot, the screen's left, over the
    // player's placement on every exit. A hidden window (and the game's own, before its first frame) is
    // not a place to come back to.
    if (opt_.background || !opt_.shotPath.empty() || !opt_.shotUi.empty() || !::IsWindowVisible(hwnd)) return;
    RECT fr{};
    if (!visibleFrame(hwnd, &fr)) return;
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "v2 %ld %ld %ld %ld\n", fr.left, fr.top, fr.right - fr.left,
                     fr.bottom - fr.top);
        std::fclose(f);
    }
}

void ForestApp::applyNewWater(bool repaint) {
    const bool on = opt_.newWater;
    // the water's terms: the ones the game started with (--water-flags), and with the new water the REFLECTION on and the
    // small RIPPLE normal and the CAUSTICS off (user 2026-11-28: "make reflection on by default", "remove the small
    // ripples", "remove the caustic off by default") -- [L]'s rows below the switch still move each one after
    // ...ONE FIXED SET, not the start's terms bent (user 2026-11-28: "make sure they are exactly the same"): 0x23D = the sun
    // sparkle, reflection, absorption, in-scatter, sunlight to the bed, sun glare -- whatever --water-flags the launcher gave
    constexpr uint32_t kNewWaterFlags = 0x23Du;
    const uint32_t wf = on ? kNewWaterFlags : opt_.waterFlags;
    for (int b = 0; b < 12; ++b) waterTerm_[b] = (wf >> b) & 1u;
    tracer_.waterFlags = wf;
    // its waves: our FFT sea, not WaveWorks (water.bat's) -- off, the launcher's own (--water)
    setWaterMode(on ? 1 : opt_.waterMode >= 0 ? opt_.waterMode : (opt_.smoothWater ? 1 : 0));
    const char *pk = std::getenv("V2_WATER_PEAK_MIN"), *sh = std::getenv("V2_WATER_SHORTEST");   // (off: the env's, else the defaults)
    ocean_.setPeakMin(on ? kNewWaterPeakMinM : pk ? float(std::atof(pk)) : 2.0f);
    ocean_.setShortest(on ? kNewWaterShortestM : sh ? float(std::atof(sh)) : 0.2f);
    tracer_.waterGlacial = on ? 1.0f : 0.0f;   // ...its colour: North Cascades' glacial jade-cyan on that sea too
    ClipGround::setPondTerraces(on, repaint);   // the beds in organic layers, cascading down
    // the ripples you and the fish make: the sim made the first time it is wanted
    if (on && !ripple_.available()) {
        const bool ok = ripple_.init(getDevice());
        std::printf("  ripples  %s%s (the new water)\n", ok ? "" : "unavailable: ", ripple_.status().c_str());
    }
}

// (platform/args.cpp -- the file as this run last read or wrote it; see gSettingsSeen there)
const char *settingsSeen();
void settingsSeenSet(const std::string &text);

void ForestApp::saveSettings() {
    if (opt_.background || opt_.settingsSkipped) return;   // a run that never read the file never writes it
    const std::string path = settingsFile();
    if (path.empty()) return;
    // (this run's rows go to a side file first, then are merged with the file's own -- see the end)
    const std::string mine = path + ".mine";
    // THE LIVE VALUES, which is not always opt_: the field of view and the
    // coordinate readout are members of their own once the game has loaded.
    if (FILE *f = std::fopen(mine.c_str(), "wb")) {
        // (no "dlss" or "fg" since 2026-10-07 -- they left the menu; see loadSettings)
        std::fprintf(f, "sensitivity %.4f\nfov %.2f\nfullscreen %d\ncompass %d\ncrosshair %d\n"
                        "coords %d\nvolume %.3f\nambience %.3f\nsfx %.3f\n"
                        "footsteps %.3f\nfps %d\nextrainfo %d\n",
                     opt_.sensitivity, fov_, opt_.fullscreen ? 1 : 0, opt_.compass ? 1 : 0,
                     opt_.crosshair ? 1 : 0, showCoords_ ? 1 : 0, opt_.volume, opt_.ambience, opt_.sfx,
                     opt_.footsteps,
                     opt_.showFps ? 1 : 0, opt_.extraInfo ? 1 : 0);
        // (a players' build runs with every layer on and writes back the file's own -- see Options::worldFile)
        const Options::WorldFile wf = opt_.playerSaves ? opt_.worldFile
                                                       : Options::WorldFile{opt_.showTrees, opt_.showShrubs, opt_.showBoulders,
                                                                            opt_.showFlowers, opt_.showGrass, opt_.showWater, opt_.lifeOn,
                                                                            opt_.showMushrooms, opt_.swayOn};
        std::fprintf(f, "wind %d\nlife %d\n", wf.wind ? 1 : 0, wf.life ? 1 : 0);   // [L]'s wind and life boxes
        std::fprintf(f, "world_trees %d\nworld_shrubs %d\nworld_boulders %d\nworld_flowers %d\nworld_grass %d\nworld_water %d\n",
                     wf.trees ? 1 : 0, wf.shrubs ? 1 : 0, wf.boulders ? 1 : 0, wf.flowers ? 1 : 0,
                     wf.grass ? 1 : 0, wf.water ? 1 : 0);   // ...and the WORLD box
        std::fprintf(f, "world_fungi %d\n", wf.mushrooms ? 1 : 0);   // (see Options::showMushrooms)
        // [L]'s SHADOWS box (2026-11-22)
        std::fprintf(f, "long_shadows %d\nlong_shadow_x %.2f\ngrass_shadow_m %.2f\ngrass_shadow_rings %d\n", opt_.longShadows ? 1 : 0,
                     opt_.longShadowX, opt_.grassShadeM, opt_.grassShadeRings);
        std::fprintf(f, "tree_distance %d\n", opt_.treeDist);   // [L] -> world: the trees' detail distance (0 auto)
        // [L] -> water: the new water (water.bat forces it on -- V2_NEW_WATER -- and writes the file's own value back)
        std::fprintf(f, "new_water %d\n", (std::getenv("V2_NEW_WATER") ? opt_.newWaterFile : opt_.newWater) ? 1 : 0);
        std::fprintf(f, "sun_size %.3f\nlamp_shadows %d\nfar_tree_shadows %d\nbody_shadow %d\nslope_smooth %d\nshadow_rays %d\nsky_rays %d\n",
                     opt_.sunSizeDeg, opt_.lampShadows ? 1 : 0, opt_.farTreeShadows ? 1 : 0, opt_.bodyShadow ? 1 : 0,
                     opt_.slopeSmooth ? 1 : 0, opt_.r.shadowRays, opt_.r.skyRays);
        // only a mode the player chose -- otherwise the per-card default stays the default
        if (opt_.dlssQualityPicked) std::fprintf(f, "dlss_mode %d\n", int(opt_.dlssQuality));
        if (opt_.frameGenPicked) std::fprintf(f, "frame_gen %d\n", int(opt_.frameGen));   // (likewise -- see Options)
        // THE MINIMAP SWITCH (2026-11-20: "make sure ... the game remembers the settings"): read back by drawMinimap
        // (ui/app_hud.cpp gMinimapRead) -- a member of the game's, not an Option
        std::fprintf(f, "minimap %d\n", minimapOn_ ? 1 : 0);
        // FREEZE TIME, ITS HOUR, AND THE SNOW (user 2026-12-01: "on earth.bat I need you to remember the settings ... you are not
        // saving the freeze time setting"): the settings panel's three rows that were never written -- read back once the
        // world is up (ui/app_hud.cpp, beside the minimap's). The hour only counts while time is frozen: a running clock
        // starts where a launch starts it, as before
        std::fprintf(f, "freeze_time %d\ntime_of_day %.5f\nsnow %d\n", clock_.paused ? 1 : 0, double(clock_.tday), snowOn_ ? 1 : 0);
        // THE PLAYER'S KEYS, only the ones moved off their default -- see keybinds.h
        for (int a = 0; a < kBindActs; ++a)
            if (opt_.binds[a]) std::fprintf(f, "bind_%s %u\n", bindSaveName(a), unsigned(opt_.binds[a]));
        std::fclose(f);
    } else {
        return;
    }
    // -- ONLY THE ROWS THIS RUN CHANGED (user 2026-12-08: "the footsteps slider keeps resetting, prevent settings from
    //    resetting" / "it should remember the players settings"). Every launcher shares this one file, and each used to write
    //    ALL its rows on the way out -- so a second window (physics.bat beside earth.bat) closed last put back its launch-time
    //    copy of a slider moved in the first. A row whose value is still what this run read (or last wrote) takes the
    //    file's current value instead; a row this run moved is written as it is. No copy seen yet (a run blinked in after
    //    its launch read): everything written as before.
    const auto slurp = [](const std::string &p) {
        std::string s;
        if (FILE *g = std::fopen(p.c_str(), "rb")) {
            char buf[4096];
            for (size_t got; (got = std::fread(buf, 1, sizeof buf, g)) > 0;) s.append(buf, got);
            std::fclose(g);
        }
        return s;
    };
    // (the rows in order, "key" -> "value"; a key may be missing)
    const auto rows = [](const std::string &text) {
        std::vector<std::pair<std::string, std::string>> out;
        size_t at = 0;
        while (at < text.size()) {
            size_t end = text.find('\n', at);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(at, end - at);
            at = end + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            const size_t sp = line.find(' ');
            if (line.empty() || sp == std::string::npos) continue;
            out.emplace_back(line.substr(0, sp), line.substr(sp + 1));
        }
        return out;
    };
    const auto find = [](const std::vector<std::pair<std::string, std::string>> &r, const std::string &k) -> const std::string * {
        for (const auto &kv : r)
            if (kv.first == k) return &kv.second;
        return nullptr;
    };
    const std::string ourText = slurp(mine), diskText = slurp(path), seenText = settingsSeen();
    std::string outText = ourText;
    int kept = 0;
    if (!seenText.empty() && !diskText.empty() && diskText != seenText) {
        const auto ours = rows(ourText), disk = rows(diskText), seen = rows(seenText);
        outText.clear();
        const auto put = [&](const std::string &k, const std::string &v) { outText += k + " " + v + "\n"; };
        for (const auto &kv : ours) {
            const std::string *s = find(seen, kv.first), *d = find(disk, kv.first);
            if (s && *s == kv.second && d) {   // untouched here: the file's own (another window's) value
                if (*d != kv.second) ++kept;
                put(kv.first, *d);
            } else if (s && *s == kv.second && !d) {
                ++kept;   // untouched here and taken out there (a key put back to its default): left out
            } else {
                put(kv.first, kv.second);   // moved here: ours
            }
        }
        // ...and a row only the file has: kept, unless this run had it and dropped it
        for (const auto &kv : disk)
            if (!find(ours, kv.first)) {
                if (find(seen, kv.first)) continue;
                put(kv.first, kv.second), ++kept;
            }
    }
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(outText.data(), 1, outText.size(), f);
        std::fclose(f);
        settingsSeenSet(outText);
    }
    std::remove(mine.c_str());
    if (kept > 0) std::printf("v2: settings saved -- %d row(s) another window changed kept as they are\n", kept);
}

// THE ESC PANEL'S RESTART, asked (ui/app_gui.cpp ForestApp::beginRestart): onShutdown relaunches the players' build
extern bool gRestartAsked;

void ForestApp::onShutdown() {
    const auto t0 = std::chrono::steady_clock::now();
    v2::onlineBye();   // off the website's players online at once (license.h)
    shutdownWeb();     // the web panel's browser closed and Chromium down (ui/app_web.cpp)
    saveLastPos();   // where you were, for the next launch -- see resumeLastPos
    saveVoxMem();    // ...and the voxel memory -- see ForestApp::saveVoxMem
    saveInventory(); // ...and the kit, and the world as you leave it -- see ForestApp::saveWorld
    saveWorld();
    {
        std::string vm;
        for (int k = 0; k < kVoxKinds; ++k)
            if (world_.voxMem(k)) vm += std::string(" ") + voxKindName(k) + " " + std::to_string(world_.voxMem(k));
        std::printf("v2: voxel memory%s\n", vm.empty() ? " empty" : vm.c_str());
    }
    std::printf("v2: tripool %s\n", world_.triPoolReport().c_str());   // its high-water mark, every run
    // THE WORKER OUTLIVES NOTHING. It holds `this` and writes into a member
    // grid, so letting the process tear down around a running one is a use
    // after free with a thread attached to it.

    // A take still finalising owns a thread and a sink writer. Abandoning
    // it drops the file rather than waiting on an encoder while the device
    // is being torn down underneath it.
    recorder_.abandon();
    // the live stream ends with the game (its ffmpeg too -- and the job object would end it even if this were missed)
    streamer_.stop();
    // Its voice is made from audio_'s engine, which closes below, and an
    // export in flight owns a sink writer -- cancelled, not finished.
    videoEdit_.shutdown();
    // THE TRAINED NETWORK, IF ANYONE ASKED FOR IT. Written here rather
    // than on a timer because a run is the unit of training: whatever the
    // cache learnt walking around is what gets kept.
    if (!opt_.nrcSave.empty() && nrc_.available()) {
        if (nrc_.saveWeights(opt_.nrcSave))
            std::printf("v2: wrote %s (%u batches trained)\n",
                        opt_.nrcSave.c_str(), nrc_.batches());
        else
            std::printf("v2: could not write %s\n", opt_.nrcSave.c_str());
        std::fflush(stdout);
    }
    // Before the window goes: an audio device held open past it is the
    // one kind of leak you can hear. ORDERED -- every source voice is made
    // from the engine and must be destroyed before it, so the two voices
    // go first and the device last.
    ambience_.stop();
    desertBed_.stop();
    steps_.stop();
    reelIn_.stop();   // (the fishing reel's two loops -- 2026-10-25)
    reelOut_.stop();
    breathIdle_.stop();   // (the breathing's three loops -- 2026-11-28)
    breathWalk_.stop();
    breathRun_.stop();
    toolSfx_.close();
    lifeVoices_.close();
    scape_.close();
    feet_.close();
    audio_.close();
    saveWindowPlacement();
    saveSettings();
    windField().stop();   // its thread and its Vulkan device
    campFlameStop();      // ...and the campfires' flame's (world/world_campflame.h)

    // -- AND THEN LEAVE, RATHER THAN UNWIND -----------------------------
    //
    // (user 2026-09-20: "the game seems to freeze on the black screen when
    //  the user presses esc 3 times. it does eventually shuts down but it
    //  takes a minute.")
    //
    // EVERYTHING THAT OUTLIVES THE PROCESS HAS ALREADY BEEN WRITTEN by the
    // lines above: the take is abandoned, the NRC weights are saved, the
    // audio device is closed and the window placement is on disk. What is
    // left to destroy is GPU-side and process-local -- roughly 700 chunk
    // structures, kDebrisInstances bodies, a 420 MB triangle pool, ~690
    // material tables and a PhysX scene -- and every one of those releases
    // goes through Falcor's deferred-destruction fence. That is the minute.
    //
    // NONE OF IT SURVIVES THE PROCESS. Windows reclaims the address space,
    // the driver reclaims the device, and the file handles are already
    // flushed. Unwinding it politely buys nothing a player can see and
    // costs the whole of that wait.
    //
    // _Exit AND NOT exit(): no static destructors, which is the point --
    // those are what reach back into the device. stdout is flushed by hand
    // first, because _Exit does not.
    //
    // V2_SLOW_EXIT keeps the old path for anyone chasing a leak or a
    // validation-layer complaint, which is the one job the unwind is
    // actually good for.
    // -- ...AND IT HAS TO LEAVE WITH A ZERO -----------------------------
    //
    // (user 2026-09-20: "you're also not closing out the terminal when the
    //  game closes out.")
    //
    // std::_Exit(0) HERE EXITED WITH 0xC0000409 -- STATUS_STACK_BUFFER_
    // OVERRUN, the code __fastfail raises -- every single time, measured.
    // v2.bat holds the window open on a non-zero code on purpose ("only
    // hold the window open on failure"), so the quit that was made fast
    // started leaving a console sitting in the taskbar with "Press any key
    // to continue" in it. The same run with V2_SLOW_EXIT=1 exits 0.
    //
    // So the way out is timed and reported rather than guessed at: the
    // number below is what says whether a fast exit is still worth having.
    const auto now = std::chrono::steady_clock::now();
    const double teardownMs = std::chrono::duration<double, std::milli>(now - t0).count();
    // TWO NUMBERS, BECAUSE THEY HAVE DIFFERENT CAUSES. `waited` is
    // everything between the engine deciding to quit and this function
    // being reached -- Falcor's message loop noticing, the last frame
    // finishing, the window going -- and it is the black screen. `teardown`
    // is only what this function itself does.
    const double waitedMs =
        quitAt_.time_since_epoch().count() == 0
            ? 0.0
            : std::chrono::duration<double, std::milli>(now - quitAt_).count();
    std::printf("v2: shutdown -- %.0f ms waiting to be called, %.0f ms in here\n",
                waitedMs, teardownMs);
    std::fflush(stdout);
    std::fflush(stderr);
    // -- ANOTHER PLACE (switchPlace, user 2026-11-13): everything above is saved; the same exe again, the same arguments
    //    with --clip-dem swapped, the same folder, environment and log handles (earth.bat's log carries on) ---------------
    // -- ...OR THE SAME PLACE AGAIN (the ESC panel's RESTART -- user 2026-12-07: "it restarts the game and loads the person
    //    right back where he left off"): the players' build, the same command line untouched -- it resumes at the position
    //    saved above. (A developer build exits 75 instead: its launcher rebuilds and resumes -- ForestApp::quitExitCode)
#if !V2_LIVE
    const bool restartSelf = gRestartAsked;
#else
    const bool restartSelf = false;
#endif
    if (!relaunchDem_.empty() || restartSelf) {
        int n = 0;
        LPWSTR *av = ::CommandLineToArgvW(::GetCommandLineW(), &n);
        auto quote = [](const std::wstring &a) {
            if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
            std::wstring q = L"\"";
            for (wchar_t c : a) q += c == L'"' ? std::wstring(L"\\\"") : std::wstring(1, c);
            return q + L"\"";
        };
        const std::wstring dem = relaunchDem_.empty() ? std::wstring() : std::filesystem::path(relaunchDem_).wstring();
        std::wstring cmd;
        bool swapped = false;
        for (int k = 0; av && k < n; ++k) {
            std::wstring a = av[k];
            if (!dem.empty() && k > 0 && std::wstring(av[k - 1]) == L"--clip-dem") a = dem, swapped = true;
            if (!cmd.empty()) cmd += L' ';
            cmd += quote(a);
        }
        if (av) ::LocalFree(av);
        if (!swapped && !dem.empty()) cmd += L" --clip-dem " + quote(dem);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        // the new game waits for this one to have EXITED before it touches the GPU (main.cpp V2_WAIT_PID: two DLSS-G
        // swap chains at once crashed in Streamline's NGX dll, 11-23)
        ::SetEnvironmentVariableW(L"V2_WAIT_PID", std::to_wstring(::GetCurrentProcessId()).c_str());
        std::vector<wchar_t> buf(cmd.begin(), cmd.end());
        buf.push_back(0);
        const BOOL ok = ::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi);
        std::printf("v2: %s -- relaunch: %s\n", dem.empty() ? "restart" : relaunchDem_.c_str(), ok ? "started" : "FAILED");
        std::fflush(stdout);
        if (ok) ::CloseHandle(pi.hThread), ::CloseHandle(pi.hProcess);
    }
    if (!std::getenv("V2_SLOW_EXIT")) {
        // TerminateProcess RATHER THAN _Exit, and the code is stated: this
        // is the same "do not unwind" decision, asked of the OS directly
        // instead of through a CRT path that was demonstrably not giving us
        // the code we passed it.
#if V2_LIVE
        // ...75 when the player asked to restart where they are (Ctrl+F8): run.bat
        // rebuilds and starts the game again there -- see v2::liveRestart
        ::TerminateProcess(::GetCurrentProcess(), UINT(v2::gLiveExitCode));
#else
        ::TerminateProcess(::GetCurrentProcess(), 0);
#endif
    }
}

// NO AMBIENCE IN ui.bat (user 2026-11-20: "can you remove all the sounds from the ui.bat. not the ui sounds.. but the
// ambience sounds"): the beds and the soundscape's calls silent -- V2_NO_AMBIENCE=1 (ui.bat sets it), or ui.bat's own start
// (its "--cmd-at 60 ypanel", for the session that was already running when this went in). The UI's sounds, tools and
// steps are untouched
static bool noAmbience() {
    if (const char *e = std::getenv("V2_NO_AMBIENCE"); e && *e == '1') return true;
    const wchar_t *cl = ::GetCommandLineW();   // (W: the import the exe already has -- a live reload cannot add one)
    return cl && std::wcsstr(cl, L"--cmd-at 60 ypanel") != nullptr;
}

void ForestApp::applyVolumes() {
    const float m = clampf(opt_.volume, 0.0f, 1.0f);
    const float amb = noAmbience() ? 0.0f : opt_.ambience * vb::gAmbDuckF;   // (vb::duckAmbience: a loud moment's dip)
    ambience_.setMasterGain(amb * m);
    desertBed_.setMasterGain(kDesertBedGain * amb * m);
    scape_.setMasterGain(amb * m);
    scape_.setSfxGain(noAmbience() ? 0.0f : opt_.sfx * m);
    steps_.setMasterGain(kStepGain * opt_.sfx * opt_.footsteps * m);
    reelIn_.setMasterGain(kReelGain * opt_.sfx * m);
    reelOut_.setMasterGain(kReelGain * opt_.sfx * m);
    breathIdle_.setMasterGain(kBreathIdleGain * opt_.sfx * m);
    breathWalk_.setMasterGain(kBreathWalkGain * opt_.sfx * m);
    breathRun_.setMasterGain(kBreathRunGain * opt_.sfx * m);
    feet_.setGain(kFootGain * opt_.sfx * opt_.footsteps * m);
    toolSfx_.setGain(opt_.sfx * m);
    // (...AND THE CALLS FROM NOWHERE -- user 2026-11-20, in ui.bat: "I still here a cacaw sound... remove that sound": the
    //  raven, goshawk, owl and the rest of LifeVoices' ambient calls run on the effects volume, not the ambience -- in
    //  ui.bat the whole channel is silent; it has no life or trees to hear)
    lifeVoices_.setGain(noAmbience() ? 0.0f : opt_.sfx * m);
}

void ForestApp::pinSpawnPieces() {
    VoxelTerrain &t = world_.terrain;
    if (t.forced) return;
    for (const PinnedSpawn &ps : kPinnedSpawns)
        // THE ISLAND IS NOT PINNED: the arctic is wherever the ground is
        // highest now, and the opening goes to the nearest of it -- see
        // resolveArcticOpening.
        if (!ps.isle && !t.pinRegion(ps.x, ps.z, ps.biome))
            std::printf("  pin      %.0f, %.0f wants the %s but its piece is already "
                        "pinned to another wood\n",
                        double(ps.x), double(ps.z), biomeWord(ps.biome));
    for (int round = 0; round < 4; ++round) {
        bool moved = false;
        for (const PinnedSpawn &ps : kPinnedSpawns) {
            if (ps.isle) continue;   // the island is its own piece's middle
            const VoxelTerrain::RegionHit h = t.regionAt(ps.x, ps.z);
            if (h.self != ps.biome || h.other == h.self || h.border >= kPinClearM) continue;
            float ox = 0.0f, oz = 0.0f;
            VoxelTerrain::pieceSite(h.ocx, h.ocz, &ox, &oz);
            // pinRegion binds the site NEAREST a point, so hand it one
            // that is unambiguously that site: the site itself, unwarped.
            float cx = 0.0f, cz = 0.0f;
            VoxelTerrain::pieceCentre(h.ocx, h.ocz, &cx, &cz);
            if (t.pinRegion(cx, cz, ps.biome)) moved = true;
        }
        if (!moved) break;
    }
    for (const PinnedSpawn &ps : kPinnedSpawns) {
        if (ps.isle) continue;
        const VoxelTerrain::RegionHit h = t.regionAt(ps.x, ps.z);
        std::printf("  pin      %-6s %6.0f %6.0f  -> %s, %.0f m to its water\n",
                    biomeWord(ps.biome), double(ps.x), double(ps.z),
                    h.self == ps.biome ? "its own wood" : "WRONG WOOD", double(h.border));
    }
}

auto ForestApp::biomeWord(Biome b) -> const char * {
    switch (b) {
        case Biome::Birch: return "birch";
        case Biome::Oak: return "oak";
        case Biome::Cherry: return "cherry";
        case Biome::Desert: return "desert";
        case Biome::Arctic: return "arctic";
        default: return "pine";
    }
}

void ForestApp::resolveArcticOpening() {
    const VoxelTerrain &t = world_.terrain;
    // THE ARCTIC PIECE NEAREST THE MIDDLE OF THE WINDOW -- the ground chose
    // where the ice is (assignBiomesByGround), so the opening follows it.
    int cx = 0, cz = 0;
    float mx = kArcticAnchorX, mz = kArcticAnchorZ;
    const float lim = 1e9f;   // (no DEM since the terrain went)
    if (!t.nearestPiece(Biome::Arctic, 0.0f, 0.0f, lim, &mx, &mz, &cx, &cz))
        t.nearestSite(kArcticAnchorX, kArcticAnchorZ, &cx, &cz);
    VoxelTerrain::pieceCentre(cx, cz, &mx, &mz);
    arcticOpenX_ = mx + kWhalersX - t.arcticIsleX;
    arcticOpenZ_ = mz + kWhalersZ - t.arcticIsleZ;
    const VoxelTerrain::RegionHit h = t.regionAt(arcticOpenX_, arcticOpenZ_);
    std::printf("  arctic   Deception Island centred at %.0f, %.0f; Whalers Bay at %.0f, %.0f "
                "(%s, %.0f m to the channel)\n",
                double(mx), double(mz), double(arcticOpenX_), double(arcticOpenZ_),
                h.self == Biome::Arctic ? "on the island's piece" : "OFF ITS PIECE",
                double(h.border));
}

bool ForestApp::touchingCactus() const {
    const float feet = player_.pos.y;
    const float head = feet + kBodyHeightM;
    for (const Solid &s : solids_) {
        if (s.modelKind != 7) continue;
        // ONLY A CACTUS (user 2026-09-28: "only make the cactus cause
        // damage ... the brush in the desert is causing damage as well").
        // The measured desert's kind 7 also holds the ocotillo -- a vase
        // of whips that reads as brush -- and a dead saguaro's bare ribs.
        if (solidBoxOverlap(s, player_.pos.x, feet, player_.pos.z, head,
                            player_.halfWidth + kCactusReachM, VOXEL_M))
            return true;
    }
    return false;
}

void ForestApp::steerRounds() {
    for (int i = 0; i < kBulletRounds; ++i) {
        RoundAim &ra = roundAim_[size_t(i)];
        if (ra.slot < 0) continue;
        Vec3 to{0, 0, 0};
        const LifeKind lk = lifeKindAt(ra.slot);
        // (the aimed voxel as the animal is posed NOW -- see World::flyerSolidNear)
        if (lk.alive() && lk.name == ra.kind) world_.flyerSolidNear(ra.slot, ra.local);
        if (!lk.alive() || lk.name != ra.kind || !world_.flyerWorldOf(ra.slot, ra.local, &to) ||
            !bullets_.steer(i, to)) {
            static const bool kSay = std::getenv("V2_HUNT_TEST") != nullptr;
            if (kSay && bullets_.at(i, nullptr)) {
                std::printf("v2: round %d stops following the %s (%s)\n", i, ra.kind ? ra.kind : "?",
                            !lk.alive() ? "it is gone" : lk.name != ra.kind ? "slot recycled" : "past it / behind");
                std::fflush(stdout);
            }
            ra.slot = -1;   // gone, recycled, or behind it: the round flies on as it is
        }
    }
}

}  // namespace v2
