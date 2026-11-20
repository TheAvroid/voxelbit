// app_hud.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: fonts, crosshair, hitch/profile/help printing
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // v2's look, pushed for the life of one panel and popped after it.
    //
    // A guard object rather than a pair of calls, because ImGui's style stack
    // is strictly balanced and an early return between a push and its pop
    // corrupts every panel drawn afterwards -- silently, and not necessarily
    // this frame.
    // -----------------------------------------------------------------------
    // v2's rule for how big the text is: proportional to the window, and
    // stopped at both ends -- below twelve pixels Consolas stops being legible
    // over a moving render, and above twenty-four a settings panel starts
    // reading as a poster.
    static float v2FontPx(float fbH) { return clampf(fbH / 64.0f, 12.0f, 24.0f); }

    // -----------------------------------------------------------------------
    // THE PIXEL FONT, and the one number that decides whether it looks like one
    // -----------------------------------------------------------------------
    //
    // 3x3-pixel.otf is drawn on a 128-unit grid inside a 640-unit em: five
    // cells to a capital, four to an x-height, six to an advance, and every
    // outline coordinate in the file a multiple of 128. So there is exactly
    // one thing that can go wrong with it, and it is the thing that goes wrong
    // with every pixel font -- a cell that does not land on a whole number of
    // screen pixels is a cell rendered as a grey smear, and a face made
    // entirely of squares has nothing else to look at.
    //
    // ImGui rasterises at SizePixels / (ascent - descent), and this face's
    // ascent and descent are 1024 and -256, so the divisor is 1280 and one
    // 128-unit cell lands at SizePixels/10 screen pixels. ONLY MULTIPLES OF
    // TEN ARE WHOLE CELLS. This quantises to them, and nothing downstream is
    // allowed to scale the result -- see the note on scale in styleV2.
    static float px3Px(float fbH);

    ImFont *px3_ = nullptr;    // the face at px3Size_, or null for Consolas
    ImFont *yFont_ = nullptr;  // [Y]'s face: the website's Download button's -- Jost Medium, capitals, tracked (bakePx3)
    ImFont *yBigFont_ = nullptr;   // ...the same face made BIG, for words drawn large (the zombie rounds' banner, game over)
    float px3Size_ = 0.0f;
    bool px3Failed_ = false;

    // Bakes the pixel font for this framebuffer and says whether it just did.
    //
    // WHY THIS RUNS INSIDE A FRAME, which is the one thing ImGui asks you not
    // to do to a font atlas: Falcor keeps its Gui private to SampleApp and
    // hands it out nowhere but onGuiRender, so this is the only place that can
    // reach addFont at all. The atlas is marked Locked between NewFrame and
    // Render to catch exactly this, so the lock comes off for the length of
    // the call and goes back on -- and the caller draws NOTHING on a frame
    // that baked, because rebuilding the atlas moves the white-pixel texel
    // that NewFrame had already cached for every filled rectangle. A frame
    // without a readout is invisible; a frame of panels filled with a piece of
    // a letter is not.
    //
    // Falcor rebuilds and re-uploads the atlas texture inside addFont and
    // nowhere else, which is why that call is here: it IS the upload. The copy
    // it loads for itself is at a hardcoded 14 px -- an eighth of a cell, and
    // unusable -- and is never drawn with. It is registered under the name
    // anyway so that a stray setActiveFont("px3") finds something, Falcor's
    // own dereferencing its iterator whether or not the lookup succeeded.
    bool bakePx3(Gui *gui, float fbH);

    // The pixel font for the length of a window's contents.
    //
    // DECLARED AFTER THE WINDOW IT APPLIES TO, always: Falcor pushes its own
    // active font INSIDE Gui::Window -- pushWindow does it after Begin -- so a
    // push made before the window is the one that loses. Being destroyed
    // before the window is what then keeps the two pushes balanced.
    struct px3Font {
        bool on;
        px3Font(ImFont *f) : on(f != nullptr) {
            if (on) ImGui::PushFont(f);
        }
        ~px3Font() {
            if (on) ImGui::PopFont();
        }
    };

    struct styleV2 {
        Gui *gui;
        // What the windows have to pass to SetWindowFontScale to land on
        // v2FontPx. Falcor loads its fonts at fourteen points times whatever
        // the display scaling is, so the number is not knowable up front --
        // unless the pixel font is on, in which case it is one and the reason
        // is below.
        float scale = 1.0f;

        styleV2(Gui *g, ImFont *px, float veil, float fbH) : gui(g) {
            const float target = v2FontPx(fbH);
            if (px) {
                // ONE, AND IT IS THE WHOLE POINT. The pixel font is baked at
                // the size it is drawn at (px3Px), so there is nothing left to
                // scale -- and scaling is precisely what would undo it, since
                // ImGui resamples the atlas bilinearly and even an exact
                // doubling lands every destination pixel between two texels
                // and hands back a grey edge on every square. The window still
                // has to be TOLD one: SetWindowFontScale is remembered per
                // window, and these windows outlive a change of face.
                scale = 1.0f;
            } else {
                // The same fixed-pitch face v2 asked GDI for. Falcor registers
                // it at startup; it only has to be switched on.
                gui->setActiveFont("monospace");
                scale = target / maxf(1.0f, ImGui::GetFontSize());
                font_ = true;
            }

            ImGuiStyle &st = ImGui::GetStyle();
            saved_ = st;
            // In proportion to the text, clamped at both ends -- see the note
            // above the palette.
            const float r = clampf(target, 10.0f, 22.0f);
            st.WindowRounding = r;
            // -- PILLS AND CIRCLES ------------------------------------
            //
            // (user 2026-09-20: "make the slider boxes a pill shape. make the
            //  slider handles a circle. the circle expands when the cursor
            //  hovers.")
            //
            // A BIG NUMBER, NOT A COMPUTED ONE. ImGui clamps a rounding to
            // half the shorter side of the rect it is drawing, so anything
            // past that IS the stadium -- and the trough's height is the font
            // plus the frame padding, which this struct is in the middle of
            // deciding. Asking for more than can be used is exact and needs no
            // number this code does not have yet.
            st.FrameRounding = 64.0f;
            st.GrabRounding = 64.0f;
            // SIXTEEN, UP FROM EIGHT. The original was deliberately thin, and
            // the reasoning still holds -- ImGui centres a slider's value in its
            // trough and draws the grab wherever the value sits, so a wide grab
            // spends part of its travel parked on the number it is there to set.
            //
            // What changed is the trough. The sliders are three times longer
            // now, so the grab covers a third of the fraction of the row it used
            // to, and the number is legible past it again. A thicker handle on a
            // longer bar is easier to catch with the mouse and no harder to read
            // around, which was the only thing the thin one was buying.
            // ...AND A CIRCLE IS A SQUARE THAT HAS BEEN ROUNDED TO DEATH.
            // The grab is as tall as the trough and GrabMinSize is its WIDTH,
            // so the width has to equal the height or the rounding gives a
            // stadium lying on its side. The trough is one line of text plus
            // the frame padding top and bottom, which is what this is.
            //
            // Sixteen was the old value and the note it replaces still holds
            // for why a grab should not be WIDER than it needs to be: ImGui
            // centres the value in the trough and draws the grab wherever the
            // value sits, so a wide grab parks on the number it is there to
            // set. A circle is the smallest shape that reads as a handle.
            st.GrabMinSize = ImGui::GetTextLineHeight() + st.FramePadding.y * 2.0f;
            st.WindowPadding = ImVec2(16.0f, 14.0f);
            st.ItemSpacing = ImVec2(8.0f, 6.0f);
            st.WindowBorderSize = 0.0f;

            ImVec4 panel = ui::kPanel();
            panel.w *= veil;
            ImGui::PushStyleColor(ImGuiCol_WindowBg, panel);
            ImGui::PushStyleColor(ImGuiCol_TitleBg, panel);
            ImGui::PushStyleColor(ImGuiCol_TitleBgActive, panel);
            ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, panel);
            ImGui::PushStyleColor(ImGuiCol_Text, ui::kText());
            ImGui::PushStyleColor(ImGuiCol_TextDisabled, ui::kDim());
            // The selection bar, which in v2 was the highlight behind the row
            // the cursor was on. Here it is the trough and fill of the sliders,
            // which are the rows.
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ui::kBar());
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ui::rgb(52, 70, 94));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ui::rgb(52, 70, 94));
            // -- THE GAME'S COLOURS, NOT A DEVELOPER'S ------------------
            //
            // (user 2026-09-20: "remember that the games colors are light green
            //  and red. with gold accents".)
            //
            // These were CYAN -- ui::kHot, which is a fine colour for a live
            // value and belongs to nothing in this wood. The thing you grab and
            // the tick you set are the wood's green now, and the ACTIVE state
            // is the gold: green says "this is a control", gold says "you are
            // touching it". That is the accent doing a job rather than being a
            // third colour sprinkled about.
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, ui::kGreen());
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, ui::kGold());
            ImGui::PushStyleColor(ImGuiCol_CheckMark, ui::kGreen());
            ImGui::PushStyleColor(ImGuiCol_Button, ui::kBar());
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::kGreenDim(0.55f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ui::kGold());
            ImGui::PushStyleColor(ImGuiCol_Header, ui::kBar());
            ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ui::kGreenDim(0.45f));
            ImGui::PushStyleColor(ImGuiCol_HeaderActive, ui::kGreenDim(0.65f));
            ImGui::PushStyleColor(ImGuiCol_Separator, ui::rgb(58, 70, 88));
            ImGui::PushStyleColor(ImGuiCol_PopupBg, ui::kPanel());
            colors_ = 19;
        }
        ~styleV2() {
            ImGui::PopStyleColor(colors_);
            ImGui::GetStyle() = saved_;
            if (font_) gui->setActiveFont("");
        }
        ImGuiStyle saved_;
        int colors_ = 0;
        bool font_ = false;  // whether the ctor moved Falcor's active font
    };

    // -----------------------------------------------------------------------
    // The crosshair.
    //
    // WHITE THROUGH A BLEND OF OneMinusDstColor, which is `1 * (1 - dst)` --
    // the frame under the mark, inverted. v2 reached the same pixels through
    // glLogicOp(GL_XOR) against white, because on eight-bit channels XOR with
    // white is a bitwise NOT; the fixed-function pipeline had no difference
    // blend and glBlendEquation needed an extension loader it did not have.
    // Here the ordinary blender does it, and the shader never has to read the
    // target it is writing to. See shaders/Crosshair.ps.slang.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE TWO BARS, AND THE END OF THE RUN.
    //
    // Both are FullScreenPasses over the window, made the way makeCrosshair
    // makes its own -- but with an ORDINARY alpha blend rather than the
    // crosshair's invert. The crosshair inverts because it must be visible
    // against any backdrop; these two are colours that mean something (v1's
    // reds and its badge gold) and inverting them would turn a red screen
    // green over a green wood.
    // -----------------------------------------------------------------------
    // The blend those two and the notice all want, in one place rather than
    // three copies of nine lines.
    static Falcor::ref<Falcor::BlendState> alphaBlendState();

    void makeVitalsPasses() {
        const auto blend = alphaBlendState();
        vitalsPass_ = Falcor::FullScreenPass::create(getDevice(), "v1/shaders/Vitals.ps.slang");
        vitalsPass_->getState()->setBlendState(blend);
        gameOver_ = Falcor::FullScreenPass::create(getDevice(), "v1/shaders/GameOver.ps.slang");
        gameOver_->getState()->setBlendState(blend);
    }

    void drawVitals(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target);

    void drawGameOver(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target);

    // =======================================================================
    // THE NOTICE: a hint that teaches one key, and v1's discovery banner.
    // =======================================================================
    //
    // (user 2026-09-20: "after 10 seconds of initially spawning in, display on
    //  their screen in the middle of the screen. press g to respawn ... after
    //  the text blinking for 5 seconds, it shuts off forever. this only happens
    //  on the first spawn in." -- and "can you import the achievment get from
    //  v1 when firing the bow. it should say discovery then projectile while
    //  playing the discovery 8bit jingle.")
    //
    // ONE PASS, EXECUTED TWICE. Both are lines of text over the frame and both
    // are shaders/Notice.ps.slang, but the banner wants two lines and the hint
    // wants one, so rather than rank them they each get their own execute with
    // their own constants. The pass carries no state and discards every pixel
    // that is not a lit cell, so a second run over a screen with nothing on it
    // costs a full-screen discard and nothing else -- which buys the case where
    // a discovery is earned during the hint's five seconds and both should
    // stand. Ranking them would have silently eaten one, and the hint has
    // exactly one chance to be seen.
    // -----------------------------------------------------------------------

    static constexpr double kHintDelayMs = 10000.0;   // after the FIRST spawn
    static constexpr double kHintBlinkMs = 750.0;     // one blink: 500 on, 250 off
    // -- COUNTED IN BLINKS, NOT IN SECONDS ------------------------------
    //
    // (user 2026-09-21: "have the press g to respawn text only blink 5
    //  times. not 7".)
    //
    // THE ORIGINAL ASK WAS FIVE SECONDS and this held 5000 ms, which at a
    // 750 ms blink is six and two thirds -- so what anybody actually
    // COUNTED was seven, the last one cut short. Seconds and blinks are not
    // the same unit and the screen only shows one of them.
    //
    // So the blink count is the constant now and the duration falls out of
    // it. A change to kHintBlinkMs keeps the count it was set to rather than
    // silently re-dividing into a fixed five seconds.
    static constexpr int kHintBlinks = 5;
    static constexpr double kHintShowMs = kHintBlinks * kHintBlinkMs;
    static constexpr double kHintBlinkOnMs = 500.0;
    static constexpr double kHintRampMs = 80.0;       // the edges of a blink
    static constexpr double kHintTailMs = 300.0;      // and how it stops
    // v1's own two numbers: achHideT is now + 5200, over a 0.9 s CSS transition
    // at both ends (#achv { transition: opacity 0.9s ease }).
    static constexpr double kAchHoldMs = 5200.0;
    static constexpr double kAchFadeMs = 900.0;
    // How far the banner sits above where it used to -- see its use. TWENTY
    // AND THEN TWENTY MORE (user 2026-09-20: "move the discovery banner up
    // another 20 pixels"), AND TWENTY AGAIN (2026-09-27: "can you move the
    // acheivement get 20 pixels up"), which is why this is one constant and not a number
    // written into the line: the next nudge is one edit in one place.
    static constexpr float kNoticeRaiseP = 60.0f;
    // How big the discovery banner is against the size it was authored at.
    // See its use for why one factor rather than four edited numbers.
    static constexpr float kBannerScale = 0.75f;

    // #ffd76a. v1 uses this one gold for the banner's "discovery", the menu
    // button hover and the watermark, and its own note says why there is only
    // one: "two golds a few hex apart read as a mistake rather than a choice".
    static float3 badgeGold() { return float3(1.0f, 0.843f, 0.416f); }
    // ...and the same colour for the interface, which speaks ImVec4.
    static inline const ImVec4 kBadgeGold{1.0f, 0.843f, 0.416f, 1.0f};


    // =======================================================================
    // THE NOTICE, IN THE GAME'S OWN HAND.
    // =======================================================================
    //
    // (user 2026-09-20: "you seem to be using a different pixel text for the
    //  discovery text. make sure the discovery text matches the rest of the
    //  games text. the 3x3 font text file.")
    //
    // IT WAS A SHADER, AND THAT WAS THE MISTAKE. The banner and the hint were
    // lettered with ui/holotext.h -- the 5 x 6 bitmap the SIGNS IN THE WORLD
    // are drawn with -- because they are drawn over the traced frame and that
    // font needs no atlas. It is the right face for text the tracer draws and
    // the wrong one for text the INTERFACE draws, and the discovery banner is
    // interface: the console, the settings panel, the coords readout and the
    // watermark are all 3x3-pixel.otf, so the banner was the one thing on
    // screen in a different alphabet.
    //
    // So it is an ImGui overlay now, with px3_ pushed, exactly like the console
    // reply a few lines up -- same face, same baking, same scaling rule. The
    // timing, the blink, the fades and the gold key are unchanged; only the
    // thing that draws the glyphs moved.
    //
    // STILL OUT OF THE RECORDING. The recorder reads the tracer's display
    // texture, and everything ImGui draws lands on the window afterwards --
    // the same reason the console and the crosshair never appear in a take.
    // -----------------------------------------------------------------------
    void drawNoticeGui(Gui *pGui);

    // -- THE MAP (user 2026-10-24: "create a map in the top right of the screen. make it a circle map. have it show
    //    the entire map. let me toggle with the m keybind" + "draw hologram lines on the map ... a blue voxel square
    //    thats a hologram on the map indicating 40km on the original map") -----------------------------------------
    // The whole streamed block, baked ONCE off its DEM tiles on a worker (elevation tint, hillshade, the lakes) into a
    // kMapPx square that reaches past the data to the circle round it -- so the circle holds every corner of the map;
    // drawn each frame in the top right with where you are and which way you face, and the old 40 km map's bounds
    // as a hologram square of blue voxels. [M] toggles it (listed as "m = map" among the dev keys); run.bat / developer.bat only.
    // ...OFF (user 2026-10-25: "instead of the map in the right corner of the screen, when the player presses m, the map pans
    // to a high veiwpoint in the sky": [M] is the MAP VIEW, mapView_) -- and BACK, ALWAYS UP, the same afternoon ("bring
    // back my map in the right corner permanently for now"): no key toggles it, [M] stays the map view
    // ...OFF AGAIN (user 2026-10-31: "remove the minimap from the top right corner"): [M]'s map view is the map now
    // ...AND BACK (user 2026-11-01: "bring back the minimap in the top right corner"), [M] still the map view
    // (OFF BY DEFAULT since 2026-11-07 -- user: "MAKE THE MINIMAP off by default"; [P] still turns it on)
    bool minimapOn_ = false;
    // THE MAP VIEW (user 2026-10-25: "... the camera is facing down on the terrain very high in the sky. remove the clouds
    // for this. only in m mode remove the clouds. show the player as a red dot on the ground. the player can still move
    // even in m mode"): the camera kMapViewM over the player looking down, north up (app_frame's camera); the clouds off
    // while it is up and back as they were after; the body drawn as F5's (view_ 1, put back after); the red dot -- see
    // drawMapDot. The player walks, turns and flies as ever under it. run.bat / developer.bat only, as the square was.
    static constexpr float kMapViewM = 1500.0f;
    bool mapView_ = false;
    // F5'S DISTANCE, ON THE WHEEL (user 2026-10-25: "let me zoom out with the scroll wheel in 3rd person"): the camera this
    // far off the eye in an outside view, kThirdPersonM to start, kThirdMinM..kThirdMaxM (app_input's wheel)
    static constexpr float kThirdMinM = 2.0f, kThirdMaxM = 20.0f;
    float thirdDistM_ = kThirdPersonM;
    int mapPrevView_ = 0;
    bool mapCloudsWas_ = true;
    // ...A SMOOTH RISE AND FALL (user 2026-10-25: "have the transition be smooth though when pressing m"): 0 the player's
    // own view, 1 the map's, eased between over kMapBlendS -- app_frame lerps the camera by it; the player's view
    // (mapPrevView_) comes back only when the fall is over
    static constexpr float kMapBlendS = 1.6f;   // (1.2 until the turn moved low, 2026-10-25 -- see mapTurn_)
    float mapBlend_ = 0.0f;
    // ...THE HAND LEFT ON THE PLAYER (user 2026-10-30): a first-person player's hand and tool, posed off his own camera
    // (mapEyePos_/Dir_: this frame's, before the map takes it), stay in the world at his eye until the rise is this far
    // (~20 m up), then the body's view holds the tool in its fist
    static constexpr float kMapBodyAt = 0.3f;
    Vec3 mapEyePos_{0.0f, 0.0f, 0.0f}, mapEyeDir_{0.0f, 0.0f, -1.0f};
    // ...AND THE TURN TO NORTH IN THE LOW PART OF THE CLIMB (user 2026-10-25: "make the rotation towards the north much
    // slower. its too quick" -> a 3 s turn of its own -> "it blurs on playback only when the camera is panning towards
    // the north after the player initally goes into map mode"): a kilometre and a half up every tree is under a pixel,
    // and the picture's frame-to-frame sharpening cannot hold anything that moves there -- so the heading turns in the
    // first kMapTurnShare of the rise (under ~170 m, as sharp as turning the mouse) and the top is still from arrival
    static constexpr float kMapTurnShare = 0.6f;
    bool mapViewHeld_ = false;   // view_ is the map's 1 and mapPrevView_ is owed back
    // ...THE PLAYER'S CONTROLS OFF (user 2026-10-25: "dont let the player handle any of the player controls while in map
    // mode like the wasds, or mouse buttons"): the cursor freed while the map is up; the keys but [M], Esc and the
    // console, every mouse event, and the walk are the map's, not the player's. (A left drag slid the map round for a
    // few minutes the same day -- "actually remove the dragging feature".)
    void setMapView(bool on);
    void drawMapDot();
    bool mapAsked_ = false;
    double mapHalfM_ = 0.0;   // world metres from the map's middle (world 0) to the texture's edge
    std::future<std::vector<uint8_t>> mapJob_;
    Falcor::ref<Falcor::Texture> mapTex_;
    static constexpr int kMapPx = 512;
    static constexpr double kMap40HalfM = 20000.0;   // the original map, tahoe40: +-20 km round the same middle
    static constexpr double kMap60HalfM = 30000.0;   // ...and the 60 km map, tahoe60 (2026-10-26: its own blue edge)
    void drawMinimap();

    // The first-boot marker for the tab hint -- see above. Empty path (no
    // %LOCALAPPDATA%) reads as seen, so a machine we cannot write to is never
    // shown it on every launch.
    bool tabHintChecked_ = false;
    bool tabUsed_ = false;   // Tab pressed before the hint showed -- see app_input.inl
    static std::string tabHintFile() {
        const char *base = std::getenv("LOCALAPPDATA");
        if (!base || !*base) return std::string();
        return std::string(base) + "\\voxelbit-tab-hint.txt";
    }
    static bool tabHintSeen() {
        const std::string path = tabHintFile();
        if (path.empty()) return true;
        if (FILE *f = std::fopen(path.c_str(), "rb")) {
            std::fclose(f);
            return true;
        }
        return false;
    }
    static void markTabHintSeen() {
        const std::string path = tabHintFile();
        if (path.empty()) return;
        if (FILE *f = std::fopen(path.c_str(), "wb")) {
            std::fprintf(f, "seen\n");
            std::fclose(f);
        }
    }

    // The interface's own scale, so the notice grows with the rest of it.
    // PASSED rather than asked for: the window size is a local of
    // onGuiRender, and a second way of getting it is a second thing to keep
    // in step.
    float noticeUi_ = 1.0f;

    // ONE CENTRED LINE, with the drop shadow v1 gives this banner
    // (`text-shadow: 0 1px 3px #000`). Without it gold at this size over a lit
    // cloud is unreadable, which the first capture of the shader version showed
    // plainly -- so the shadow survived the move.
    void noticeText(Gui *pGui, const char *text, float cx, float topY, float scale, float alpha,
                    const ImVec4 &col, float tracking);

    // "press g to respawn", with the g in the banner's gold -- or any prompt,
    // with its KEY word in the gold (the tab hint: "hold tab to teleport").
    void noticeKeyLine(Gui *pGui, float cx, float topY, float alpha, const char *kText = "press g to respawn",
                       const char *key = "g");

    // -----------------------------------------------------------------------
    // ONE DISCOVERY, THEN ANY NUMBER OF THEM -- v1's unlockAch, with its split.
    //
    // `key` is what makes it fire exactly once and `label` is what the player
    // reads, and both are session-only: v1 moved these off localStorage on
    // purpose ("user asked for per-session"), so a relaunch brings the
    // discoveries -- and the hint above -- back.
    //
    // EARNING ONE WHILE ANOTHER IS UP RETITLES THE BANNER and restarts its five
    // seconds, which is v1's rule and its reasoning: "a proper queue would hold
    // the second one back past the moment that earned it, which is the one
    // thing a discovery must not do."
    // -----------------------------------------------------------------------
    void unlockAch(const char *key, const char *label);

    // THE FIRST SHAFT EVER SENT DOWNRANGE. Armed where the arrow is actually
    // away, for v1's reason: shootArrow "can bail before it (no item, dead,
    // editor open), and a discovery that fires on a swallowed shot is a
    // discovery for pressing a button."
    void unlockProjectile() { unlockAch("projectile", "projectile"); }

    // -- "parrots: model N" UNDER THE CROSSHAIR, two seconds after the
    //    backslash (see app_input) -- here and in cinema, which draws nothing
    //    else (app_gui's cinema branch calls this beside its label) --
    std::string parrotNote_;
    double parrotNoteAtMs_ = -1e12;
    void drawParrotNote(Gui *pGui, float cw, float ch) {
        const double age = simMs_ - parrotNoteAtMs_;
        if (age < 0.0 || age >= 2000.0 || parrotNote_.empty()) return;
        const float a = age < 150.0 ? float(age / 150.0) : age > 1400.0 ? float((2000.0 - age) / 600.0) : 1.0f;
        noticeText(pGui, parrotNote_.c_str(), cw * 0.5f, ch * 0.5f + 40.0f * noticeUi_, 0.6f, a,
                   ImVec4(1.0f, 1.0f, 1.0f, 1.0f), /*tracking=*/1.5f);
    }

    double spawnAtMs_ = -1.0;    // the first frame the player was shown
    bool hintSpent_ = false;     // ...and the hint runs once per launch
    bool hintSaid_ = false;      // printed once, so a headless run can time it
    bool respawnUsed_ = false;   // they found [G] without being told
    std::vector<std::string> achFired_;   // v1's vbAch, session-only
    std::string achLabel_;
    double achAtMs_ = -1.0;
    // ...IN THE WORLD NOW, under a TROPHY (user 2026-10-13: "display trophy.vox above the discovery advancement ... bring
    // the discovery advancement text to the 3d world ... have the trophy slowly rotate like the objects on the e menu")
    int trophyModel_ = -1, trophySx_ = 0, trophySy_ = 0, trophySz_ = 0;
    float trophySpin_ = 0.0f;
    void loadTrophy();
    void tickDiscovery(float dt);   // the words and the trophy, before the frame is traced (app_capture)
    void tickConsole3d();           // the T console's line (or its reply) as words at the bottom left of the view
    void drawConsoleBox(Gui *pGui, float fbH);   // ...drawn in the panel's look since 2026-11-19 (ui/app_hud.cpp)
    void replayDiscovery();         // the last one again (or "stone age"), jingle and all -- Tab on its own

    void makeCrosshair();

    void drawCrosshair(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target);
    // THE MENU POINTER, DRAWN BY THE CROSSHAIR'S OWN PASS (user 2026-11-19: "the ui circle seems different then the
    // ingame circle"): a Windows cursor cannot invert smoothly, so over a menu the ring is drawn here instead -- the same
    // shader, size and inversion as the HUD ring, at the mouse, AFTER the GUI (Falcor patch 18), and the Windows cursor is
    // hidden (menuRingCursor answers nullptr once this has run -- an old Falcor.dll never calls it, the OS ring stays)
    void onAfterGuiRender(Falcor::RenderContext *ctx, const Falcor::ref<Fbo> &target) override;

    // -----------------------------------------------------------------------
    // The profile report.
    //
    // PERCENTILES, NOT AN AVERAGE. What a person feels walking through this
    // wood is the worst frame in the last second, not the mean of the last
    // hundred -- and the two move independently, because the streamer's cost
    // arrives in bursts while the renderer's is flat. So the tail is reported
    // in full, and every frame that cost more than twice the median is counted
    // as a hitch and attributed: streaming, or the renderer.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE DISTRIBUTION, AND WHAT THE BAD END OF IT WAS DOING.
    //
    // PERCENTILES RATHER THAN A MEAN, because the mean is the number that hid
    // this. What a player feels is the worst one per cent: at 60 fps a frame
    // has 16.7 ms, and every frame over that is a visible stutter however good
    // the average is.
    // -----------------------------------------------------------------------
    void printHitch();

    void printProfile();

    // -----------------------------------------------------------------------
    // THE KEYS, AS ONE STRING, SO THE MENU AND THE CONSOLE CANNOT DISAGREE.
    //
    // (user 2026-09-19: "list all the keybinds in controls in the settings".)
    //
    // The settings panel had sliders and no keys, so the only place the
    // bindings existed was F1 -- a console the player has to alt-tab to. The
    // obvious fix is to type them into the panel as well, and the obvious fix
    // is how a list of forty keys goes stale: [G] changed meaning earlier
    // today and a second copy would still be calling it REFRESH.
    //
    // So there is one copy and two readers. printHelp prints it; the controls
    // tab draws it verbatim in the same monospace the console uses, which is
    // also why the columns line up there.
    //
    // NOT a table of {key, text} pairs: half these entries are three lines of
    // prose about what the key does and why, and a two-column table would
    // throw exactly the part worth reading.
    // -----------------------------------------------------------------------
    // THE SAME KEYS, WITH NOTHING SAID ABOUT THEM.
    //
    // (user 2026-09-20: "dont explain what the keybind do. it should be like
    //  caps lock = crouch.")
    //
    // A SECOND STRING, NOT A REPLACEMENT. keyHelpText below is what F1 and
    // the console print, and there the prose is the point: somebody reading
    // it has asked for help and wants to know that caps lock HELD goes prone,
    // that ctrl+G is not G, that R reloads with the rifle up. The settings
    // panel is not that -- it is a reference card, read at a glance by
    // somebody who already knows what crouching is.
    //
    // The two lists are the same keys in the same order, which is the only
    // thing about them that has to be kept in step by hand.
    // -----------------------------------------------------------------------
    // THE PLAYERS' LIST leaves out the developer's keys -- see Options::playerBuild.
    const char *keyBriefText() const;
    static const char *keyBriefAll();

    static const char *keyHelpText();

    void printHelp() const;

    // -----------------------------------------------------------------------
    // Write the live settings back out as src/core/defaults.h.
    //
    // The path comes from V2_SOURCE_DIR, baked in by the build, rather than
    // being derived from the working directory -- the launcher runs the exe
    // from C:\voxelbit, so anything relative would land in the wrong tree and
    // report success while writing nothing anyone would ever compile.
    // -----------------------------------------------------------------------
    std::string bakeDefaults();

    // ...AND THE WEB PANEL (ui/app_web.inl)
    #include "ui/app_web.inl"
