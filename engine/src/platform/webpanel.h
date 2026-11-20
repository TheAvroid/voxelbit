// ---------------------------------------------------------------------------
// webpanel.h -- A WEB BROWSER IN THE GAME (user 2026-10-31: "I want to import chromium into the game engine. I can pull up
// google/internet... and go to websites.. what about creating apps?" -> a full-screen panel, run.bat only).
//
// Chromium through CEF (the Chromium Embedded Framework, BSD -- external/cef), rendered OFF SCREEN: each painted frame is
// a BGRA buffer the app uploads to a texture and draws over the game (ui/app_web.cpp); the mouse and the keys go back in.
// CEF runs its own UI thread (multi-threaded message loop) and its helper processes are voxelbit-web.exe (websub.cpp).
// Built only when external/cef is there (V2_HAS_CEF, CMakeLists); without it every call is a no-op and available() false.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace v2 {

class WebPanel {
  public:
    WebPanel();
    ~WebPanel();
    static bool available();   // built with CEF

    // CEF up (once): `exeDir` holds libcef.dll, its resources and voxelbit-web.exe; `cacheDir` the profile (cookies,
    // logins). False if it could not start -- the reason in error().
    bool start(const std::string &exeDir, const std::string &cacheDir);
    bool started() const;
    const std::string &error() const;

    // the one browser: made the first time, at this size in pixels
    void open(const std::string &url, int w, int h);
    bool hasBrowser() const;
    void resize(int w, int h);
    void setScale(float s);   // device pixels a CSS pixel (the game's UI scale: a page reads at its normal size)
    void navigate(const std::string &url);
    void back();
    void forward();
    void reload();
    void setAway(bool away);   // closed: the page's media paused, muted, hidden -- false: back (ForestApp::closeWeb / openWeb)
    std::string url() const;
    std::string title() const;
    bool loading() const;
    bool typingField() const;   // a text field of the page has the keys (else W A S D are the walk's -- ui/app_web.cpp)

    // input, in the page's own pixels; mods = WebPanel::kShift | kCtrl | kAlt
    static constexpr uint32_t kShift = 1, kCtrl = 2, kAlt = 4;
    void mouseMove(int x, int y, uint32_t mods);
    void mouseButton(int x, int y, int button, bool up, uint32_t mods);   // 0 left, 1 middle, 2 right
    void mouseWheel(int x, int y, int dx, int dy, uint32_t mods);
    void mouseLeave();
    void key(int vk, bool up, uint32_t mods);   // a Windows virtual key
    void character(uint32_t codepoint, uint32_t mods);
    void focus(bool on);

    // WHAT CHANGED since the last take (user 2026-10-31: "the latency is also really bad"): the frame's size (fw x fh) and
    // the one rectangle (x, y, rw x rh) round everything painted since, its BGRA rows packed into `bgra`. A new size is
    // the whole frame. False: nothing new.
    bool takeDirty(std::vector<uint8_t> *bgra, int *x, int *y, int *rw, int *rh, int *fw, int *fh);

    void shutdown();   // the browser closed and CEF down (onShutdown)

  private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace v2
