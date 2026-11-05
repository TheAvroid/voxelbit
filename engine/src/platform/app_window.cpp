// ---------------------------------------------------------------------------
// app_window.cpp -- the BODIES of the ForestApp methods declared in platform/app_window.inl.
//
// The class is still declared in platform/app.h with platform/app_window.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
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
    return std::string(base) + "/voxelbit-window.txt";
}

#ifdef _WIN32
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
#endif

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

#ifndef _WIN32
// ---------------------------------------------------------------------------
// LINUX (the native port, 2026-11-04): the window's placement through GLFW, by the same rules as the Windows code
// below -- the file holds the VISIBLE frame ("v2 l t w h": the client area plus the window manager's decorations,
// glfwGetWindowFrameSize), a remembered frame must still be on a monitor, it is fitted to that monitor's work area,
// never written while minimised, maximised, fullscreen, hidden or under a test. Fullscreen is GLFW's own: the window
// given to the monitor it is on, at that monitor's current mode -- no mode change, so it is the borderless kind.
// The file is Linux's own (LOCALAPPDATA is the XDG folder here), so Windows' coordinates never meet these.
// ---------------------------------------------------------------------------
namespace {
struct WinFrame {
    int l = 0, t = 0, r = 0, b = 0;   // decoration sizes
};
WinFrame frameOf(GLFWwindow *g) {
    WinFrame f;
    glfwGetWindowFrameSize(g, &f.l, &f.t, &f.r, &f.b);
    return f;
}
// the monitor whose area holds the rect's middle, or the primary
GLFWmonitor *monitorFor(const RECT &r, bool *onAny) {
    int n = 0;
    GLFWmonitor **all = glfwGetMonitors(&n);
    const long cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    for (int i = 0; i < n; ++i) {
        int x = 0, y = 0;
        glfwGetMonitorPos(all[i], &x, &y);
        const GLFWvidmode *m = glfwGetVideoMode(all[i]);
        if (m && cx >= x && cx < x + m->width && cy >= y && cy < y + m->height) {
            if (onAny) *onAny = true;
            return all[i];
        }
    }
    if (onAny) *onAny = false;
    return glfwGetPrimaryMonitor();
}
RECT workAreaOf(GLFWmonitor *mon) {
    int x = 0, y = 0, w = 0, h = 0;
    if (mon) glfwGetMonitorWorkarea(mon, &x, &y, &w, &h);
    return RECT{x, y, x + w, y + h};
}
}  // namespace

void ForestApp::restoreWindowPlacement() {
    GLFWwindow *g = glfwwin::of(getWindow());
    if (!g) return;
    const WinFrame m = frameOf(g);
    RECT want{};
    bool have = false;
    const std::string path = windowStateFile();
    if (!path.empty()) {
        if (FILE *f = std::fopen(path.c_str(), "rb")) {
            int ver = 0;
            long l = 0, t = 0, w = 0, h = 0;
            if (std::fscanf(f, "v%d %ld %ld %ld %ld", &ver, &l, &t, &w, &h) == 5 && ver == 2 && w > 120 && h > 120) {
                want = RECT{l, t, l + w, t + h};
                monitorFor(want, &have);
            }
            std::fclose(f);
        }
    }
    if (!have) {   // no remembered frame: the middle of the primary monitor's work area, nudged up as on Windows
        int cw = 0, ch = 0;
        glfwGetWindowSize(g, &cw, &ch);
        const long w = cw + m.l + m.r, h = ch + m.t + m.b;
        const RECT work = workAreaOf(glfwGetPrimaryMonitor());
        want.left = work.left + ((work.right - work.left) - w) / 2;
        want.top = work.top + ((work.bottom - work.top) - h) / 2 - kLaunchNudgeUpPx;
        want.right = want.left + w;
        want.bottom = want.top + h;
    }
    want = fitToWorkArea(want, workAreaOf(monitorFor(want, nullptr)));
    glfwSetWindowSize(g, int((want.right - want.left) - m.l - m.r), int((want.bottom - want.top) - m.t - m.b));
    glfwSetWindowPos(g, int(want.left + m.l), int(want.top + m.t));
}

