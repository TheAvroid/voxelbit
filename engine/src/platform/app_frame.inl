// app_frame.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: onFrameRender: the per-frame loop
// -----------------------------------------------------------------------------
    void onFrameRender(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) override;
#if V2_LIVE
    // THE LIVE BUILD'S FOUR WAYS IN ARE GUARDED (2026-10-08): onFrameRender,
    // onGuiRender, onKeyEvent and onMouseEvent each run their body (these) under
    // v2::liveGuardedCall, so a crash in reloaded code undoes that reload and the
    // game goes on -- see platform/livereload.h. Plain member functions: they add
    // nothing to the class's layout.
    void frameBody(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target);
    void guiBody(Gui *pGui);
    bool keyBody(const KeyboardEvent &e);
    bool mouseBody(const MouseEvent &e);
    // Ctrl+F8 / /restart: where you are to build-live\resume.txt, then exit 75
    // (run.bat rebuilds and comes back here)
    void liveRestart();
#endif

    #include "ui/app_gui.inl"
