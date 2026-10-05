// app_window.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: window placement, shutdown, resize
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHERE THE WINDOW OPENS.
    //
    // Falcor opens wherever Windows feels like putting it, which for anyone
    // using FancyZones means dragging it back into the same zone every single
    // launch. So the placement is remembered: written on the way out, restored
    // on the way in, and CENTRED on the primary monitor the first time, when
    // there is nothing to remember.
    //
    // VALIDATED AGAINST THE MONITORS THAT EXIST NOW, not just read back. A
    // saved position is a promise about a display layout, and unplugging a
    // second monitor breaks it -- restoring blind puts the window on a desktop
    // nobody can see, with no way to drag it back. MonitorFromRect with
    // MONITOR_DEFAULTTONULL answers whether the rectangle still lands on real
    // glass, and if it does not the window is centred instead.
    //
    // SWP_NOACTIVATE, because moving a window must never be the thing that
    // takes focus off whatever the person is actually doing -- and --background
    // exists precisely so v2 can be launched without stealing it.
    std::string windowStateFile() const {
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

    // -----------------------------------------------------------------------
    // THE VISIBLE EDGES, NOT THE WINDOW RECT. This is the whole reason the
    // window came back slightly low.
    //
    // GetWindowRect returns a rectangle that includes the invisible resize
    // border and drop shadow Windows keeps around a window -- several pixels
    // wider than anything drawn, and asymmetric: nothing at the top, a few
    // pixels at the sides and bottom. FancyZones snaps a window by its VISIBLE
    // frame, which is DWMWA_EXTENDED_FRAME_BOUNDS. Save one and restore the
    // other and the window lands offset by exactly that margin every time.
    //
    // So both halves work in visible coordinates: the saved rectangle is what
    // you can see, and the restore converts back through this margin to the
    // rectangle SetWindowPos wants.
    struct FrameMargin {
        long l = 0, t = 0, r = 0, b = 0;
    };

    static FrameMargin frameMargin(HWND hwnd) {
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

    static bool visibleFrame(HWND hwnd, RECT *out) {
        if (::DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, out, sizeof(RECT)) == S_OK)
            return true;
        return ::GetWindowRect(hwnd, out) != 0;
    }

    // How far above centre a window with no remembered placement opens, in
    // pixels. See the note in restoreWindowPlacement for why it is not applied to
    // a restored one.
    static constexpr long kLaunchNudgeUpPx = 20;

    // The visible frame `want`, made to fit the monitor's WORK AREA (the screen
    // less the taskbar). Too big in either direction and it becomes the work
    // area -- the window then fills the screen, still a window, title bar and
    // all. Otherwise it keeps its size and is only slid back on-screen if an
    // edge hangs off it (the launch nudge, or a rect saved on another layout).
    static RECT fitToWorkArea(RECT want, const RECT &work) {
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

    void restoreWindowPlacement() {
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
            if (!visibleFrame(hwnd, &cur)) return;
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

    // -----------------------------------------------------------------------
    // WHOLE SCREEN, AND BACK AGAIN.
    //
    // (user 2026-09-22: "fullscreen mode should take up my whole screen...
    //  also half the game was cut off. like it was zoomed in to far. make sure
    //  the game hugs the monitors edges correctly.")
    //
    // THE FRAME COMES OFF AND THE WINDOW COVERS THE MONITOR. That part is the
    // usual three lines. Everything else here is about the fact that GLFW IS
    // UNDERNEATH US AND DOES NOT KNOW WE DID IT.
    //
    // -- WHY THE OBVIOUS VERSION CUT THE GAME OFF ---------------------------
    //
    // Falcor owns this window through GLFW; GLFW keeps its own `decorated`
    // flag and builds a style from THAT rather than asking the window
    // (win32_window.c, getWindowStyle). Clearing WS_CAPTION behind its back
    // leaves the two disagreeing, and every resize runs through the
    // disagreement:
    //
    //     WM_SIZE -> GLFW size callback -> Falcor Window::resize(w, h)
    //             -> glfwSetWindowSize(w, h)
    //             -> AdjustWindowRectEx(w, h, THE STYLE GLFW THINKS WE HAVE)
    //             -> a window inflated by a caption and a border that are not
    //                there any more
    //             -> SetWindowPos -> another WM_SIZE -> round again
    //
    // MEASURED on this desktop (7680x2160 at 168 dpi), with a real window
    // carrying exactly GLFW's style -- see fstest.py:
    //
    //     after the toggle           client 7680x2160   fits
    //                                GLFW would resize to 7704x2224  RUNAWAY 24x64
    //     one correction later       client 7704x2224   CROPPED
    //                                GLFW would resize to 7728x2288  RUNAWAY 24x64
    //
    // The client area ends up BIGGER than the screen, so the game is drawn at
    // that size and the screen shows a crop of it -- "cut off... zoomed in too
    // far" -- growing again every time anything resizes.
    //
    // -- AND WHY LEAVING THE FRAME ON DOES NOT FIX IT -----------------------
    //
    // The tidy alternative is to keep every style bit and oversize the window
    // so its CLIENT lands on the monitor with the chrome hanging off the
    // edges. GLFW's sum is then right and the loop is stable -- and the window
    // still comes up short, because a sizable window may not exceed
    // SM_CXMAXTRACK/SM_CYMAXTRACK, which is the virtual screen plus a border.
    // Measured, same run: max track 7708x2188 against the 7704x2224 needed, so
    // Windows clamped it and the client came out 7680x2124, 36 rows short of
    // the bottom of the screen. A decorated window can never have a
    // full-screen client area. The frame has to go.
    //
    // -- SO THE CORRECTION IS NEUTRALISED BEFORE IT HAPPENS -----------------
    //
    // WM_WINDOWPOSCHANGING arrives BEFORE a move is carried out and its
    // WINDOWPOS is writable. While fullscreen, this rewrites every proposed
    // rect back to the monitor -- so GLFW's SetWindowPos becomes a no-op, no
    // WM_SIZE comes of it, and there is no second round to correct. It is not
    // a fight with GLFW: GLFW never gets as far as being wrong.
    //
    // GOING THROUGH GLFW PROPERLY IS NOT AVAILABLE. glfwSetWindowAttrib with
    // GLFW_DECORATED is the supported way to do this; it needs the GLFWwindow*,
    // which Falcor keeps private, and GLFW is linked PRIVATE into Falcor.dll
    // (checked -- the dll exports no glfw symbol at all), so our own copy would
    // be a second GLFW with its own state and no knowledge of this window.
    //
    // ONE WINDOW, so the hook's state is a function-local singleton rather than
    // anything threaded through the class: a WNDPROC has no `this`, and this
    // engine has exactly one window for its whole life.
    struct FsHook {
        WNDPROC prev = nullptr;   // GLFW's own, chained to for everything else
        RECT rect{};              // the monitor being covered
        bool on = false;
    };
    static FsHook &fsHook() {
        static FsHook h;
        return h;
    }

    static LRESULT CALLBACK fsWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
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

    // THE MONITOR THE WINDOW IS ON, not the primary one -- dragging v2 to a
    // second screen and going fullscreen there is the whole reason anybody has
    // two of them.
    //
    // WHAT IT WAS IS REMEMBERED HERE, not in the file. The file is a promise
    // about where the window lives between sessions and fullscreen is not part
    // of that promise -- see Options::fullscreen, which is deliberately not
    // persisted, and saveWindowPlacement, which declines to write while this is
    // on.
    void applyFullscreen(bool on) {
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

    bool fsOn_ = false;
    RECT fsWas_{};
    LONG_PTR fsStyle_ = 0;

    void saveWindowPlacement() {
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
        RECT fr{};
        if (!visibleFrame(hwnd, &fr)) return;
        if (FILE *f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "v2 %ld %ld %ld %ld\n", fr.left, fr.top, fr.right - fr.left,
                         fr.bottom - fr.top);
            std::fclose(f);
        }
    }

    void onShutdown() override {
        const auto t0 = std::chrono::steady_clock::now();
        // THE WORKER OUTLIVES NOTHING. It holds `this` and writes into a member
        // grid, so letting the process tear down around a running one is a use
        // after free with a thread attached to it.

        // A take still finalising owns a thread and a sink writer. Abandoning
        // it drops the file rather than waiting on an encoder while the device
        // is being torn down underneath it.
        recorder_.abandon();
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
        toolSfx_.close();
        lifeVoices_.close();
        scape_.close();
        feet_.close();
        audio_.close();
        saveWindowPlacement();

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
            ::TerminateProcess(::GetCurrentProcess(), 0);
        }
    }

    void onResize(uint32_t, uint32_t) override { tracer_.resetAccumulation(); }

  private:
    Options opt_;
    // Summits and lakes found in whatever window is loaded -- see world/poi.h.
    PoiIndex poi_;
    World world_;
    Tracer tracer_;
    Dlss dlss_;
    Player player_;
    // HEALTH AND HUNGER -- v1's two bars, see player/vitals.h. Beside the
    // player because every one of its inputs is the player's: where the body
    // is, whether it is in the air, whether it is in a lake.
    Vitals vitals_;
    // WHERE A DEAD PLAYER GETS UP. Taken on the first frame the body has a
    // position rather than from the spawn code, because the spawn roll mutates
    // opt_.camX/camZ as it steps clear of cover and there is no other record of
    // where the run began.
    Vec3 vitHome_{0.0f, 0.0f, 0.0f};
    bool vitHomeSet_ = false;
    // What is in the hand, and the state of the button that swings it. The
    // button is POLLED into a flag rather than read from the input state at
    // use, because a swing is armed on a press and repeats while it is held --
    // two different questions, and only the event knows the first one.
    HeldItem held_;
    // What the bow looses. A fixed pool of instances the world reserves -- see
    // render/arrows.h for why it is fixed.
    Arrows arrows_;
    Drops drops_;
    Butterflies flock_;
    // False until the left button has been seen UP once -- see onMouseEvent.
    // HOW BIG A BITE, in voxels of radius. Six is 60 cm at VOXEL_M -- a
    // pick-sized hole rather than a crater, and small enough that the voxel
    // pass touches roughly a dozen columns out of a chunk's 65 536.
    static constexpr int kDigRadiusVox = 3;
    // HOW WIDE A SWING CUTS WHEAT. Bigger than the dig radius on purpose: a
    // bite is a tool head meeting stone and this is a swing going THROUGH a
    // stand of straw, so it takes the tuft you aimed at rather than a
    // thumbnail of it. 0.5 m, which is about what one plant occupies.
    // WHAT A STRAY TALL BLADE COUNTS AS, when the hit is not inside any tuft.
    // tuftAt is what makes a blade tall in the first place, so this should
    // never fire -- it is the answer for the case where that stops being true.
    static constexpr float kLooseWheatM = 0.5f;
    // v1's TILL_R, which is 5 voxels -- a seed bed a metre across per swing.
    static constexpr float kTillRadiusM = 0.5f;
    // HOW FAR A SEED BED MAY BE FROM WATER AND STILL TAKE. Four metres, which
    // is a bed you can see the lake from -- far enough that a shoreline is
    // farmable along its length, near enough that it is a reason to farm THERE.
    static constexpr float kSeedWaterM = 4.0f;
    bool swingArmed_ = false;
    // the swing button last frame, and a tick: see World::prepareCarve
    bool swingWasDown_ = false;
    int swingPrepTick_ = 0;
    // The last pose the menu's copy row printed, kept so the row can show it
    // back rather than the player having to find the console.
    std::string poseCopied_;
    // ...and the sighted pose's own bake -- see the AIM DOWN SIGHTS card. Kept
    // apart from poseCopied_ so that copying one does not blank the other's
    // readout while both cards are on screen.
    std::string adsCopied_;
    Swing lastSwing_;
    // WHICH LOOSE BODY, AND WHICH OF ITS VOXELS, when lastSwing_ is a Loose
    // one. The slot alone would not do: the carve wants the struck VOXEL, and
    // re-deriving that from the hit point is a rounding away from the cell in
    // front or the one behind. Meaningless unless lastSwing_.kind is Loose.
    DebrisHit lastDebris_;
    vb::AudioDevice audio_;
    vb::Ambience ambience_;
    // THE DESERT'S WIND -- v1's sound/desert_ambience.mp4 (2026-08-16), looped
    // as a palindrome as v1 did, faded in on desertMix as the birds fade out.
    // kDesertBedGain puts it ~6 dB under the bird bed: measured -27.5 LUFS
    // against bird_ambience.mp3's -15.7, so 2.0 of the ambience master.
    vb::Ambience desertBed_;
    static constexpr float kDesertBedGain = 2.0f;
    // THE LIFE CALLS (user 2026-09-30) -- see platform/lifesound.h
    LifeVoices lifeVoices_;
    std::vector<LifeAt> lifeHeard_;
    float lifeHeardAt_ = 0.0f;
    // THE PLACE'S OWN SOUND (user 2026-09-30, the Sonniss bundles) -- wind,
    // water, night, swamp and snow beds; see platform/soundscape.h. The place
    // is measured every quarter second (scapeProbe in app_frame.inl) and eased
    // by each bed's own fade in between.
    Soundscape scape_;
    Soundscape::Place scapeAt_;
    float scapeProbeAt_ = 1.0f;   // due on the first frame
    // THE GRASS UNDERFOOT -- v1's sound/footsteps/grass.mp4, the same looping
    // element faded by gain. See the footstep block in app_capture.inl.
    vb::Ambience steps_;
    // ...or, where sound/nature/steps is there, a footfall per step from the
    // ground underfoot -- player/footsteps.h. stepPhase_ is how far into the
    // current stride you are; the two after it catch a landing.
    Footsteps feet_;
    float stepPhase_ = 0.6f;
    bool feetWasGround_ = true;
    float feetAirVy_ = 0.0f;
    int mushBounces_ = 0;   // ...and last seen by the mushroom's squash -- see World::bounceMushroom
    int feetBounces_ = 0;   // Player::bounceCount last heard -- see the mushroom in footsteps.h
    // Where a footfall sits on the SFX bus: the takes are levelled to -20 dBFS
    // RMS on their loudest 100 ms, and 0.42 puts a walk a little under the axe.
    static constexpr float kFootGain = 0.42f;
    float stepLastX_ = 0.0f, stepLastZ_ = 0.0f;
    ToolSounds toolSfx_;
    int btnOverLast_ = -1;   // the pause button the crosshair was on last frame -- the hover tick

    // -- THE MIX, PUSHED DOWN TO THE VOICES ---------------------------------
    //
    // (user 2026-09-22: "can you create a sound settings box. have it have the
    //  master volume, the ambient volume, the SFX volume".)
    //
    // ONE FUNCTION, BECAUSE THERE ARE THREE SLIDERS AND FOUR PLACES A GAIN
    // LANDS. Every row in the sound card edits opt_ and then calls this;
    // nothing anywhere else writes a voice gain. The alternative -- each slider
    // doing its own multiply at its own call site -- is how a master fader ends
    // up applying to two of three buses, which is a bug nobody can see in a
    // diff and everybody can hear.
    //
    // opt_ IS THE TRUTH AND THE VOICES ARE DERIVED. Ambience::masterGain()
    // holds the PRODUCT once this has run, so it is no longer a thing anybody
    // may read back as "what the player chose" -- bakeDefaults used to do
    // exactly that and now reads opt_.ambience, for this reason.
    //
    // THE FOOTSTEPS RIDE THE SFX BUS. They are a sound the world makes, which
    // is what that bus is; kStepGain stays their level WITHIN it -- v1's 0.372,
    // deliberately not matched to the rest -- so the row scales it rather than
    // replacing it.
    //
    // SAFE WITH NO AUDIO AT ALL. Under --no-sound, --background or on a machine
    // with no endpoint, setMasterGain writes a float into an object whose voice
    // is null and update() returns early; ToolSounds::setGain is the same. So
    // this needs no gate and the sliders stay meaningful if sound arrives later.
    void applyVolumes() {
        const float m = clampf(opt_.volume, 0.0f, 1.0f);
        ambience_.setMasterGain(opt_.ambience * m);
        desertBed_.setMasterGain(kDesertBedGain * opt_.ambience * m);
        scape_.setMasterGain(opt_.ambience * m);
        scape_.setSfxGain(opt_.sfx * m);
        steps_.setMasterGain(kStepGain * opt_.sfx * opt_.footsteps * m);
        feet_.setGain(kFootGain * opt_.sfx * opt_.footsteps * m);
        toolSfx_.setGain(opt_.sfx * m);
        lifeVoices_.setGain(opt_.sfx * m);
    }
    // What the settings panel has asked the arrow to be, and whether the frame
    // still has to act on it. The rows edit this rather than the tool's own
    // offset, so dragging stays responsive while the rebuild happens a frame
    // later -- see the note on the rows.
    HeldXform lastHeld_;  // where the hand was last frame -- see loose()
    ArrowOffset arrowWant_;
    bool arrowDirty_ = false;
    Falcor::ref<Falcor::FullScreenPass> crosshair_;
    // THE TWO BARS AND THE END OF THE RUN -- see shaders/Vitals.ps.slang and
    // shaders/GameOver.ps.slang. Both draw on the WINDOW after the blit, the
    // same position the crosshair takes and for the same three reasons.
    Falcor::ref<Falcor::FullScreenPass> vitalsPass_;
    Falcor::ref<Falcor::FullScreenPass> gameOver_;
    // Seeded per HIT, never per frame: a per-frame hash re-rolls every block
    // sixty times a second and sizzles instead of fading.
    int vitSeed_ = 1;
    int vitLastHp_ = kVitHpMax;
    // WHEN THE RUN ENDED, or a sentinel. The screen fades in over
    // kGameOverFadeMs and the body gets up at kGameOverHoldMs.
    double deathAtMs_ = -1.0;
    std::string deathWhy_;
    DayNight clock_;  // owns the sun; sunAz_/sunEl_ are its output
    bool placedTwice_ = false;
    std::vector<Solid> solids_;
    // ...and the wide gather's own, so the two cannot tread on each
    // other. See wideWalkWorld.
    std::vector<Solid> wideSolids_;  // decor near the player, regathered each tick
    uint8_t foliageIds_[256] = {};   // Palette::isFoliage as a table -- see WalkWorld::foliage

    Vec3 pos_{0, 2, 0};  // the EYE, derived from the player every frame
    float yaw_ = 0.0f, pitch_ = 0.0f, fov_ = 50.0f;
    float sunAz_ = 38.0f, sunEl_ = 24.0f;
    // Last phase uploaded, so applySun can tell when the moon has moved on.
    float moonPh_ = -1.0f;
    // HOW DARK THE NIGHT IS -- the menu row, --night-brightness -- and the two
    // levels it multiplies, both captured in onLoad once the flags that name
    // them have been read. See applyNightLevel.
    float nightLevel_ = defaults::kNightBrightness;
    float moonKeyBase_ = 1.0f;
    float nightFloorBase_ = 0.0f;

    bool looking_ = false;   // cursor captured, mouse turns the camera
    bool holdLook_ = false;  // ...because the right button is held
    bool moving_ = false;
    bool menuOpen_ = false;
    // -- WHERE YOU ARE, ON F3 --------------------------------------------
    //
    // (user 2026-09-19: "give me a toggle for coords. x, y, and z coords.")
    //
    // OFF BY DEFAULT, and not baked -- it is a readout you turn on to answer a
    // question and off again, not a preference you set once. F3 toggles it.
    //
    // F3 because that is where two decades of voxel games have put it, and
    // because the settings checkbox is the discoverable half -- a toggle with
    // no key is a trip to the menu every time, and a key with no checkbox is a
    // feature nobody finds.
    // OFF unless --coords asked for it. The flag exists so this can be SEEN
    // without a keystroke: every other setting in this engine can be reached
    // from the command line, and a readout that only appears after someone
    // presses F3 is one no headless shot can check.
    // WHICH BIOME [G] TAKES YOU TO NEXT -- an index into biomeNames(), or -1
    // for "none yet", which makes the FIRST press land in the band after the
    // one you are standing in rather than in pine every time. See
    // respawnToNextBiome.
    int respawnBiome_ = -1;
    // How many times it has been pressed -- the salt that moves the drop, so a
    // lap of the cycle comes back to the same WOOD and not the same clearing.
    uint32_t respawnHops_ = 0;
    // ...and how far along z one press may move you. Big enough that the next
    // lap is a different piece of forest, small enough that the band hop is
    // still the thing you notice.
    static constexpr float kRespawnRoamM = 450.0f;
    // ...AND HOW FAR FROM A PIECE'S MIDDLE -- a piece is ~1200 m across, so
    // 300 m either way stays inside it and clear of its coast most of the
    // time; the dry-spot loop rolls again when it does not.
    static constexpr float kRespawnPieceRoamM = 300.0f;
    // How many dry destinations [G] will look for before it settles for the
    // ring step in teleportTo. Twenty is far more than a wooded band needs and
    // costs twenty pure terrain queries, which is nothing beside the hop
    // itself -- see respawnToNextBiome.
    static constexpr int kRespawnDryTries = 20;
    // -- THE PINNED ARRIVALS (user 2026-09-21) --------------------------
    //
    // "save the position -2135 231 -2077 for the pine spawnpoint. have this
    //  be the only spawnpoint when pressing g to cycle through biomes", then
    //  "make -3339 212 -314 the spawnpoint for the birch forest".
    //
    // A TABLE FROM THE SECOND ONE ON. The first was written as a pair of
    // constants and an `if`; a second would have made that two ifs, and the
    // fourth would have made it a bug. A biome with no row here keeps the
    // roam, which is what the oak, cherry and desert still want -- a second
    // visit to those is a different piece of them, on purpose.
    //
    // ONLY X AND Z. teleportTo stands the body on whatever ground it finds,
    // which is the only height that stays right across an edit, a dig or a
    // different DEM -- the y in each ask is where the ground happened to be
    // on the day it was read.
    //
    // MEASURED BEFORE THEY WERE PINNED: woodWeights gives 1.000 for the named
    // band and 0.000 for every other at each, so none sits near a seam where
    // it could drop you in the neighbouring wood.
    //
    // -- ...AND A BAND MAY HOLD MORE THAN ONE (user 2026-09-21) -----------
    //
    // "add in 1942 120 2505 into the pine forest rotation. so the pine forest
    //  should have 2 locations now that it should cycle through. facing
    //  northwest."
    //
    // SO THIS IS A LIST, NOT A LOOKUP. Rows are matched in the order they are
    // written and a band walks its own rows ONE PER VISIT, so the pine cycles
    // its clearings in turn and is back at the first on its fourth lap. A band
    // with one row still lands in the same place every time and a band with
    // none still rolls -- both unchanged. Adding a fourth is one line; nothing
    // counts these but the modulo in respawnToNextBiome.
    static constexpr float kKeepFacing = -1000.0f;   // "however you were facing"
    struct PinnedSpawn {
        Biome biome;
        float x, z;
        // A COMPASS BEARING IN DEGREES -- 0 N, 90 E, 180 S, 270 W -- which is
        // the convention the compass strip and /locate already use; see the
        // "WHICH WAY IS NORTH" note in app_gui.inl. kKeepFacing leaves the
        // camera pointing wherever it was, which is what [G] did for every
        // row before this one and is why it is the default.
        float yaw = kKeepFacing;
        // ON THE ISLAND: x/z are the ANCHOR that pins an arctic piece, and the
        // arrival is Whalers Bay on the Deception Island that piece carries --
        // resolved at load, since where the island's middle falls is the
        // puzzle's business. See ForestApp::pinnedAt and arcticOpenX_.
        bool isle = false;
    };
    // WHERE THE ARCTIC IS PINNED. Clear of every other row by more than a
    // piece, so no two woods ask for the same site.
    static constexpr float kArcticAnchorX = -1500.0f;
    static constexpr float kArcticAnchorZ = 800.0f;
    // Whalers Bay, in the island's own world metres from its middle (the file
    // is cut centred on the island, at VoxelTerrain::kArcticShrink) -- a
    // gravel beach 5-8 m up inside the caldera, measured off deception17.
    static constexpr float kWhalersX = 248.0f;
    static constexpr float kWhalersZ = 181.0f;
    // Filled at load by resolveArcticOpening; the anchor until then.
    float arcticOpenX_ = kArcticAnchorX, arcticOpenZ_ = kArcticAnchorZ;
    void pinnedAt(const PinnedSpawn &ps, float *x, float *z) const {
        *x = ps.isle ? arcticOpenX_ : ps.x;
        *z = ps.isle ? arcticOpenZ_ : ps.z;
    }
    // -----------------------------------------------------------------------
    // EVERY PINNED SPAWN MAKES ITS PIECE ITS WOOD -- and keeps the water away.
    //
    // A pin forces the site nearest the spot. That is enough to name the
    // wood, and not enough to keep the clearing dry: a spot 60 m from its
    // piece's edge sits on the coast ramp, or in the channel. So each spot is
    // then asked how far its border is, and while that is under
    // kPinClearM the piece ACROSS the border is pinned to the same wood too --
    // the two merge, the border moves away, and the clearing that was asked
    // for stays a clearing. A few rounds settle every row this table has.
    // -----------------------------------------------------------------------
    static constexpr float kPinClearM = 160.0f;
    void pinSpawnPieces() {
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
    static const char *biomeWord(Biome b) {
        switch (b) {
            case Biome::Birch: return "birch";
            case Biome::Oak: return "oak";
            case Biome::Cherry: return "cherry";
            case Biome::Desert: return "desert";
            case Biome::Arctic: return "arctic";
            default: return "pine";
        }
    }
    // WHERE THE ISLAND PUTS WHALERS BAY. The anchor pinned an arctic piece;
    // its middle is where the island is centred (carveWorld), so the bay is
    // that middle plus the bay's own offset in the island's metres.
    void resolveArcticOpening() {
        const VoxelTerrain &t = world_.terrain;
        // THE ARCTIC PIECE NEAREST THE MIDDLE OF THE WINDOW -- the ground chose
        // where the ice is (assignBiomesByGround), so the opening follows it.
        int cx = 0, cz = 0;
        float mx = kArcticAnchorX, mz = kArcticAnchorZ;
        const float lim = t.usingDem()
                              ? maxf(0.0f, 0.5f * minf(t.dem().spanX(), t.dem().spanZ()) - 700.0f)
                              : 1e9f;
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
    static constexpr PinnedSpawn kPinnedSpawns[] = {
        // -- THE PINE'S ORDER IS THE ASK, NOT THE ORDER THEY ARRIVED IN ----
        //
        // (user 2026-09-22: "I want 2056 155 224 to be the first spawn point.
        //  make -2121 235 -2073 to be the second pine spawn point".)
        //
        // ROW ORDER IS CYCLE ORDER -- the turn below indexes this table in the
        // order it is written, so moving a row moves when you arrive at it.
        // The clearing that used to be first is second now and has been
        // re-measured five metres north-east with it; the 1942 row keeps third
        // place because nothing asked it to move.
        // -- THE ARCTIC OPENS THE GAME NOW, AND IT IS ITS FIRST ROW ---------
        //
        // (user 2026-09-26: "make sure that the player automatically spawns in
        //  the arctic now".) The game opens on this row -- see chooseSpawn.
        //
        // WHALERS BAY, DECEPTION ISLAND: the beach just inside Neptune's
        // Bellows, found in the data as the nearest gravel 5-8 m above the
        // sea with grade under 0.12 and the water within 6 cells of it.
        // Facing 314, across the flooded caldera of Port Foster to the far rim.
        {Biome::Arctic, kArcticAnchorX, kArcticAnchorZ, 314.0f, true},   // 314 = NW,
                                                                          // across Port Foster
        {Biome::Pine, 2056.0f, 224.0f, 225.0f},     // 225 = SW
        // -- THE THREE THE BANDS MOVED ARE BACK WHERE THEY WERE ASKED -------
        //
        // The sixth band re-homed these (2026-09-26, morning); the puzzle that
        // replaced the bands the same afternoon PINS a spot's piece to its
        // row's wood (see VoxelTerrain::pinRegion), so the clearings that were
        // measured and named can have their woods back where they are.
        {Biome::Pine, -2121.0f, -2073.0f, 90.0f},   // 90 = E -- was -2126, -2077
        {Biome::Pine, 1942.0f, 2505.0f, 315.0f},    // 315 = NW
        {Biome::Birch, -3339.0f, -314.0f},
        // (user 2026-09-22: "add the desert coords to the spawn cycle:
        //  -228 236 -375. facing west".)
        {Biome::Desert, -228.0f, -375.0f, 270.0f},   // 270 = W
        // (user 2026-09-22: "make the oak forest spawn at 1273 150 51 and
        //  facing south".) Measured with tests/biome_hop_probe.cpp before it
        //  was pinned: x = 1273 is 73 m from the oak band's centre and 327 m
        //  from the nearest seam, so it is clear of the 90 m blend.
        {Biome::Oak, 1273.0f, 51.0f, 180.0f},        // 180 = S
    };
    // HOW MANY TIMES [G] HAS LANDED IN EACH BAND -- the cycle index into that
    // band's pinned rows, sized off the last enumerator.
    //
    // NOT respawnHops_, WHICH COUNTS EVERY PRESS. A band comes round once per
    // lap of the biome cycle, so with an EVEN number of reachable biomes the
    // press count is the same parity at every visit and a two-row band would
    // show one of its addresses forever. Five biomes hide that; --pine, which
    // makes the cycle one long, does not.
    uint32_t pinnedVisit_[size_t(Biome::Arctic) + 1] = {};
    // -- THE CACTUS SPINES ------------------------------------------------
    //
    // v1's CACT_CD and CACT_MARGIN, carried over rather than re-picked: 0.9 s
    // between points and 0.4 m of reach past the body, which is what makes the
    // collision clamp's last millimetre still count as touching it.
    static constexpr float kCactusHurtSec = 0.9f;
    static constexpr float kCactusReachM = 0.4f;
    float cactT_ = kCactusHurtSec;   // rests PRIMED -- see the note at its use
    bool rmbWas_ = false;   // the right button last frame -- see the probe in processInput

    // Is the body against a cactus? The desert's scatter is kind 7 and the
    // Solid already carries its kind, so this asks the collision list the
    // player is already standing in rather than the voxel grid v1 had to scan.
    bool touchingCactus() const {
        const float feet = player_.pos.y;
        const float head = feet + kBodyHeightM;
        for (const Solid &s : solids_) {
            if (s.modelKind != 7) continue;
            // ONLY A CACTUS (user 2026-09-28: "only make the cactus cause
            // damage ... the brush in the desert is causing damage as well").
            // The measured desert's kind 7 also holds the ocotillo -- a vase
            // of whips that reads as brush -- and a dead saguaro's bare ribs.
            {
                const int sp = world_.cactusSpeciesOf(s.modelIndex);
                if (sp == desertgen::kDgOcotillo || sp == desertgen::kDgSaguaroRibs) continue;
            }
            if (solidBoxOverlap(s, player_.pos.x, feet, player_.pos.z, head,
                                player_.halfWidth + kCactusReachM, VOXEL_M))
                return true;
        }
        return false;
    }
    bool showCoords_ = false;
    // The water panel, its own capture memory, and one bool per term. All on:
    // the panel subtracts, it does not build the water up from nothing.
    bool waterPanelOpen_ = false;
    // [K] -- the stack badge's four numbers. See the panel.
    bool stackPanelOpen_ = false;
    bool stackPanelForce_ = true;
    // -- THE BADGE'S POP -- see setStackBadge -------------------------------
    //
    // What the number said last frame and which tool was saying it. BOTH, or
    // scrolling from a stack of two to a stack of two pops for a change that
    // did not happen -- and worse, scrolling from x5 to x2 pops as though you
    // had just spent three.
    // How many voxels the last arrow chip lifted -- for --shaft-test, which is
    // the only way to see a number a shaft picks for itself.
    int lastChipN_ = 0;
    // Where the fire test's body was 30 frames before it is judged -- see the
    // report above, which needs a RATE to tell a resting piece from a falling
    // one and has no velocity of its own to read.
    float chipWatchY_ = 0.0f;
    // Where the point-blank shot was fired from -- see the fire test.
    Vec3 pbFrom_{0.0f, 0.0f, 0.0f};
    Vec3 refreshFrom_{0.0f, 0.0f, 0.0f};   // where the refresh test started
    // How far off the wall the point-blank shot is taken. Well inside the
    // metre and a half the arming used to swallow, and far enough out that the
    // muzzle -- which is what the round is actually born at -- is still on this
    // side of it.
    static constexpr float kPointBlankM = 1.6f;
    int lastChipSlot_ = -1;
    Vec3 lastChipAt_{0.0f, 0.0f, 0.0f};
    int stackPopN_ = -1;
    int stackPopTool_ = -1;
    double stackPopT0_ = -1e9;
    // The last bake, kept so the panel can say it took -- see the bake button.
    std::string stackBaked_;
    bool captureBeforeWater_ = false;
    bool captureBeforeRoom_ = false;
    // -- THE PAUSE PANEL, AND WHERE IT IS STANDING ------------------------
    //
    // Pinned once, when the key is pressed -- see setRoomOpen. Everything that
    // draws, picks or labels a button reads the pose from here, so there is one
    // description of where the panel is rather than three.
    bool pauseOpen_ = false;
    Vec3 panelAt_{0.0f, 0.0f, 0.0f};
    // THE HEADING THE PANEL WAS OPENED WITH, kept so it can follow the player
    // without turning with them -- see repositionPanel.
    Vec3 panelFlat_{0.0f, 0.0f, -1.0f};
    Vec3 panelRight_{1.0f, 0.0f, 0.0f};
    Vec3 panelUp_{0.0f, 1.0f, 0.0f};
    Vec3 panelInto_{0.0f, 0.0f, -1.0f};
    // HOW FAR IN FRONT OF THE EYE. Far enough that three buttons 1.3 m apart
    // are all comfortably in view at once, near enough that they read as
    // something you could reach out and press.
    static constexpr float kPanelReachM = 2.6f;
    // -- THE THREE BUTTONS. press is 0 out and 1 fully down; held is the one a
    //    finger is on, or -1; pend is the one whose action has not fired yet.
    static constexpr float kBtnDownSec = 0.08f, kBtnUpSec = 0.16f;
    float btnPress_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    // -- AND HOVER, 0 at rest and 1 lifted: the tool under the crosshair rises
    //    kBtnHoverM and bobs, so you can see what a click would press. See
    //    tickButtons and publishPanel.
    static constexpr float kBtnHoverSec = 0.12f, kBtnHoverM = 0.08f, kBtnBobM = 0.015f;
    float btnHover_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    // The green button has been pressed and the wood is not ready yet.
    float btnClock_ = 0.0f, btnAt_ = 0.0f;
    int btnHeld_ = -1, btnPend_ = -1;
    // WHEN THE ENGINE ASKED TO GO. Everything between this and onShutdown is
    // black screen the player is waiting through, and until it was measured it
    // was assumed to be nothing -- see the note in onShutdown.
    std::chrono::steady_clock::time_point quitAt_{};
    void askShutdown(int code) {
        if (quitAt_.time_since_epoch().count() == 0)
            quitAt_ = std::chrono::steady_clock::now();
        shutdown(code);
    }
    // -- THE RED BUTTON'S AFTERMATH. quitT_ is the collapse, 0 to 1.
    //
    // 1.15 s ONCE, AND IT WAS THE WHOLE WAIT (user 2026-09-20: "can you speed
    // up the time in which the game shuts down ... reduce the time of the black
    // screen on shutdown"). Measured before changing it: everything AFTER the
    // collapse -- Falcor noticing the window should close, the last frame
    // finishing, onShutdown, the exit -- is `171 ms waiting to be called, 0 ms
    // in here`, and that 171 ms is one HEADLESS frame at 3820x1990. In a real
    // session a frame is a sixtieth of a second, so the process side of the
    // quit is already about as fast as it can be and the collapse was all of
    // the rest of it.
    //
    // A TUBE DOES NOT TAKE A SECOND TO GO OUT either, so this is nearer the
    // thing it is imitating as well as nearer what was asked for. Still long
    // enough to read as a collapse rather than a cut.
    //
    // -- ...AND THEN HALF OF THAT WAS TOO MUCH -----------------------
    //
    // (user 2026-09-20: "slow down the ending tv close screen by 50%. or
    //  just restore it to what it was. it was the complete black screen that
    //  I want to be gone quicker, and you succeeded at that.")
    //
    // WHICH IS THE WHOLE LESSON OF THE NOTE ABOVE, READ BACKWARDS. The 1.15
    // was cut because the measurement showed the collapse was all of the
    // wait -- true, and it does not follow that the collapse was the part
    // worth cutting. The black screen AFTER it is dead time; the collapse is
    // the thing the player is watching. Those got shortened together because
    // one number controlled both, and only one of them should have been.
    //
    // 0.9 IS HALF SPEED, which is what "slow down by 50%" says literally --
    // the animation takes twice as long. It stops short of the 1.15 the
    // other half of the sentence offers, because the black screen that
    // followed it is genuinely gone now (TerminateProcess, see shutdown) and
    // the two were only ever judged together.
    static constexpr float kQuitFadeSec = 0.9f;
    bool quitting_ = false;
    float quitT_ = 0.0f;
    // ALL NINE ON -- see kWFDefault in Shared.slang. App::onLoad overwrites
    // every one of them from opt_.waterFlags, so this initialiser and that
    // default cannot drift apart in practice; it is written out here so reading
    // the member says the same thing.
    bool waterTerm_[10] = {true, true, true, true, true, true, true, true, true, true};
    // ---- the console (T) ---------------------------------------------------
    // A command line, the way the browser engine has one. It exists for
    // /locate: the biomes are bands now (see birchWeight in
    // scene/voxelworld.h), so "the birch forest" is somewhere you can be sent.
    // Seconds of wall time since launch, for the wave field only.
    float waveClock_ = 0.0f;
    bool consoleOpen_ = false;
    std::chrono::steady_clock::time_point consoleClosedAt_{};   // the Enter that ran a command -- see app_input
    bool consoleFocus_ = false;          // grab the caret on the frame it opens
    bool consoleCapture_ = false;        // was the mouse captured before it opened
    char consoleBuf_[160] = {0};
    std::string consoleMsg_;             // the last reply, drawn after the box shuts
    double consoleMsgUntil_ = 0.0;       // steady-clock seconds; 0 means nothing to draw
    static constexpr double kConsoleMsgHold = 5.0;  // how long the reply stays up
    static constexpr float kConsoleMsgFade = 1.0f;  // ...of which the last second fades
    // False until the panel has been centred for this opening; see onGuiRender.
    bool menuPlaced_ = false;
    // Where the player last dragged the settings panel, in framebuffer pixels.
    // Negative x means "never opened", which is the only state that centres.
    ImVec2 menuPos_ = ImVec2(-1.0f, -1.0f);
    bool captureBeforeMenu_ = false;
    // NO shotRequested_/shotIndex_ ANY MORE -- the in-game screenshot was
    // removed (user 2026-09-22: "no screenshots"). shotFrames_ stays: it is
    // --shot's and --profile's frame counter, which is a different thing.
    int shotFrames_ = 0;

    // -- the recorder -----------------------------------------------------
    vb::Recorder recorder_;
    int takeIndex_ = 0;
    // HOW MANY TIMES THE RECORDER HAS BEEN ASKED, which is not how many takes
    // there are: it refuses without a display, and it refuses while the last
    // one is still encoding. --rec-test reads it, because "the key never
    // arrived" and "the key arrived and the recorder declined" look identical
    // from outside and only one of them is a binding bug.
    int recAsks_ = 0;
    // The one-off "f9 records" line, and whether it has been spent. See the
    // reload branch in onKeyEvent for why this is raised there of all places.
    double recHintAt_ = -1.0;
    // -- WHAT EACH ROUND IN FLIGHT WAS FIRED AT -- see steerRounds
    struct RoundAim {
        int slot = -1;              // the life slot the crosshair was on, or -1
        float local[3] = {0, 0, 0}; // ...and the point of it, in its own voxel grid
        const char *kind = nullptr; // what it was, so a recycled slot is not chased
    };
    RoundAim roundAim_[kBulletRounds];
    // Each frame before the rounds move: every round aimed at an animal turns
    // onto the point of it the crosshair was on, where that animal is NOW.
    void steerRounds() {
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
    // IS TAB HELD DOWN RIGHT NOW -- the recorder's chord (see onKeyEvent).
    // Asked of Windows, not tracked from key events: a key let go while
    // the window was unfocused never sends its release, and a stuck flag would
    // turn every reload into a recording. (It was caps lock, and there the HELD
    // state mattered, not the toggle light.) tabForTest_ is --rec-test's.
    bool tabForTest_ = false;
    bool tabHeld() const { return tabForTest_ || (GetAsyncKeyState(VK_TAB) & 0x8000) != 0; }
    bool recHintSpent_ = false;
    bool recStarted_ = false;  // --rec has fired; see the scripted take
    // The take that finished most recently, and when, for the on-screen
    // acknowledgement in onGuiRender. Cleared once it has faded.
    vb::Take savedTake_;
    double savedAt_ = 0.0;
    // -- the video editor ---------------------------------------------------
    // Opens on its own when a take finishes (see onTakeSaved). It frees the
    // mouse while it is up and gives it back on close if it took it.
    vb::VideoEditor videoEdit_;
    // THE LIFE'S COLUMN QUESTIONS, ASKED ONCE -- see world/colcache.h. Ticked
    // in onFrameRender; V2_NO_COLCACHE=1 asks the terrain every time (A/B).
    ColumnCache colCache_;
    static bool colCacheOn() {
        static const bool on = std::getenv("V2_NO_COLCACHE") == nullptr;
        return on;
    }
    float lifeGroundM(float x, float z) {
        return colCacheOn() ? colCache_.groundM(world_.terrain, &world_.editStore(), x, z)
                            : walkGroundM(groundWorld(), x, z);
    }
    // The swimmers' water surface, per metre cell -- see bunnies_.waterTop.
    std::unordered_map<long long, float> waterTopCache_;
    double waterTopAtMs_ = 0.0;
    bool lifeWet(float x, float z) { return colCacheOn() ? colCache_.wet(world_.terrain, x, z) : wetColumnAt(x, z); }
    bool lifeSand(float x, float z) { return colCacheOn() ? colCache_.sand(world_.terrain, x, z) : sandAt(x, z); }
    bool captureBeforeEdit_ = false;
    int editStage_ = 0;          // --edit / --edit-test: 0 waiting, 1 open, 2 done
    int editIndex_ = 0;          // v2_edit_NNN.mp4
    int frameIndex_ = 0;         // v2_frame_NNN.png
    static constexpr double kSavedNotice = 6.0;  // seconds the notice lives

    // One entry per displayed frame, in milliseconds. Kept whole rather than
    // reduced online because the interesting statistics are the tail ones, and
    // a running mean and variance cannot answer for a tail.
    std::vector<float> frameMs_, streamMs_;

    float fps_ = 0.0f;
    Streamline sl_;
    // What DLSS-G has actually put on screen. Counted rather than inferred --
    // see the note where they are accumulated.
    uint64_t generatedTotal_ = 0;
    uint64_t presentedTotal_ = 0;
    int generatedThisSecond_ = 0;
    float genFps_ = 0.0f;

    // Streamline is told to reset its history on the first frame and after
    // anything that invalidates reprojection.
    bool slReset_ = true;
    // The sizes frame generation was last DECLARED with, so the options call is
    // made only when they actually change -- see the note where it is issued.
    uint2 slFgDim_{0, 0};
    uint2 slFgOut_{0, 0};
    // ...and the MODE last asked for, so the settings dropdown's change is
    // applied once, on the frame. See app_frame.inl.
    FrameGen slFgAsked_ = FrameGen::Off;
    Neural neural_;
    Nrc nrc_;
    VolFog volfog_;
    Clouds clouds_;
    Atmosphere atmo_;
    Ddgi ddgi_;
    Sharc sharc_;
    Restir restir_;
#if V2_HAS_NRCSDK
    NrcSdk nrcSdk_;
    uint32_t nrcSdkLogTick_ = 0;
#endif
    Cuda cuda_;
    Clusters clusters_;
    Physics physics_;
    Birds birds_;
    // What lives on and in the water -- see render/lake.h. Its own system
    // rather than a branch of the flock: a fish, a pad and a dragonfly share a
    // WATER FIELD and nothing else, where a butterfly shares the meadow's.
    LakeLife lake_;
    // ...and the songbirds in the sky, which are not the perched ones in a
    // different state -- see render/birdflock.h.
    BirdFlock flock2_;
    Eagles eagles_;   // the bald eagles over the birch -- ai/eagles.h
    Bunnies bunnies_;
    Bees bees_;
    Critters critters_;
    // v1's sparks and its death smoke. See render/particles.h.
    Particles particles_;
    SkunkGas gas_;                 // the skunks' puffs and sprays -- see render/gas.h
    double gasHurtAtMs_ = -1e12;   // the gas's last heart of damage -- one per 2 s
    double skunkedAtMs_ = -1e12;   // when the player last walked into the gas -- see drawNoticeGui
    bool skunkedShown_ = false;    // the notice has had its one showing this game
    // ...and what a blow does to a living thing. See render/lifehit.h.
    LifeHits lifeHits_;
    // Whether the last blow on a living thing KILLED it, as against merely
    // landing. strikeLife returns "did the swing spend itself", which is true
    // for a wound too -- and a test that took that for a kill measured a corpse
    // that was never made.
    bool lastKilled_ = false;
    // THE LAST ANIMAL UNDER THE CROSSHAIR, and when -- see kStickyM in ai/lifehit.h.
    int recentAim_ = -1;
    double recentAimMs_ = -1e9;
    // How many pieces the last kill actually threw. For --kill-test: the
    // shatter can be refused (no debris slot, a model loaded without its
    // voxels) and a corpse that simply vanishes looks the same as one that
    // came apart unless somebody counts.
    int lastPieces_ = 0;
    // THE LOADING SCREEN'S HOLD -- see the top of onFrameRender.
    static constexpr double kBootSettleS = 2.0;    // after the ring is in, as the [G] hop
    static constexpr double kBootHoldMaxS = 45.0;  // after the first frame, whatever is left
    bool bootShown_ = false;
    double bootHoldT0_ = -1.0, bootReadyT_ = -1.0;
    // WHERE THE HIVES AND THE BLOOMS ARE, gathered off World::decorNear twice a
    // second rather than per bee per frame -- the same clock and the same
    // reasoning as the perched birds' tree list, and for the same kind of
    // thing: a hive and a flower do not move.
    std::vector<Vec3> banksNear_;
    std::vector<Vec3> hivesNear_, bloomsNear_;
    // THE TOOLS ON THE DECK. Attached to the population rather than owning a
    // second copy of the strips: it edits a BAKE, and the bake is read by the
    // rabbits in the wood -- see render/assetedit.h.
    AssetEdit edit_;

    // Where the wood was when U was pressed -- see the handler.
    Vec3 woodPos_{0, 0, 0};
    bool arcadeLifeHidden_ = false;   // the life bands were switched off for the arcade -- see arcadeLife
    float woodYaw_ = 0.0f, woodPitch_ = 0.0f;
    bool woodFly_ = false;
    std::vector<Solid> perches_;  // trees a songbird may sit in -- see the note at its update
    // Where seeds have to come back out of the ground this frame -- see the
    // till revert. Cleared every tick; empty on all but a handful of them.
    std::vector<Vec3> seedsBack_;
    // The two kit slots a broken wheat plant pays into, or -1 if the art did
    // not load. See the kit block and breakWheat.
    int wheatTool_ = -1, seedsTool_ = -1, steakTool_ = -1;
    // [B] BUILD MODE (2026-10-04) -- see updateBuildHolo and the [B] / Enter /
    // Ctrl+Z keys in onKeyEvent. buildPlacement_ is where the house WOULD
    // stand this frame, the same Placement Enter puts down.
    bool buildMode_ = false;
    bool buildModelSent_ = false;   // the hologram's voxels are on the GPU
    Placement buildPlacement_{};
    // How far the wheel has raised (or lowered) the house off its ground, in
    // voxels (user 2026-10-04: "when Im using the scroll wheel, I want to have
    // the vox model go up and down the y axis"). STATIC, so adding it did not
    // change ForestApp's layout -- it went into a running game by live reload.
    static inline int buildLiftVox_ = 0;
    // WHICH RUNG OF THE ESC LADDER THE NEXT PRESS IS. 0 = free the
    // mouse, 1 = the three balls, 2+ = quit. Counted rather than read
    // off the state, so the presses-to-exit do not depend on where the
    // pointer happened to be -- see the handler in app_input.inl and
    // what inferring it cost ("when I do double esc, it crashed my
    // game"). Reset wherever the ladder is stepped off.
    int escRung_ = 0;
    // ...AND THE TWO FRUIT, which are kit slots on exactly the wheat's terms:
    // loaded at start-up, stowed, and given by picking one in the world.
    int appleTool_ = -1, orangeTool_ = -1;
    // ...AND THE SHAFT YOU WALK OVER. Stowed like the rest until one is
    // recovered -- see the arrow impact.
    int arrowTool_ = -1;
    // The kit slot a deliberate pick is flying in, so the arrival can put it in
    // the hand rather than only in the wheel -- see pickFruit.
    int selectOnArrive_ = -1;
    // ...AND THE ONE THE LEVEL HANDS OVER, or -1 if the art did not load. Not
    // one of the three above: those are paid out by the world and this is paid
    // out by the door on [O]. See the kit block, standInLevel and leaveLevel.
    int rifleTool_ = -1;
    // ...AND THE PISTOL, ONE SLOT ABOVE IT IN THE WHEEL (user 2026-09-18:
    // "when the player scrolls up it selects it"). Handed over and taken back
    // by the same door, for the same reason -- see standInLevel.
    int pistolTool_ = -1;
    // ...AND THE HUNTING RIFLE, the one gun that is the WOOD'S -- in the wheel
    // beside the axe from the start, stowed at the level's door like the rest
    // of the wood's kit (user 2026-09-29).
    int huntTool_ = -1;
    // The lamp you place them with -- see the kit block. Immediately after the
    // rifle in the wheel, which is the whole of "scroll up from the rifle".
    int bulbTool_ = -1;
    // EDGE-TRIGGERED, unlike the swing -- see the bulb block. Cleared while no
    // button is down and consumed by the press, so one click is one lamp.
    bool bulbArmed_ = true;
    // How near a click has to land to take a lamp down. 1.5 m: a bulb is five
    // voxels of glass on a ceiling and asking somebody to hit it exactly is
    // asking them to be precise about something they can barely see.
    static constexpr float kBulbPickM = 1.5f;
    // WHEN THE LAST ROUND WENT OFF, on the sim clock -- the shot clock under
    // --shot-walk, so a scripted burst paces identically to a live one.
    double lastShotMs_ = -1.0e9;
    // -- WHAT IS IN THE MAGAZINE -------------------------------------------
    //
    // (user 2026-09-18: "put a number next to the assault rifle just like the
    // stacked number on hand held items. this is to count the guns ammo. have
    // it start with 20 bullets.")
    //
    // TWENTY, AND IT IS THE USER'S NUMBER -- not a real magazine's 30. Said
    // here as a constant because three places need it and none of them should
    // own it: fireRifle spends it, the reload refills to it, and the badge asks
    // whether it is full.
    //
    // NOT A Tool FIELD, WHICH IS WHERE IT NEARLY WENT. HeldItem::Tool carries
    // `stack`, and an ammo count looks exactly like one more of those -- but
    // `stack` is how many of a thing you are carrying and is saved and restored
    // by snapshotKit as part of the wheel. Rounds in a gun are not a count of
    // guns. Keeping it here also keeps HeldItem free of the idea: that file
    // owns the reload's CLOCK and knows nothing about what it is reloading.
    static constexpr int kRifleMag = 20;
    int rifleAmmo_ = kRifleMag;
    // -- ...AND THE PISTOL'S SIX -------------------------------------------
    //
    // (user 2026-09-18: "there should only be 6 bullets fired until the pistol
    // has to reload.")
    //
    // A SECOND NUMBER RATHER THAN A SHARED ONE, which is the whole of what
    // makes the two guns different to hold: same trigger, same reload key, same
    // badge, and a magazine a third the size. Kept beside the rifle's for the
    // reason that one is not on the Tool -- see above.
    static constexpr int kPistolMag = 6;
    int pistolAmmo_ = kPistolMag;
    // THE HUNTING RIFLE'S FOUR, a bolt gun's internal magazine, and a round
    // every 1.1 s -- the bolt worked between shots. Every round is a kill
    // (see arrowKill's `certain`), so the rate is the whole of its balance.
    static constexpr int kHuntMag = 4;   // four (user 2026-09-29: "make the hunting rifle bullet mag count 4, not 5")
    static constexpr double kHuntIntervalMs = 1100.0;
    // HOW FAR A SHOT IS HEARD by the deer -- see Bunnies::hearShot. Past their
    // own flee sphere by a long way: a rifle is the loudest thing in the wood.
    static constexpr float kShotHeardM = 60.0f;
    int huntAmmo_ = kHuntMag;
    // -- THE LAST RELOAD FRAME --swing-log REPORTED ------------------------
    //
    // (user 2026-09-18: "the reload needs to stay open as it cycles through
    // the bullets.")
    //
    // A CYCLE IS ONLY WRONG IN ITS ORDER, and an order is not something a
    // screenshot can hold: the complaint above is the strip's first frames
    // coming back between rounds, which is four frames out of forty-four and
    // is over in 180 ms. So the log prints the strip frame each time it
    // CHANGES -- once per drawn frame rather than once per engine frame -- and
    // the whole cycle is then one readable column. -2 so the first one prints.
    int lastReloadStrip_ = -2;
    // The wheel as the wood left it -- see standInLevel. Empty while in the
    // wood, which is also what says "there is nothing to put back".
    std::vector<std::pair<bool, int>> woodKit_;
    Bullets bullets_;
    // A PLAIN FRAME COUNTER. It paces the perch query above and salts the
    // chunk hashes; it is not the tracer's tick, which is a sampler seed.
    uint32_t frameTick_ = 0;
    double fpsAccum_ = 0.0;
    int fpsFrames_ = 0;
    uint32_t liveMaxAccum_ = 0;
    int liveDepth_ = 0;
    char clockText_[16] = {0};
    std::string bakeStatus_;
    std::chrono::steady_clock::time_point lastTime_ = std::chrono::steady_clock::now();