void ForestApp::applyFullscreen(bool on) {
    GLFWwindow *g = glfwwin::of(getWindow());
    if (!g || on == fsOn_) return;
    if (on) {
        int x = 0, y = 0, w = 0, h = 0;
        glfwGetWindowPos(g, &x, &y);
        glfwGetWindowSize(g, &w, &h);
        fsWas_ = RECT{x, y, x + w, y + h};   // (the client rect, which is what glfwSetWindowMonitor gives back)
        GLFWmonitor *mon = monitorFor(fsWas_, nullptr);
        const GLFWvidmode *mode = mon ? glfwGetVideoMode(mon) : nullptr;
        if (!mode) return;
        glfwSetWindowMonitor(g, mon, 0, 0, mode->width, mode->height, mode->refreshRate);
        fsOn_ = true;
    } else {
        glfwSetWindowMonitor(g, nullptr, int(fsWas_.left), int(fsWas_.top), int(fsWas_.right - fsWas_.left),
                             int(fsWas_.bottom - fsWas_.top), GLFW_DONT_CARE);
        fsOn_ = false;
    }
}

void ForestApp::saveWindowPlacement() {
    const std::string path = windowStateFile();
    GLFWwindow *g = glfwwin::of(getWindow());
    if (path.empty() || !g) return;
    if (glfwwin::minimized(g) || glfwGetWindowAttrib(g, GLFW_MAXIMIZED) || fsOn_) return;
    if (opt_.background || !opt_.shotPath.empty() || !opt_.shotUi.empty() || !glfwGetWindowAttrib(g, GLFW_VISIBLE)) return;
    int x = 0, y = 0, w = 0, h = 0;
    glfwGetWindowPos(g, &x, &y);
    glfwGetWindowSize(g, &w, &h);
    const WinFrame m = frameOf(g);
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "v2 %d %d %d %d\n", x - m.l, y - m.t, w + m.l + m.r, h + m.t + m.b);
        std::fclose(f);
    }
}
#else
void ForestApp::restoreWindowPlacement() {
    // NO WINDOW, NO WINDOW WORK. --out renders offline and there is no
    // window to ask; without this the null deref took the whole flag out.
    if (!getWindow()) return;
    HWND hwnd = (HWND)getWindow()->getApiHandle();
    if (!hwnd) return;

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
    if (::IsIconic(hwnd) || ::IsZoomed(hwnd) || fsOn_) return;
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
#endif

void ForestApp::saveSettings() {
    if (opt_.background || opt_.settingsSkipped) return;   // a run that never read the file never writes it
    const std::string path = settingsFile();
    if (path.empty()) return;
    // THE LIVE VALUES, which is not always opt_: the field of view and the
    // coordinate readout are members of their own once the game has loaded.
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        // (no "dlss" or "fg" since 2026-10-07 -- they left the menu; see loadSettings)
        std::fprintf(f, "sensitivity %.4f\nfov %.2f\nfullscreen %d\ncompass %d\ncrosshair %d\n"
                        "coords %d\nvolume %.3f\nambience %.3f\nsfx %.3f\n"
                        "footsteps %.3f\nfps %d\nextrainfo %d\n",
                     opt_.sensitivity, fov_, opt_.fullscreen ? 1 : 0, opt_.compass ? 1 : 0,
                     opt_.crosshair ? 1 : 0, showCoords_ ? 1 : 0, opt_.volume, opt_.ambience, opt_.sfx,
                     opt_.footsteps,
                     opt_.showFps ? 1 : 0, opt_.extraInfo ? 1 : 0);
        // (a players' build runs with every layer on and writes back the file's own -- see Options::worldFile)
        const Options::WorldFile wf = opt_.playerBuild ? opt_.worldFile
                                                       : Options::WorldFile{opt_.showTrees, opt_.showShrubs, opt_.showBoulders,
                                                                            opt_.showFlowers, opt_.showGrass, opt_.showWater, opt_.lifeOn,
                                                                            opt_.showMushrooms, opt_.swayOn};
        std::fprintf(f, "wind %d\nlife %d\n", wf.wind ? 1 : 0, wf.life ? 1 : 0);   // [L]'s wind and life boxes
        std::fprintf(f, "world_trees %d\nworld_shrubs %d\nworld_boulders %d\nworld_flowers %d\nworld_grass %d\nworld_water %d\n",
                     wf.trees ? 1 : 0, wf.shrubs ? 1 : 0, wf.boulders ? 1 : 0, wf.flowers ? 1 : 0,
                     wf.grass ? 1 : 0, wf.water ? 1 : 0);   // ...and the WORLD box
        std::fprintf(f, "world_fungi %d\n", wf.mushrooms ? 1 : 0);   // (see Options::showMushrooms)
        // only a mode the player chose -- otherwise the per-card default stays the default
        if (opt_.dlssQualityPicked) std::fprintf(f, "dlss_mode %d\n", int(opt_.dlssQuality));
        if (opt_.frameGenPicked) std::fprintf(f, "frame_gen %d\n", int(opt_.frameGen));   // (likewise -- see Options)
        // THE PLAYER'S KEYS, only the ones moved off their default -- see keybinds.h
        for (int a = 0; a < kBindActs; ++a)
            if (opt_.binds[a]) std::fprintf(f, "bind_%s %u\n", bindSaveName(a), unsigned(opt_.binds[a]));
        std::fclose(f);
    }
}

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
    toolSfx_.close();
    lifeVoices_.close();
    scape_.close();
    feet_.close();
    audio_.close();
    saveWindowPlacement();
    saveSettings();
    windField().stop();   // its thread and its Vulkan device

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
    if (!std::getenv("V2_SLOW_EXIT")) {
        // TerminateProcess RATHER THAN _Exit, and the code is stated: this
        // is the same "do not unwind" decision, asked of the OS directly
        // instead of through a CRT path that was demonstrably not giving us
        // the code we passed it.
#ifndef _WIN32
        _exit(0);   // (Linux: the same "end it now, run no destructors" as TerminateProcess)
#elif V2_LIVE
        // ...75 when the player asked to restart where they are (Ctrl+F8): run.bat
        // rebuilds and starts the game again there -- see v2::liveRestart
        ::TerminateProcess(::GetCurrentProcess(), UINT(v2::gLiveExitCode));
#else
        ::TerminateProcess(::GetCurrentProcess(), 0);
#endif
    }
}

