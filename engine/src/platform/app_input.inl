// app_input.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: keyboard and mouse events
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    bool onKeyEvent(const KeyboardEvent &e) override;

    // -----------------------------------------------------------------------
    bool onMouseEvent(const MouseEvent &e) override;

    #include "platform/app_window.inl"
    #include "world/app_ground.inl"
