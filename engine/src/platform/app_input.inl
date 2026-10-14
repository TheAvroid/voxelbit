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

    // -----------------------------------------------------------------------
    // A FILE DROPPED ON THE WINDOW from Explorer (user 2026-10-14: "make it where I can drag in a sound file
    // or a video file and layer the video"): into the video editor's timeline when it is up; a video dropped
    // on the game with the editor shut opens the editor on it.
    void onDroppedFile(const std::filesystem::path &path) override;

    #include "platform/app_window.inl"
    #include "world/app_ground.inl"