void ForestApp::applyVolumes() {
    const float m = clampf(opt_.volume, 0.0f, 1.0f);
    ambience_.setMasterGain(opt_.ambience * m);
    desertBed_.setMasterGain(kDesertBedGain * opt_.ambience * m);
    scape_.setMasterGain(opt_.ambience * m);
    scape_.setSfxGain(opt_.sfx * m);
    steps_.setMasterGain(kStepGain * opt_.sfx * opt_.footsteps * m);
    reelIn_.setMasterGain(kReelGain * opt_.sfx * m);
    reelOut_.setMasterGain(kReelGain * opt_.sfx * m);
    feet_.setGain(kFootGain * opt_.sfx * opt_.footsteps * m);
    toolSfx_.setGain(opt_.sfx * m);
    lifeVoices_.setGain(opt_.sfx * m);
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

#ifndef _WIN32
// THE PLAYER FROM ELSEWHERE (remoteinput.h): every event since the last frame, into the game as a window's would be
void ForestApp::drainRemoteInput() {
    if (!remote_.port()) return;
    remote_.sendLooking(looking_);   // (the client locks or frees its pointer to match)
    const std::vector<RemoteMsg> msgs = remote_.drain();
    const float W = float(std::max(1, int(opt_.r.width))), H = float(std::max(1, int(opt_.r.height)));
    // THROUGH FALCOR'S OWN DOOR (Window::ICallbacks, what GLFW's callbacks call): the GUI, then InputState -- which the
    // movement keys are read from (getInputState().isKeyDown), so an onKeyEvent alone walked nowhere (measured: W held
    // 2 s, the position did not move) -- then onKeyEvent / onMouseEvent
    Falcor::Window::ICallbacks &cb = *this;
    const auto mouse = [&](MouseEvent::Type t) {
        MouseEvent e{};
        e.type = t;
        e.pos = remotePos_;
        e.screenPos = Falcor::float2(remotePos_.x * W, remotePos_.y * H);
        return e;
    };
    for (const RemoteMsg &m : msgs) {
        switch (m.type) {
            case kRmKeyDown:
            case kRmKeyUp:
            case kRmKeyRepeat: {
                KeyboardEvent e{};
                e.type = m.type == kRmKeyDown ? KeyboardEvent::Type::KeyPressed
                         : m.type == kRmKeyUp ? KeyboardEvent::Type::KeyReleased
                                              : KeyboardEvent::Type::KeyRepeated;
                e.key = glfwKeyToFalcor(m.code);
                e.mods = glfwModsToFalcor(m.flags);
                auto it = std::find(remoteKeys_.begin(), remoteKeys_.end(), m.code);
                if (m.type == kRmKeyDown && it == remoteKeys_.end()) remoteKeys_.push_back(m.code);
                if (m.type == kRmKeyUp && it != remoteKeys_.end()) remoteKeys_.erase(it);
                if (m.code == GLFW_KEY_TAB) tabForTest_ = m.type != kRmKeyUp;   // (tabHeld() asks GLFW, which has no window)
                cb.handleKeyboardEvent(e);
                break;
            }
            case kRmChar: {
                KeyboardEvent e{};
                e.type = KeyboardEvent::Type::Input;
                e.codepoint = uint32_t(m.a);
                cb.handleKeyboardEvent(e);
                break;
            }
            case kRmMouseRel: remoteDx_ += float(m.a), remoteDy_ += float(m.b); break;
            case kRmMouseAbs:
                remotePos_ = Falcor::float2(std::clamp(float(m.a) / 65535.0f, 0.0f, 1.0f), std::clamp(float(m.b) / 65535.0f, 0.0f, 1.0f));
                cb.handleMouseEvent(mouse(MouseEvent::Type::Move));
                break;
            case kRmButtonDown:
            case kRmButtonUp: {
                MouseEvent e = mouse(m.type == kRmButtonDown ? MouseEvent::Type::ButtonDown : MouseEvent::Type::ButtonUp);
                e.button = Falcor::Input::MouseButton(std::min<uint16_t>(m.code, 2));
                e.mods = glfwModsToFalcor(m.flags);
                auto it = std::find(remoteButtons_.begin(), remoteButtons_.end(), m.code);
                if (m.type == kRmButtonDown && it == remoteButtons_.end()) remoteButtons_.push_back(m.code);
                if (m.type == kRmButtonUp && it != remoteButtons_.end()) remoteButtons_.erase(it);
                cb.handleMouseEvent(e);
                break;
            }
            case kRmWheel: {
                MouseEvent e = mouse(MouseEvent::Type::Wheel);
                e.wheelDelta = Falcor::float2(float(m.a) / 100.0f, float(m.b) / 100.0f);
                cb.handleMouseEvent(e);
                break;
            }
            case kRmLetGo: {   // (the player dropped: nothing stays held -- a W left down would walk on forever)
                for (const uint16_t k : remoteKeys_) {
                    KeyboardEvent e{};
                    e.type = KeyboardEvent::Type::KeyReleased;
                    e.key = glfwKeyToFalcor(k);
                    cb.handleKeyboardEvent(e);
                }
                for (const uint16_t b : remoteButtons_) {
                    MouseEvent e = mouse(MouseEvent::Type::ButtonUp);
                    e.button = Falcor::Input::MouseButton(std::min<uint16_t>(b, 2));
                    cb.handleMouseEvent(e);
                }
                remoteKeys_.clear(), remoteButtons_.clear();
                tabForTest_ = false;
                remoteDx_ = remoteDy_ = 0.0f;
                streamer_.restartNow(nowSeconds());   // (the picture listens again for the next player at once)
                break;
            }
            default: break;
        }
    }
}

void ForestApp::headlessFeed(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Texture> &finalColor) {
    if (!finalColor) return;
    const double now = nowSeconds();
    if (!feedStarted_) {
        feedStarted_ = true;
        streamTried_ = true;   // (the in-game "go live" never starts beside it)
        // THE RATE, NOW THAT THE CARD HAS SAID (opt_.frameGen is already brought down to its most -- app_frame's
        // "NEVER MORE THAN THE CARD CAN"): 60 real frames' worth of time a second, times what generation multiplies
        const int extra = (opt_.frameGen != FrameGen::Off && sl_.hasFrameGeneration()) ? frameGenExtraFrames(opt_.frameGen) : 0;
        if (opt_.streamFps <= 0) opt_.streamFps = 60 * (1 + extra);
        if (opt_.streamKbps <= 0) opt_.streamKbps = 12000 * std::max(1, opt_.streamFps / 60);
        if (opt_.fpsCap == 0) opt_.fpsCap = opt_.streamFps;   // (SHOWN frames: the engine renders 1/(1+extra) of them)
        sl_.setFrameLimitUs(uint32_t(1.0e6 / double(opt_.fpsCap)));
        vb::Streamer::Config sc;
        const char *ff = std::getenv("V2_FFMPEG");
        sc.ffmpeg = ff && *ff ? ff : "ffmpeg";   // (sh finds it on the PATH)
        sc.url = opt_.headlessStream;
        sc.logPath = vb::Streamer::homeFile("stream-headless.log");
        sc.feed = true;
        sc.fps = opt_.streamFps, sc.maxW = opt_.streamWidth, sc.kbps = opt_.streamKbps;
        // REMOTE PLAY (Options::remotePort): encoded for latency, and with its sound (V2_FEED_SOUND=0: without)
        const bool remote = opt_.remotePort > 0;
        sc.lowLatency = remote;
        const char *snd = std::getenv("V2_FEED_SOUND");
        sc.sound = snd ? std::string(snd) != "0" : remote;
        if (!streamer_.start(sc, int(finalColor->getWidth()), int(finalColor->getHeight()), now)) {
            std::printf("v2: headless feed could not start -- %s\n", streamer_.why().c_str());
            std::fflush(stdout);
            shutdown(1);
            return;
        }
        std::printf("v2: headless feed: %dx%d at %d fps (frame generation %s: %d shown for each rendered), %d kbps -> %s\n",
                    streamer_.width(), streamer_.height(), opt_.streamFps, frameGenName(extra ? opt_.frameGen : FrameGen::Off),
                    1 + extra, opt_.streamKbps, opt_.headlessStream.c_str());
        std::fflush(stdout);
        feedT0_ = now, feedNextReport_ = now + 5.0;
        if (remote) {
            remote_.setWelcome(streamer_.width(), streamer_.height(), opt_.streamFps);
            const char *key = std::getenv("V2_REMOTE_KEY");
            if (!remote_.start(opt_.remotePort, key ? key : "")) std::printf("v2: remote input did not start\n");
        }
    }
    streamer_.tick(ctx, nullptr, 0, 0, now);   // (ffmpeg watched, and started again after a drop)
#if V2_HAS_DLSS
    sl_.presentGenerated(
        ctx, finalColor,
        [this, ctx](const Falcor::Texture *t) {
            const bool ok = streamer_.push(ctx, t, /*srgbBytes*/ true);   // (the interpolated frame: see Streamer::push)
            feedPushed_ += ok ? 1 : 0;
            return ok;
        },
        [](bool) {}, [] { return false; }, /*visible*/ true);   // (no swapchain: no vsync to switch)
#endif
    if (streamer_.push(ctx, finalColor.get(), /*srgbBytes*/ false)) ++feedPushed_;
    if (now >= feedNextReport_) {
        feedNextReport_ = now + 5.0;
        const double t = now - feedT0_;
        std::printf("feed: %.0f s, %lld frames in, %lld out (%.1f a second; the video's rate is %d) -- %s | at %.1f %.1f %.1f "
                    "yaw %.0f%s\n", t, (long long)feedPushed_, (long long)streamer_.framesOut(),
                    t > 0.0 ? double(streamer_.framesOut()) / t : 0.0, opt_.streamFps,
                    streamer_.live() ? "live" : streamer_.why().c_str(), double(player_.pos.x), double(player_.pos.y),
                    double(player_.pos.z), double(yaw_), remote_.connected() ? ", a player is connected" : "");
        std::fflush(stdout);
    }
    if (opt_.streamSeconds > 0.0f && feedPushed_ >= int64_t(double(opt_.streamSeconds) * double(opt_.streamFps))) {
        streamer_.finish();
        std::printf("v2: headless feed done -- %lld frames, %.1f s of video\n", (long long)feedPushed_,
                    double(feedPushed_) / double(opt_.streamFps));
        std::fflush(stdout);
        shutdown(0);
    }
}
#endif

}  // namespace v2
