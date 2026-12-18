// app_capture.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: mouse capture, look, and processInput
// -----------------------------------------------------------------------------
    void setWaterPanelOpen(bool on);
    void drawLPanel(Gui *pGui, float fbW, float fbH);   // [L]'s card (ui/app_gui.cpp)

    // -----------------------------------------------------------------------
    // THE VIDEO EDITOR. Opened by onTakeSaved (or --edit); modal while it is
    // up -- the game keeps running behind it but gets no keys, no clicks and
    // no walking. The mouse is handed over on open and taken back on close
    // only if it was ours, the water panel's rule.
    // -----------------------------------------------------------------------
    void openVideoEditor(const vb::Take &take) {
        if (!videoEdit_.load(take)) return;
        if (consoleOpen_) setConsoleOpen(false);
        if (menuOpen_) setMenuOpen(false);
        if (waterPanelOpen_) setWaterPanelOpen(false);
        captureBeforeEdit_ = looking_;
        if (looking_) setCapture(false);
        holdLook_ = false;
    }

    void closeVideoEditor() {
        videoEdit_.close();
        if (captureBeforeEdit_) {
            setCapture(true);
            captureBeforeEdit_ = false;
        }
    }

    // Every key while the editor is up. Consumed, all of them: a key that fell
    // through would walk, reload or open a panel behind a modal.
    bool editorKey(const KeyboardEvent &e);

    void setMenuOpen(bool on);

    // -----------------------------------------------------------------------
    // Mouse capture, by hand.
    //
    // The one piece of the old viewer the framework does not replace. Falcor's
    // Window keeps its GLFW handle private and exposes no cursor mode, so the
    // capture is done through Win32 on the HWND it does expose: hide the
    // cursor, and warp it back to the centre after every move so it can never
    // reach an edge. The delta is measured against that centre, which is also
    // why there is no first-move special case here -- the cursor is always
    // already where the last warp put it.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // A CROSS, NOT AN ARROW, WHILE A MENU HAS THE MOUSE (user 2026-09-29:
    // "make the cursor when holding g a cross. same thing for the settings
    // menu").
    //
    // GLFW answers every WM_SETCURSOR itself -- the arrow, on each mouse move
    // -- so a SetCursor from here would be undone the next time the pointer
    // moved. Falcor keeps the GLFW handle (and so glfwSetCursor) private; the
    // HWND is what it gives us, so the window's procedure is SUBCLASSED, once,
    // and a client-area WM_SETCURSOR is answered with the cross while
    // gMenuCross is set. Everything else goes straight through to GLFW.
    // -----------------------------------------------------------------------
    static inline std::atomic<bool> gMenuCross{false};
    // ...AND NO POINTER AT ALL while the T box is open (user 2026-10-19: "remove the cursor from the screen when the
    // text box is open") -- the box frees the mouse so the look does not turn under the typing, which used to bring up
    // the arrow; answered the same way, with no cursor
    static inline std::atomic<bool> gHideCursor{false};
    static inline WNDPROC gGlfwProc = nullptr;
    // ...A RING, AND A FILLED DISC OVER A THING YOU CAN CLICK (user 2026-11-19: "when hovering over something... change the
    // cross cursor to the square", then: "redo the cursor to be a circle instead of a cross. when its hovering over
    // something. fill the circle in. make the cursor have the same color/transparency as the cursor in earth.bat"): the
    // game's crosshair is no colour -- it INVERTS what is under it (Crosshair.ps.slang, 1 - backdrop) -- and a Windows
    // cursor can do just that: AND 1 / XOR 1 is the screen inverted (AND 1 / XOR 0 the screen as it is). So the pointer
    // over a menu is a ring of the crosshair's own 4 px line, 24 px across, and over the settings panel's buttons,
    // sliders, switches and rows (gMenuSquare, from ui/app_gui.cpp's gPanelHover) the same disc filled. Each made once
    static inline std::atomic<bool> gMenuSquare{false};   // (the name kept: "the pointer is on a clickable thing")
    // (both in app_capture.cpp -- out of this header, so a change to the pointer reloads under blink: a header change
    //  recompiles videoedit.cpp, whose thread_locals blink cannot add to a running game)
    static HCURSOR menuRingCursor(bool filled);
    static LRESULT CALLBACK crossProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    // Once a frame: is a menu up with the mouse free? The first call hooks the
    // window; a change is applied at once, not on the next mouse move.
    void updateMenuCursor();

    void setCapture(bool on);

    // -----------------------------------------------------------------------
    // THE POINTER GOES BACK THE MOMENT THIS IS NOT THE WINDOW IN FRONT.
    //
    // Reported 2026-09-13: "when the user goes to discord and the discord
    // screen pops up, the game still has my mouse."
    //
    // Nothing in the capture noticed the window had gone to the back. `looking_`
    // stayed true, so every frame afterwards applyMouseLook WARPED THE CURSOR
    // back to the middle of this window -- across whatever the user was trying
    // to click in -- and the cursor stayed hidden, because ShowCursor's count is
    // per PROCESS and does not care which window has focus. Two separate ways of
    // holding a mouse that is not ours, and an alt-tab breaks neither.
    //
    // GetForegroundWindow, NOT GetActiveWindow: active is per thread and stays
    // set on our own window while another process is in front, which is exactly
    // the state being fixed. GA_ROOTOWNER keeps a dialog of our own as ours.
    //
    // THIS IS ALSO WHAT MAKES THE BLUE BUTTON WORK. The pause room opens Discord
    // with ShellExecute and then goes on rendering; the room is the one place in
    // this program that TAKES the cursor rather than handing it back, so without
    // this the button summoned a window the mouse could not reach.
    //
    // holdLook_ goes with it: right-button hold-to-look ends on a button-up that
    // a window without focus is never sent, and a flag left set there is a view
    // that keeps turning after the hand has gone.
    //
    // The way back in is unchanged and is the one a game uses -- click the
    // window. See the ButtonDown handler, which re-takes the cursor and disarms
    // the swing, so the click that returns is not also an axe blow.
    // -----------------------------------------------------------------------
    void releaseMouseOffFocus() {
        if (!looking_ || !getWindow()) return;
        HWND hwnd = (HWND)getWindow()->getApiHandle();
        const HWND fg = ::GetForegroundWindow();
        const bool ours = fg && (fg == hwnd || ::GetAncestor(fg, GA_ROOTOWNER) == hwnd);
        // (...NOR HIDDEN -- user 2026-12-18: "my mouse is sometimes stuck?": the voxelbit window hides its docked game (another
        //  tab, the preload) without taking its focus first; in front but unseen, it held the cursor on its middle)
        if (ours && !::IsIconic(hwnd) && ::IsWindowVisible(hwnd)) return;
        setCapture(false);
        holdLook_ = false;
    }

    void centreCursor() {
        if (!getWindow()) return;
        HWND hwnd = (HWND)getWindow()->getApiHandle();
        RECT rc{};
        if (!::GetClientRect(hwnd, &rc)) return;
        POINT c{(rc.right - rc.left) / 2, (rc.bottom - rc.top) / 2};
        ::ClientToScreen(hwnd, &c);
        ::SetCursorPos(c.x, c.y);
    }

    // The mouse look, polled rather than driven from the move event: warping
    // the cursor generates a move event of its own, and acting on those spins
    // the camera by exactly the amount the warp undid.
    // POLLED ONCE A FRAME, not driven by mouse events -- so dt here is the
    // frame time, and the drain at the bottom is frame-rate independent.
    //
    // It no longer returns early when the mouse has not moved: with weight on
    // the view there is still a turn to finish after the hand has stopped, and
    // an early return would freeze it mid-glide.
    // -----------------------------------------------------------------------
    // Mouse look. Pixels off the centre, times degrees per pixel, this frame.
    //
    // RAW, AND THAT IS THE FEATURE (user, 2026-09-06). What was here measured
    // the pointer's SPEED off the event clock, ran it through a gain curve, put
    // the result into a buffer of owed degrees, and drained a fixed fraction of
    // that buffer per frame. Every part of it was defensible on its own terms
    // and the sum of them was a camera that did not go where the hand put it:
    // the same wrist movement turned different amounts depending on how fast it
    // was made, and the turn carried on after the hand had stopped.
    //
    // WHAT IS LEFT IS THE WHOLE OF IT. Two multiplies. The pointer is warped
    // back to the centre of the client area every time it is read, so `rx`/`ry`
    // are the pixels moved since the last read -- there is no accumulator to
    // spend and nothing to tune but `sensitivity`.
    //
    // NOT SCALED BY THE FIELD OF VIEW, deliberately, and this is the one piece
    // of the old function worth keeping. A narrow field does make the same
    // wrist movement cover more of the frame -- that is what a narrow field IS,
    // and it is the reason a scope is harder to aim with than iron sights.
    // Compensating for it would defeat the one thing the setting is good for,
    // which is looking closely at something without also having to hold still.
    // -----------------------------------------------------------------------
    bool applyMouseLook();
    // FRAME WARP'S LATE LOOK (render/framewarp.h, dev only): what applyMouseLook WOULD turn the view by if it ran now,
    // in degrees -- the mouse moved since this frame's look was taken -- WITHOUT moving the cursor or the view. The
    // next frame's applyMouseLook takes the same movement, so the warp and the next real frame agree. First person
    // only; false when there is nothing to add (not looking, a drag, the cinema, another view).
    bool peekMouseLook(float *dYawDeg, float *dPitchDeg);

    // -----------------------------------------------------------------------
    // AN ARROW LEAVES THE BOW.
    //
    // The velocity is the JS engine's: ARROW_V is twice its thrown profile --
    // "a bow beats an arm, and the flatter arc is the point of it" -- and the
    // up-kick with it, both scaled by how far the bow was pulled. In its units
    // those are 480 and 18 voxels a second; here they are metres, which is the
    // same numbers over ten.
    //
    // WHERE IT STARTS IS THE BOW, and getting that wrong is what made the
    // arrow appear to vanish and be replaced (user 2026-09-07: "the arrow
    // disappears when its being fired").
    //
    // The nocked arrow is off to the right and down, wherever the hand holds
    // the bow. This used to spawn the shaft straight down the VIEW instead --
    // dead centre -- so on release the arrow you were looking at blinked out
    // and a different one appeared somewhere else. Two arrows, visibly.
    //
    // The JS engine's launchThrown has the answer and its note is the whole
    // idea: the viewmodel sits too close to the lens to spawn a full-size shaft
    // at, so take the bow's OWN sideways and vertical offset and carry it out
    // along the view to where an arrow can be drawn. The launch point then lies
    // on the RAY FROM THE EYE THROUGH THE BOW, which is the line the nocked
    // arrow is already on -- so the shaft leaves exactly where the arrow was,
    // just further down the same line, and the swap is invisible.
    //
    // ...and it must still go WHERE YOU AIMED. Leaving from a point to the side
    // of the eye means firing straight down the view sends the shaft along a
    // parallel line that never crosses the crosshair, so it is aimed at a
    // distant point ON the sight line and converges onto it within a few
    // metres, the way a real bow sight does.
    // -----------------------------------------------------------------------
    // Returns whether a shaft actually left, which is what the whoosh hangs
    // off -- see the call site.
    bool loose(float draw);

    // -----------------------------------------------------------------------
    bool processInput(float dt);

    // -----------------------------------------------------------------------
    // Render one frame offline and write it.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // Does the demodulation actually invert?
    //
    // The identity under test is the one Remodulate.cs.slang is written to
    // satisfy:
    //
    //     emission + albedo * (diffuse/albedo) + specAlbedo * (specular/specAlbedo)
    //         == the composited radiance the same path trace produced
    //
    // ONE SAMPLE, deliberately. The split channels hold this frame's sample
    // while gColor holds the accumulated MEAN, so the two are only comparable
    // when the mean is over a single sample. That is not a weaker test -- the
    // identity is per-sample, and averaging would only hide a violation.
    //
    // Pixels whose albedo fell under the epsilon floor are counted separately
    // rather than failed: there the division is deliberately not invertible,
    // and both sides come back black because the near-zero albedo multiplies
    // straight back in. Reporting them is how you tell "the floor did its job"
    // from "the split is broken".
    // -----------------------------------------------------------------------
    void checkDemodulation(Falcor::RenderContext *ctx);

