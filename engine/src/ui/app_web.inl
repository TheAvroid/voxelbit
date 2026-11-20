// app_web.inl -- ForestApp's members for THE WEB PANEL (ui/app_web.cpp; platform/webpanel.h). Included inside the class.

    // -- A BROWSER OVER THE GAME (user 2026-10-31: "I want to import chromium into the game engine ... go to websites ..
    //    what about creating apps?" -> a full-screen panel, run.bat only) ---------------------------------------------
    // /web [url] or F6 opens it (not in the players' build); F6 or Esc closes it. While it is up the mouse and the keys
    // are the page's, the walk stands still, and the page is drawn over the frame under a thin bar (back, forward,
    // reload, the address, close).
    std::unique_ptr<v2::WebPanel> web_;
    bool webOpen_ = false;
    Falcor::ref<Falcor::Texture> webTex_;
    int webTexW_ = 0, webTexH_ = 0;
    std::vector<uint8_t> webPx_;
    char webAddr_[2048] = {};
    bool webAddrEditing_ = false;
    // ...IN THE WORLD, IN FRONT OF YOU (user 2026-10-31: "can you put the web/youtube inside the game the same way the text
    // above the bots head is. open it that way in front of the player"): opened, the page hangs where you were looking,
    // webAt_ its middle, webRight_ / webUp_ its axes, webW_ x webH_ metres -- the world goes on round it. FOCUSED it has the
    // cursor and the keys (the world held still behind it); Esc or a click off it lets go and you walk, the page still up
    // where it was; a click on it with the crosshair takes it again; F6 puts it away.
    bool webFocus_ = false;
    Vec3 webAt_{0, 0, 0}, webRight_{1, 0, 0}, webUp_{0, 1, 0};
    float webW_ = 1.6f, webH_ = 0.9f;
    float webFrameX_ = 0.0f, webFrameY_ = 0.0f, webOuterR_ = 0.0f, webInnerR_ = 0.0f;   // the window round it, metres
    // ...AND INTO A RECORDING (user 2026-10-31: "when in recording make sure you also record youtube and the web"): the
    // recorder reads the frame before the interface, so the window is drawn again onto its copy (WebRec.ps.slang)
    Falcor::ref<Falcor::FullScreenPass> webRecPass_;
    Falcor::ref<Falcor::Sampler> webSampler_;
    void drawWebRec(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target, bool onScreen = false);   // (onScreen: the window in the frame, behind the hand)
    V6Camera webCam_{};   // this frame's camera (app_frame), to put the page on the screen
    bool webCamOk_ = false;
    void placeWeb();
    void focusWeb(bool on);
    bool webOnScreen(const Vec3 &p, float fbW, float fbH, ImVec2 *s) const;
    bool webHit(const Vec3 &o, const Vec3 &d, float *u, float *v, float *dist) const;
    float webBarH_ = 0.0f;   // the bar's height in pixels (this frame's) -- the page starts under it
    std::string webCommand(const std::string &rawArg);
    void openWeb(const std::string &url);
    void closeWeb();
    void drawWebPanel();
    bool webKey(const KeyboardEvent &e);   // true: the key was the page's
    bool webMouse(const MouseEvent &e);
    void shutdownWeb();
