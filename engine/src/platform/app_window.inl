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
    std::string windowStateFile() const;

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

    static FrameMargin frameMargin(HWND hwnd);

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
    static RECT fitToWorkArea(RECT want, const RECT &work);

    void restoreWindowPlacement();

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

    static LRESULT CALLBACK fsWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);

    // THE MONITOR THE WINDOW IS ON, not the primary one -- dragging v2 to a
    // second screen and going fullscreen there is the whole reason anybody has
    // two of them.
    //
    // WHAT IT WAS IS REMEMBERED HERE, not in the file. The file is a promise
    // about where the window lives between sessions and fullscreen is not part
    // of that promise -- see saveWindowPlacement, which declines to write while
    // this is on. (Options::fullscreen IS persisted since 2026-10-05, but in the
    // settings file, as a row of the menu -- see saveSettings.)
    void applyFullscreen(bool on);

    bool fsOn_ = false;
    RECT fsWas_{};
    LONG_PTR fsStyle_ = 0;

    void saveWindowPlacement();
    // The settings menu's rows to %LOCALAPPDATA% -- see loadSettings in args.h.
    // On the menu closing and on shutdown; never under --background.
    void saveSettings();
    // THE NEW WATER, as Options::newWater says (app_window.cpp): the water's terms, the layered beds, the ripples.
    // repaint: switched mid-game ([L]), so the beds already drawn are rebuilt
    void applyNewWater(bool repaint);
    // ...ITS SEA, ONE SET OF NUMBERS for water.bat and earth.bat alike (user 2026-11-28: "the new water on earth.bat doesnt
    // match the water on water.bat make sure they are exactly the same"): the FFT waves (not WaveWorks) in a fresh breeze over
    // a pond's reach -- ~11 cm waves ~2 m long -- nothing shorter than 0.8 m; the beds' depth cap is ClipGround's (10 m)
    static constexpr float kNewWaterWindMps = 7.5f, kNewWaterFetchM = 800.0f, kNewWaterShortestM = 0.8f, kNewWaterPeakMinM = 0.3f;

    void onShutdown() override;

    void onResize(uint32_t, uint32_t) override { tracer_.resetAccumulation(); }

  private:
    Options opt_;
    // Summits and lakes found in whatever window is loaded -- see world/poi.h.

    World world_;
    Tracer tracer_;
    Dlss dlss_;
    Fsr fsr_;            // AMD's upscaler where Ray Reconstruction is not (render/fsr.h)
    bool useFsr_ = false;   // fsr_ came up and stands in for DLSS (app_load)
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
    // HOW WOODED IT IS ON THE STREAMED GROUND (Lake Tahoe, 2026-10-11): the facade's
    // standDensity is 0 everywhere, so forestGain read no woods under the lidar pines
    // and the bird bed never played. Counted from the crowns the perch gather already
    // fetches (app_frame), 0..1; forestGain answers this when clip_.ok.
    float streamWoods_ = 0.0f;
    int streamCrowns_ = 0;        // grown trees within kWoodsM at the last gather (V2_SCAPE_WHY)
    // THE GRASS UNDERFOOT -- v1's sound/footsteps/grass.mp4, the same looping
    // element faded by gain. See the footstep block in app_capture.inl.
    vb::Ambience steps_;
    // THE FISHING REEL (user 2026-10-25: "find a high quality reel sound for the fishing rod. when the rod releases the
    // string and reels back in, play that sound ... almost sounds like a compass ticking"): two looping elements faded by
    // gain as the footsteps are -- sound/fishing/reel_in.wav (a reel cranked in, AudioPapkin, Pixabay) while the crank
    // turns forward, line_out.wav (a fly reel's clicker running, Pixabay) while a cast pulls line off it. See SOURCES.txt.
    vb::Ambience reelIn_, reelOut_;
    static constexpr float kReelGain = 0.42f, kReelFadePerSec = 14.0f;
    // THE PLAYER'S BREATHING (user 2026-11-28: "can you add breathing sounds to the player. I want high quality breathing
    // sounds. I want a sound for when the player is standing still, and a sound for when the player is walking and a sound
    // for when the player is running"): three loops -- sound/player/breath_idle, _walk, _run (VoiceBosch, CC BY-SA 4.0; see
    // CREDITS.txt there, tools/audio/breath_loops.py) -- faded by gain as the footsteps' loop is, by what the body does:
    // still, walking, running. breathHard_ is how winded you are: it climbs while you run (full in kBreathWindS) and falls
    // after (kBreathRecoverS from full) -- you keep panting a while after a sprint, as long as you ran, up to that
    vb::Ambience breathIdle_, breathWalk_, breathRun_;
    float breathHard_ = 0.0f, breathLastX_ = 0.0f, breathLastZ_ = 0.0f;
    static constexpr float kBreathIdleGain = 0.30f, kBreathWalkGain = 0.36f, kBreathRunGain = 0.45f, kBreathFadePerSec = 1.6f;
    static constexpr float kBreathWindS = 4.0f, kBreathRecoverS = 8.0f;
    // ...or, where sound/nature/steps is there, a footfall per step from the
    // ground underfoot -- player/footsteps.h. stepPhase_ is how far into the
    // current stride you are; the two after it catch a landing.
    Footsteps feet_;
    float stepPhase_ = 0.6f;
    bool feetWasGround_ = true;
    float feetAirVy_ = 0.0f;
    int mushBounces_ = 0;   // ...and last seen by the mushroom's squash -- see World::bounceMushroom
    int playerFalls_ = 0;   // Player::fallCount last charged by Vitals::fall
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
    void applyVolumes();
    // What the settings panel has asked the arrow to be, and whether the frame
    // still has to act on it. The rows edit this rather than the tool's own
    // offset, so dragging stays responsive while the rebuild happens a frame
    // later -- see the note on the rows.
    HeldXform lastHeld_;  // where the hand was last frame -- see loose()
    ArrowOffset arrowWant_;
    bool arrowDirty_ = false;
    Falcor::ref<Falcor::FullScreenPass> crosshair_;
    // THE HITMARKER (user 2026-11-09: "make a hitmarker indicator around the crosshair like in call of duty"): its pass,
    // when the last hit landed (-1: none) and whether it killed -- drawCrosshair shows it kHitMarkMs, fading
    Falcor::ref<Falcor::FullScreenPass> hitMarker_;
    double hitMarkMs_ = -1.0;
    bool hitMarkKill_ = false;
    static constexpr double kHitMarkMs = 250.0;
    void hitMark(bool kill) { hitMarkMs_ = simMs_, hitMarkKill_ = kill; }
    // THE TWO BARS AND THE END OF THE RUN -- see shaders/Vitals.ps.slang and
    // shaders/GameOver.ps.slang. Both draw on the WINDOW after the blit, the
    // same position the crosshair takes and for the same three reasons.
    Falcor::ref<Falcor::FullScreenPass> vitalsPass_;
    Falcor::ref<Falcor::FullScreenPass> gameOver_;
    // Seeded per HIT, never per frame: a per-frame hash re-rolls every block
    // sixty times a second and sizzles instead of fading.
    int vitSeed_ = 1;
    int vitLastHp_ = kVitHpMax;
    double vitHurtMs_ = -1e9;     // the last blow (a point of health lost) -- the level's heal waits on it
    double vitHealAtMs_ = 0.0;    // ...and its next point
    // WHEN THE RUN ENDED, or a sentinel. The screen fades in over
    // kGameOverFadeMs and the body gets up at kGameOverHoldMs.
    double deathAtMs_ = -1.0;
    std::string deathWhy_;
    // THE RESPAWN'S PLACE, LOADED BEFORE YOU ARE PUT THERE (user 2026-10-13: "when the player dies and respawns, the
    // world is still loading in/refining. can you load the world in before you re teleport the player?"): picked at the
    // death (pickFirstSpawn, WORLD metres -- a re-base may come between), the view moved there under the full curtain
    // kRespawnMoveMs in so the ground, its mesh and the trees stream round it, and the body put down at the hold's end
    // once they have all settled (respawnSettled_ frames running), or kRespawnCapMs past the hold whatever
    bool respawnPicked_ = false, respawnMoved_ = false;
    double respawnWX_ = 0.0, respawnWZ_ = 0.0;
    float respawnYaw_ = 0.0f;
    // ...IN THE CABIN when there is one (user 2026-10-31: "when the player dies have them spawn in the cabin at /home"):
    // /home's spot (cabinSpot), its floor's height kept -- the cabin's floor is over the ground placeOnGround would find
    bool respawnHasY_ = false;
    float respawnY_ = 0.0f;
    int respawnSettled_ = 0;
    static constexpr double kRespawnMoveMs = 1000.0, kRespawnCapMs = 15000.0;
    // THE COMPASS'S JUMP (user 2026-10-13: "when the player clicks on the compass, instead of the ui menu, just teleport
    // them somewhere else in the pine forest"): pressButton picks a spot in the wood (pickForestSpawn, kTravelMinM off at
    // least, WORLD metres); tickTravel darkens the screen (the game-over curtain, no words) over kTravelFadeMs, moves the
    // view there so it streams in -- as the respawn does -- puts the player down once it has settled (or kRespawnCapMs),
    // and lifts the curtain. travelT0_ < 0: none under way.
    double travelT0_ = -1.0, travelDoneMs_ = -1.0;
    double travelWX_ = 0.0, travelWZ_ = 0.0;
    float travelYaw_ = 0.0f, travelPitch_ = 0.0f;   // (the compass's level; the boot's, the spawn's own)
    bool travelMoved_ = false, travelWasFlying_ = false;
    int travelSettled_ = 0;
    static constexpr double kTravelFadeMs = 450.0, kTravelMinM = 300.0;
    void tickTravel();
    float travelFade() const;
    // THE BOOT'S 3D FINISH (user 2026-10-14: "do the 3d finish"): the 2D splash goes as soon as the ground can be drawn;
    // the trees', shrubs' and rocks' models then go in a few milliseconds a frame (TreeStream::stepModels) while the view
    // hangs kBootUpM over the spawn, turning slowly, the hop's 3D voxel bar in front of it -- then the compass's travel
    // puts the player down (dark, loaded, light). bootLoading_: under way. OFF by default since the video loading
    // screen (user 2026-10-14) -- V2_BOOT3D=1 turns it on.
    bool bootLoading_ = false;
    double bootLoadT0_ = -1.0;
    double bootSpawnWX_ = 0.0, bootSpawnWZ_ = 0.0;
    float bootSpawnYaw_ = 0.0f, bootSpawnPitch_ = 0.0f, bootViewYaw_ = 0.0f;
    bool bootWasFly_ = false;
    static constexpr float kBootUpM = 70.0f, kBootTurnDegS = 2.5f, kBootPitchDeg = -14.0f;
    static constexpr double kBootBudgetMs = 10.0;
    void tickBootLoad();
    DayNight clock_;  // owns the sun; sunAz_/sunEl_ are its output
    bool placedTwice_ = false;
    std::vector<Solid> solids_;
    // ...and the wide gather's own, so the two cannot tread on each
    // other. See wideWalkWorld.
    std::vector<Solid> wideSolids_;  // decor near the player, regathered each tick
    std::vector<Solid> footSolids_;  // ...and round a stuck shaft, for its footing check (Arrows::footingWorld)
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
    void pinSpawnPieces();
    static const char *biomeWord(Biome b);
    // WHERE THE ISLAND PUTS WHALERS BAY. The anchor pinned an arctic piece;
    // its middle is where the island is centred (carveWorld), so the bay is
    // that middle plus the bay's own offset in the island's metres.
    void resolveArcticOpening();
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
    bool touchingCactus() const;
    bool showCoords_ = false;
    // The water panel, its own capture memory, and one bool per term. All on:
    // the panel subtracts, it does not build the water up from nothing.
    bool waterPanelOpen_ = false;
    float windBoxY_ = 300.0f;   // where [L]'s wind box sits: under the water panel (app_gui)
    float lifeBoxY_ = 400.0f;   // ...and the life box, under the wind's
    float worldBoxY_ = 500.0f;  // ...and the world box, under the life's
    bool lifeShown_ = true;     // the life switch as the bands last saw it (app_frame)
    bool lakeShown_ = false;    // ...and the lake's fish (app_frame: life and water both on)
    bool frogsShown_ = false;   // ...and the frogs on its banks (app_frame, the streamed map)
    bool clipRepaintWas_ = false;   // the ground was repainting last frame (app_frame: the lake re-measures after)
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
    // 3.0 since 2026-10-07 (user: "make sure that the main menu is pushed back to
    // match the distance of the slider menu") -- the settings wings start there too.
    // ...3.35, the same evening (user: "push the main menu icons out to match the
    // sliders distance"): the wings' turn puts every part of them ~3.4-3.5 m from
    // the eye, and at 3.35 (with the balls 0.975 apart, kBtnSpacingM) the balls are
    // 3.35 and ~3.49 m -- the same distance.
    static constexpr float kPanelReachM = 3.35f;
    // -- THE THREE BUTTONS. press is 0 out and 1 fully down; held is the one a
    //    finger is on, or -1; pend is the one whose action has not fired yet.
    static constexpr float kBtnDownSec = 0.08f, kBtnUpSec = 0.16f;
    float btnPress_[kButtonSlots] = {};
    // -- AND HOVER, 0 at rest and 1 lifted: the tool under the crosshair rises
    //    kBtnHoverM and bobs, so you can see what a click would press. See
    //    tickButtons and publishPanel.
    static constexpr float kBtnHoverSec = 0.12f, kBtnHoverM = 0.08f, kBtnBobM = 0.015f;
    float btnHover_[kButtonSlots] = {};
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
    bool waterTerm_[12] = {true, true, true, true, true, true, true, true, true, true, true, true};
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
    char consoleBuf_[1024] = {0};   // (was 160 -- a /vibe request is a sentence or three, 2026-10-19)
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
    // -- THE LIVE STREAM (user 2026-11-02: "the game should go live everytime I open it") -- platform/streamer.h.
    //    Started on the first frame with a picture when VOXELBIT_HOME/stream.txt holds a key (players have none);
    //    /stream off|on|key -- streamCommand (ui/app_console.cpp); the red LIVE dot -- onGuiRender
    vb::Streamer streamer_;
    bool streamTried_ = false;   // the start has been tried this run (again after /stream on or a new key)
    // PARKED (user 2026-11-03: "remove the streaming feature for now ... park it until we have better internet" -> turn
    // the game's stream off too): every launch starts NOT streaming; /stream on (or 60 / 30 / key) still goes live by
    // hand. false = live every launch again, as it was
    bool streamOff_ = true;      // /stream off: not this run
    std::string streamCapture_;  // /stream 60 -> "screen" (the monitor's frames, frame generation's too), /stream 30 -> "engine"
    std::string streamWhy_;      // why it did not start (no key, no ffmpeg)
    std::string streamCommand(const std::string &arg, const std::string &rawArg);
    bool streamAllowed() const;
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
    void steerRounds();
    // IS TAB HELD DOWN RIGHT NOW -- the recorder's chord (see onKeyEvent).
    // Asked of Windows, not tracked from key events: a key let go while
    // the window was unfocused never sends its release, and a stuck flag would
    // turn every reload into a recording. (It was caps lock, and there the HELD
    // state mattered, not the toggle light.) tabForTest_ is --rec-test's.
    bool tabForTest_ = false;
    bool tabHeld() const { return tabForTest_ || (GetAsyncKeyState(VK_TAB) & 0x8000) != 0; }
    // THE PLAYER'S KEYS -- see platform/keybinds.h. bindHit is a press of action `a`
    // (the default shift and enter also take their right-hand / keypad twins);
    // bindDown is it held. rebindAct_ is the action waiting for its new key (the 3D
    // menu's keybind list), -1 none; keyAimLine_ the list line under the crosshair.
    Input::Key bindKey(int a) const {
        return opt_.binds[a] ? Input::Key(opt_.binds[a]) : bindDefault(a);
    }
    bool bindHit(Input::Key k, int a) const {
        const Input::Key b = bindKey(a);
        return k == b || (b == Input::Key::LeftShift && k == Input::Key::RightShift) ||
               (b == Input::Key::Enter && k == Input::Key::KeypadEnter);
    }
    bool bindDown(const Falcor::InputState &in, int a) const {
        const Input::Key b = bindKey(a);
        return in.isKeyDown(b) || (b == Input::Key::LeftShift && in.isKeyDown(Input::Key::RightShift)) ||
               (b == Input::Key::Enter && in.isKeyDown(Input::Key::KeypadEnter));
    }
    void rebind(int a, Input::Key k);
    void setCapPanelOpen(bool on);   // [Y]: the frame cap panel -- see gCapPanelOpen
    int rebindAct_ = -1;
    int keyAimLine_ = -1;
    bool recHintSpent_ = false;
    bool recStarted_ = false;  // --rec has fired; see the scripted take
    // The recorded frame WITH the red/gold vitals rims on it -- only made while a take runs and a rim shows (see the
    // recorder block in app_frame.cpp)
    Falcor::ref<Texture> recFeed_;
    Falcor::ref<Fbo> recFeedFbo_;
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
        // (OVER A CAVE'S DUG MOUTH the ground is cut to the cave's bottom and its rock model is the floor -- user
        //  2026-10-27: "i SAW A MOUSE glitching in front of the cave entrance": the woods' animals take its top there)
        const float cave = caveDugTopM(x, z);
        if (!std::isnan(cave)) return cave;
        return colCacheOn() ? colCache_.groundM(world_.terrain, &world_.editStore(), x, z)
                            : walkGroundM(groundWorld(), x, z);
    }
    // THE AIR'S FLOOR: the ground, or a lake's surface over it (user 2026-10-31: "im also seeing birds fly underwater" --
    // on the streamed map lifeGroundM under a lake is its BED, which the songbirds and eagles followed down)
    float lifeAirFloorM(float x, float z) {
        const float g = lifeGroundM(x, z);
        if (!clip_.ok) return g;
        const int lt = clip_.lakeTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M)));
        return lt == ClipGround::kNoLake ? g : std::max(g, clip_.datumY + float(lt + 1) * VOXEL_M);
    }
    // ...and whether a lake is there at all (lifeWet asks the old terrain, which has none on the streamed map)
    bool lifeLakeAt(float x, float z) {
        if (!clip_.ok) return lifeWet(x, z);
        return clip_.lakeTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M))) != ClipGround::kNoLake;
    }
    // The swimmers' water surface, per metre cell -- see bunnies_.waterTop.
    std::unordered_map<long long, float> waterTopCache_;
    double waterTopAtMs_ = 0.0;
    // (THE STREAMED MAP'S LAKES -- user 2026-11-20, "put the cottonmouth into waters, the lakes or ponds": the old terrain
    //  has no water on a streamed map, so every animal's "is it wet here" said no on NC -- the cottonmouth's near-water rule
    //  could never pass; now ClipGround's lakes, as lifeLakeAt)
    bool lifeWet(float x, float z) {
        if (clip_.ok) return clip_.lakeTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M))) != ClipGround::kNoLake;
        return colCacheOn() ? colCache_.wet(world_.terrain, x, z) : wetColumnAt(x, z);
    }
    // The wood an animal may stand in (LOCAL x, z): the DESERT in the sagebrush (TreeStream::desertAt) -- the forest's
    // kinds leave it, v1.5's desert kinds (camel, cobra, scorpion, gecko) live only there
    uint8_t lifeWood(float x, float z) {
        if (clip_.ok && trees_.desertLifeAt(float(double(x) + clip_.originX), float(double(z) + clip_.originZ))) return kWoodDesert;
        // ...AND THE PEAKS' SNOW, ARCTIC (user 2026-11-20: "put the white fox and white bunny where theres snow on the top
        // of mountains"): the arctic fox and the snow bunny live there and nowhere else; the forest's kinds keep off it. Never
        // on a lake (an alpine tarn under the line keeps its fish)
        if (clip_.ok && clip_.snowAt(double(x) + clip_.originX, double(z) + clip_.originZ) && !lifeLakeAt(x, z)) return kWoodArctic;
        return world_.terrain.woodBit(x, z);
    }
    bool lifeSand(float x, float z) {
        // (the streamed world: the beach class -- the old terrain's sand answers nothing there)
        if (clip_.ok) return clip_.beachAt(double(x) + clip_.originX, double(z) + clip_.originZ);
        return colCacheOn() ? colCache_.sand(world_.terrain, x, z) : sandAt(x, z);
    }
    bool captureBeforeEdit_ = false;
    int editStage_ = 0;          // --edit / --edit-test: 0 waiting, 1 open, 2 done
    double editScriptT0_ = 0.0;  // --edit-test's preview script: 0 not begun, its start, -1 done (tickEditArgs)
    int editIndex_ = 0;          // v2_edit_NNN.mp4
    int frameIndex_ = 0;         // v2_frame_NNN.png
    static constexpr double kSavedNotice = 6.0;  // seconds the notice lives

    // One entry per displayed frame, in milliseconds. Kept whole rather than
    // reduced online because the interesting statistics are the tail ones, and
    // a running mean and variance cannot answer for a tail.
    std::vector<float> frameMs_, streamMs_;

    float fps_ = 0.0f;
    Streamline sl_;
    DynRes dynres_;   // dynamic resolution -- see platform/dynres.h and Options::dynRes
    // THE EXTRA INFO under the frame rate (user 2026-10-07) -- platform/framelows.h.
    // Refreshed with fps_ every half second; the lows already scaled to SHOWN frames.
    // THE 3D SOUND SLIDER (user 2026-10-07): [\] in the settings menu swaps the 2D
    // Master row for the gold voxel bar in the world -- see tickVolume3d.
    bool settings3d_ = false;
    int volDragRow_ = -1;     // which row's knob is held, -1 none
    bool volShown_ = false;   // the bars are in the world (so hiding them is one publish)
    // THE SLIDERS' SWAY (user 2026-10-07: "give the sliders some motion sway. some
    // smoooth motion sway"): its clock. (The lag behind a turning view went when the
    // panel stopped following the view -- see setFlat_.)
    float swayClock3d_ = 0.0f;
    // THE PANEL'S HEADING, taken flat as the 3D layout appears and then kept (user
    // 2026-10-07: "let me using the in game cursor" -- you aim at a row with the
    // crosshair, so the panel walks with you and does not turn with you, exactly as
    // the pause panel's panelFlat_ does)
    Vec3 setFlat_{0.0f, 0.0f, -1.0f};
    // THE 3D MENUS GO WITH THE CAMERA (user 2026-10-12: "have the 3d menus go with the player camera just like the
    // voxel materials does. when pressing shift, it freezes the menu and lets the camera choose and look around"):
    // the ESC panel, its settings wings and the crafting grid re-take their frame from the view every frame --
    // unless SHIFT is held, which pins them where they are so the crosshair can be moved over them
    bool menusHeld() {
        const Falcor::InputState &in = getInputState();
        return in.isKeyDown(Input::Key::LeftShift) || in.isKeyDown(Input::Key::RightShift);
    }
    int volAimRow_ = -1;      // the row under the crosshair, -1 none (it lights gold)
    FrameLows lows_;
    float low1_ = 0.0f, low01_ = 0.0f;
    float vramUse_ = -1.0f, vramBudget_ = -1.0f;
    float latencyMs_ = -1.0f;   // Reflex's frame latency under the frame rate (Streamline::latencyMs), < 0 none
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
    WaterWaves waves_;   // the wave spectrum -- render/waterwaves.h
    WaterSim sim_;       // the lake as real water round the player -- render/watersim.h
    OceanFFT ocean_;     // water v3: the FFT ocean -- render/oceanfft.h
    RippleSim ripple_;   // the pond's own ripples (V2_RIPPLES=1, water.bat) -- render/ripplesim.h
    WaterGrid grid_;     // water v3: the water as voxel columns -- render/watergrid.h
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
    Flies flies_;     // the Grand Canyon's flies, each on its own -- ai/flies.h
    Eagles ravens_;   // ...and its ravens, beside the eagles (Eagles::ravens; the butterflies' run, slots kRavenBand0..)
    static constexpr int kRavenBand0 = 8;   // (the flies take 0..Flies::wanted-1 of the butterflies' run)
    // THE PLAYER SEEN FROM OUTSIDE (user 2026-10-12) -- player/playerbody.h. view_ is F5's:
    // 0 first person, 1 third person from behind, 2 from the front (Minecraft's order).
    PlayerBody playerBody_;
    int view_ = 0;
    Bunnies bunnies_;
    Bees bees_;
    Critters critters_;
    // v1's sparks and its death smoke. See render/particles.h.
    Particles particles_;
    SkunkGas gas_;                 // the skunks' puffs and sprays -- see render/gas.h
    double gasHurtAtMs_ = -1e12;   // the gas's last heart of damage -- one at first contact, then one a second (as drowning)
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
    void bunnyBleedOutTick();   // (a bunny's arrow takes it a few seconds on -- player/app_actions.cpp)
    // THE LOADING SCREEN'S HOLD -- see the top of onFrameRender.
    // ...15 s since 2026-10-25 (was 2: every launch went at that cap with regions and meshes still streaming, and they
    // streamed in the player's first seconds -- the user's start-up hitch); it goes as soon as 8 frames run settled
    static constexpr double kBootSettleS = 15.0;   // after the ring is in, the most it waits for the world to settle
    static constexpr double kBootHoldMaxS = 45.0;  // after the first frame, whatever is left
    bool bootShown_ = false;
    double bootHoldT0_ = -1.0, bootReadyT_ = -1.0;
    double fgKeysHeldUntil_ = -1.0;   // the load put the window in front: no key acted on before this (nowSeconds)    // WHERE THE HIVES AND THE BLOOMS ARE, gathered off World::decorNear twice a
    // second rather than per bee per frame -- the same clock and the same
    // reasoning as the perched birds' tree list, and for the same kind of
    // thing: a hive and a flower do not move.
    std::vector<Vec3> banksNear_;
    std::vector<Vec3> hivesNear_, bloomsNear_;
    std::vector<TreeStream::Web> websNear_;   // the spider webs round you, nearest first (tickWebs)
    static constexpr float kSpiderSeeM = 40.0f;
    double websMs_ = 0.0;
    // A SPIDER ON ITS WEB (tickSpiders): where it is on the threads (cells), where it is going
    struct SpiderWalk {
        TreeStream::Web web;
        float u = 0, v = 0;          // the body's cell, out from the bark / up
        std::vector<int> path;       // the cells still to walk (u + v * W)
        float wait = 0;              // resting (s)
        int fu = 1, fv = 0;          // which way along the thread it faces
        uint32_t rng = 1, seen = 0;  // its own dice; the frame its web was last round you (+1)
        bool falling = false;        // its web broke under it
        float vy = 0, restT = 0;     // restT: on the ground (s) -- it runs (tickWebs)
        Vec3 at{0, 0, 0};            // where it was drawn, LOCAL
        Vec3 run{1, 0, 0};           // ...and which way it runs there, away from the player
    };
    std::map<std::pair<int64_t, int32_t>, SpiderWalk> spiders_;
    int spidersShown_ = 0;
    // THE TOOLS ON THE DECK. Attached to the population rather than owning a
    // second copy of the strips: it edits a BAKE, and the bake is read by the
    // rabbits in the wood -- see render/assetedit.h.
    AssetEdit edit_;

    // Where the wood was when U was pressed -- see the handler.
    Vec3 woodPos_{0, 0, 0};
    bool arcadeLifeHidden_ = false;   // the life bands were switched off for the arcade -- see arcadeLife
    bool canyonHere_ = false;         // the player is in the merged canyon's square (app_frame, place.h canyon)
    bool arcticHere_ = false;         // ...in the island's Antarctica (app_frame, place.h arctic)
    // a cabin spawn held on its floor until the walk has it (app_capture -- houseResume, the death respawn)
    double houseHoldMs_ = -1.0, houseHoldWX_ = 0.0, houseHoldWZ_ = 0.0;
    // A TELEPORT'S WAIT (teleportTo -> the walk in app_capture.cpp, the cover in app_hud.cpp): when it began (seconds; -1
    // none), where the feet are held (WORLD x/z), the settled frames running, the cover's fade
    double tpHoldS_ = -1.0, tpHoldWX_ = 0.0, tpHoldWZ_ = 0.0;
    float tpHoldY_ = 0.0f, tpCoverA_ = 0.0f;
    int tpHoldRun_ = 0;
    float houseHoldY_ = 0.0f;
    int houseHoldOk_ = 0;
    bool streamLifeSet_ = false;      // the streamed world's species set was given -- see streamLife
    float woodYaw_ = 0.0f, woodPitch_ = 0.0f;
    bool woodFly_ = false;
    bool smoothWater_ = false;
    // THE WATERS (user 2026-11-14: "implement nvidia wave works 2 and replace our current water. let me toggle the waters"):
    // 2 NVIDIA WaveWorks 2 fills the smooth water's cascades, 1 our own FFT does, 0 the v1.6 sheet -- smoothWater_ = mode != 0
    int waterMode_ = 1;
    WaveWorksWater ww_;
    bool wwTried_ = false;
    bool setWaterMode(int mode);   // (app_frame.cpp) -- false: WaveWorks would not start, left as it was   // [\] / --smooth-water: the FFT lake as a smooth surface -- see app_frame.cpp
    std::vector<Solid> perches_;  // trees a songbird may sit in -- see the note at its update
    // Where seeds have to come back out of the ground this frame -- see the
    // till revert. Cleared every tick; empty on all but a handful of them.
    std::vector<Vec3> seedsBack_;
    // The two kit slots a broken wheat plant pays into, or -1 if the art did
    // not load. See the kit block and breakWheat.
    int wheatTool_ = -1, seedsTool_ = -1, steakTool_ = -1;
    int cookedSteakTool_ = -1;   // the raw steak cooked on a campfire (ui/app_room.cpp tickCampfires)
    int breadTool_ = -1;   // bread, made of wheat voxels on the E menu (user 2026-10-17) -- eaten like a steak
    // FALLING SNOW ([\], user 2026-10-19 -- see snowFlake in Trace.cs.slang): on/off, its clock, the wind it is being
    // carried by (smoothed), and how far it has been carried and has fallen -- the shader's snow space
    bool snowOn_ = false;
    float snowFallClock_ = 0.0f;   // (not snowClock_ -- that is the old winter overlay's, app_ground.inl)
    float snowLayClock_ = 0.0f;    // the DAY's seconds since this fall began (the lay's kSnowLayDelay); snowFallClock_ is real time
    // THE WEATHER'S CLOCK (app_frame: snow 2 minutes of every 10, from 10:00), the day's simulated seconds since launch, and
    // whether the last frame was in its snowy spell
    float snowWeatherClock_ = 0.0f;
    bool snowWeatherWas_ = false;
    Vec3 snowWind_{0.0f, 0.0f, 0.0f};
    Vec3 snowDrift_{0.0f, 0.0f, 0.0f};
    float snowLain_ = 0.0f;   // how much snow lies on the ground and the trees, 0..1 (snowLies in Trace.cs.slang)
    // THE SNOW'S SKY (user 2026-10-19: "make the sky dark and cloudy when it snows"): 0 clear .. 1 the full overcast, eased;
    // and the deck's cover and the sun's scale it eases from (taken when it first moves -- whatever the options set)
    float snowSky_ = 0.0f;
    float snowSkyBaseCut_ = -1.0f, snowSkyBaseSun_ = -1.0f;
    std::vector<std::pair<int, double>> crushedBy_;   // the felled trees (slot, bornMs) that already hurt you -- once each
    // [B] BUILD MODE (2026-10-04) -- see updateBuildHolo and the [B] / Enter /
    // Ctrl+Z keys in onKeyEvent.
    bool buildMode_ = false;
    bool buildModelSent_ = false;   // the hologram's voxels are on the GPU
    // ...BACK ON run.bat (user 2026-10-21: "bring the blue cottage back to the b keybind only on run.bat"): the
    // terrain rip took World::structures_ and the chunk decor it was placed into, so the cottage is a flyer model
    // now -- drawn a slot each (kHouseSlot0, tickHouses), its own voxels the walk's building collider (houseSolids).
    // buildCorner_ is where the hologram's (0,0,0) voxel corner stands this frame, which is what Enter puts down.
    // ...AND ITS OWN VOXELS ONCE A TOOL HAS BEEN AT IT (user 2026-10-30: "let the player damage the cabin with the axe.
    // the axe should take chunks out just like trees"): the shared model's voxels as material ids on its table (AIR
    // where a bite went), each column's top, and the mesh made of them (a clone of houseModel_, -1 until the first
    // lands) -- drawn, walked and struck in place of the shared model's (houseCarve, tickHouses, houseSolids)
    struct HouseHurt {
        std::vector<uint8_t> ids;
        std::vector<int16_t> colTop;
        int model = -1;
        std::future<VoxMesh> meshF;
        bool again = false;
    };
    struct House {
        double wx = 0.0, wz = 0.0;   // that corner: world x / z, local y
        float baseY = 0.0f;
        std::shared_ptr<HouseHurt> hurt;   // null: untouched
        bool axeTaken = false;              // its table's axe picked up (tickHouseAxes)
        int kind = 0;                       // which building (houseKinds_)
        bool doorOpen = false;              // its door (a kind with one -- HouseKind::doorModel): LMB swings it
        float doorAngle = 0.0f;             // ...where it is now, 0 shut .. kDoorOpenRad, eased (tickHouseDoors)
    };
    // THE BUILDINGS [B] PUTS UP (user 2026-11-02: "put the cabin in the vox file on the b keybind. then let me cycle through
    // the buildings using the scroll wheel"): 0 the fire lookout (game/assets/build/cabin.vox -- the spawn's and the table
    // axe's: houseModel_ and friends stay its), 1 the cozy log cabin (cozy_cabin.vox, the Desktop barrel.vox's "cabin").
    // Every house draws, walks, takes bites and mends on its own kind's model. footVox: how deep its bottom goes in.
    struct HouseKind {
        std::string name;
        int model = -1, snowModel = -1, sx = 0, sy = 0, sz = 0, snowSy = 0, footVox = 5;
        std::vector<int16_t> colTop;
        // ITS DOOR, when it has one (the cozy cabin's: cozy_cabin_door.vox, taken out of the cabin, its corner in the
        // cabin's voxels in cozy_cabin_door.txt): a model of its own, swung inward on its left edge. Shut, the walk meets
        // it -- closedVol/closedColTop are the cabin's voxels with the door's put back (houseVol, houseSolid)
        int doorModel = -1, doorSx = 0, doorSy = 0, doorSz = 0, doorAt[3] = {0, 0, 0};
        std::vector<uint8_t> closedVol;
        std::vector<int16_t> closedColTop;
    };
    static constexpr float kDoorOpenRad = 1.5708f;    // a quarter turn in
    static constexpr double kDoorSwingMs = 450.0;
    int houseDoorsShown_ = 0, houseDoorSettle_ = 0;
    double houseDoorOx_ = 0.0, houseDoorOz_ = 0.0;
    bool houseDoorsDirty_ = false;
    void loadHouseDoor(HouseKind *k, const std::string &voxFile, const std::string &txtFile);
    void houseDoorFrame(const House &h, Vec3 *mid, Vec3 *r, Vec3 *in) const;   // where its door is drawn now
    bool toggleHouseDoor();   // LMB on a door: open / shut
    void tickHouseDoors();
    std::vector<HouseKind> houseKinds_;
    int buildKind_ = 0;   // what the hologram is (the bare wheel steps it)
    const HouseKind &houseKind(const House &h) const { return houseKinds_[size_t(h.kind)]; }
    const House *lookoutHouse() const {   // the newest fire lookout -- the cabin /home, the spawn and a death go to
        // (none on a launcher's own map -- V2_HOUSES_FILE, fps.bat's camp: its lookouts are the map's, so the spawn, /home
        //  and a death stay at the place's home, spawn A -- user 2026-11-08)
        if (const char *e = std::getenv("V2_HOUSES_FILE"); e && *e) return nullptr;
        for (size_t i = houses_.size(); i-- > 0;)
            if (houses_[i].kind == 0) return &houses_[i];
        return nullptr;
    }
    bool addHouseKind(const VoxModel &mo, const std::string &name, int footVox, HouseKind *k);
    void addTowerBarrel(const House &h);    // run.bat's barrel on a lookout's floor (placeHouse, redo -- app_actions.cpp)
    void dropTowerBarrel(const House &h);   // ...and away with it (undo), unless something is stored in it
    void houseClearTrees(const House &h, bool on);   // no streamed tree through it (TreeStream::addNoPlace) -- app_actions.cpp
    std::vector<House> houses_;
    std::vector<House> housesRedo_;   // what Ctrl+Z took, newest last -- Ctrl+Shift+Z puts it back (a new placement clears it)
    std::vector<std::shared_ptr<HouseHurt>> housesGone_;   // a removed house's voxels, kept: a chip may still stand on them
    // THE SWING'S HOUSE (houseSwing): the struck voxel of which house, as caveHit_ is the cave's
    struct HouseHit {
        bool on = false;
        int house = -1, x = 0, y = 0, z = 0;
        Vec3 point{0.0f, 0.0f, 0.0f};
    };
    HouseHit houseHit_;
    void houseSwing(Swing *s);
    void houseSwingFrom(Swing *s, const Vec3 &eye, const Vec3 &dir, float reach);
    bool houseCarve(int radiusVox, std::vector<uint8_t> *spoil, int *n, Vec3 *at, float *yaw);
    int houseSaw(int y0, int y1);   // /housesaw: a test cut through every voxel of a run of rows
    int houseMend(int *lacking);    // LMB with the hammer: the cabin's lost wood put back from the voxel memory
    bool hammerMend();              // ...that click: the hammer in hand and the cabin under the crosshair
    bool houseCollapse(House &h);   // what a bite cut off from the ground comes away as a body (app_actions.cpp)
    void houseSolid(const House &h, Solid *s) const;
    int houseTraceSlot_ = -1, houseTraceFrame_ = 0;   // (V2_BODY_TRACE -- houseCollapse, pumpHouseMeshes)
    float houseTraceBaseY_ = 0.0f, houseTraceLeftTop_ = 0.0f;
    const uint8_t *houseVol(const House &h) const;   // h's voxels, nonzero solid (its own once hurt)
    bool pumpHouseMeshes();   // true: a mesh was swapped in
    // ...KEPT BETWEEN LAUNCHES (user 2026-10-30: "can you rememeber the location of the building when I leave the game"):
    // %LOCALAPPDATA%\voxelbit-houses-dev.txt, a line a house -- its place, world x / z, local y -- written on every
    // place and undo, read once the cabin is in (loadBuildHouse); other places' lines kept
    void saveHouses();
    void loadHouses();
    // THE CABIN'S SPAWN (user 2026-10-30: "you spawned me through the floor. make sure to spawn the player on the floor,
    // look out the window. let me type /home to go to the cabin spawn"): a spot on the model's top floor (a layer over
    // half solid) with solid floor all round the body and a man's headroom over it, facing the side whose wall is open
    // at eye height (a window), a step or two back from it -- found once from the voxels (findHouseSpot, loadBuildHouse);
    // houseSpotX_/Z_ metres from the corner, Y the floor's top over the base, Yaw the look. The middle was the stairwell
    bool houseSpotOk_ = false;
    float houseSpotX_ = 0.0f, houseSpotZ_ = 0.0f, houseSpotY_ = 0.0f, houseSpotYaw_ = 0.0f;
    void findHouseSpot(const std::vector<uint8_t> &v);
    bool cabinSpot(const House &h, Vec3 *feet, float *yaw) const;   // h's spot, the feet in this frame's local metres
    bool savedCabin(double *wx, double *wz) const;   // the newest cabin's corner (WORLD), read from its file before loadHouses
    std::vector<int16_t> houseColTop_;   // each column's top voxel + 1 (0 empty) -- Solid::col
    int houseModel_ = -1, houseSx_ = 0, houseSy_ = 0, houseSz_ = 0;
    int houseSnowModel_ = -1, houseSnowSy_ = 0;   // ...and its snow-dressed copy, what is drawn (loadBuildHouse)
    bool housesDirty_ = false;
    int housesShown_ = 0;
    // THE AXE ON THE CABIN'S TABLE (user 2026-10-31: "theres an axe on a table. when the user left clicks the axe, the player
    // picks it up. have it be a smoother transition"): Cabin 2's AXE piece, set apart by tools/flatten_vox.py --apart into
    // game/assets/build/cabin_axe.vox, its corner in the cabin's voxels in cabin_axe.txt -- drawn on every placed cabin's
    // table (kHouseAxeSlot0 + the house) until it is taken; LMB on it and it rises off the table and glides into the hand
    // (houseAxeFly_), and the hand holds the stone axe
    int houseAxeModel_ = -1, houseAxeSx_ = 0, houseAxeSy_ = 0, houseAxeSz_ = 0;
    int houseAxeAt_[3] = {0, 0, 0};
    // ...AND BACK (user 2026-11-02: "the axe can right click on the bench (where the axe originally was) to place it back
    // down where it was. make the transition smooth"): RMB on its empty place with the stone axe in hand -- it leaves the
    // hand and glides the same arc the other way, landing lying flat where it was (`back`)
    struct HouseAxeFlight {
        int house = -1;   // -1: none flying
        double t0 = 0.0;
        Vec3 from{0.0f, 0.0f, 0.0f};
        bool back = false;   // hand -> table
    };
    HouseAxeFlight houseAxeFly_;
    bool houseAxesDirty_ = true;
    int houseAxesShown_ = 0;
    Vec3 houseAxeMid(const House &h) const;
    void tickHouseAxes();
    bool pickUpHouseAxe();
    bool putBackHouseAxe();
    int houseAxeUnderCrosshair(bool taken, float slackM) const;   // a lookout's axe place on the crosshair (-1: none)
    Vec3 buildCorner_{0.0f, 0.0f, 0.0f};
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
    bool escQuitArmed_ = false;   // (the second Esc: quits on its RELEASE, unless Right Shift came with it -- app_input.cpp)
    // ...AND THE TWO FRUIT, which are kit slots on exactly the wheat's terms:
    // loaded at start-up, stowed, and given by picking one in the world.
    int appleTool_ = -1, orangeTool_ = -1;
    int carrotTool_ = -1, onionTool_ = -1;   // the pulled-up carrot and onion (pickCarrot)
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
    int featherTool_ = -1;   // held while the crafting grid is open -- see setCraftOpen (the hammer, since 2026-10-28)
    int invHandTool_ = -1;   // ...and the inventory's: a feather of the menu's own, not the one you carry (2026-10-28)
    // the menus' own hand tools -- never yours: not saved, not in the inventory's rows, not given by name
    bool menuHandTool(int i) const { return i >= 0 && (i == featherTool_ || i == invHandTool_); }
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
    // where the player starts, and respawns, with no ground under them
    // (VoxelTerrain::groundless, 2026-10-09)
    static constexpr float kSpawnAirM = 60.0f;
    // THE STREAMED GROUND (world/clipground.h) -- the streaming test
    ClipGround clip_;
    TreeStream trees_;   // the lidar trees, by region (world/treestream.h)
    std::future<TreeStream::ModelGen> treeGen_;   // ...their models, growing on a worker during the boot (onLoad)
    std::future<bool> audioOpen_;                  // the sound, opening on a worker during the boot (openAudio)
    bool openAudio();
    GroundMesh gmesh_;   // ...and its triangles for the bounce and sun rays (world/groundmesh.h)
    float spawnAir_ = kSpawnAirM;   // V2_SPAWN_AIR, a test knob
    double clipLogT_ = 0.0;
    int clipRebases_ = 0;
    void tickClip(Falcor::RenderContext *ctx);
    // -- THE DOME (the Kebler prototype, user 2026-10-10: "put a hexagon dome
    //    around the area so the player cant leave"; the hex-panel dome is the one
    //    piece kept from b2aeb410). Centred on the data's middle at its LOWEST
    //    ground, so the whole dome stands over the place; drawn by the tone map
    //    (domeCover), and the body is held inside it (holdInDome). Its centre is
    //    kept in WORLD metres: the local frame re-bases every kRebaseM.
    static constexpr float kDomeSkinM = 0.5f;   // how far inside the surface the body stops
    double domeWX_ = 0.0, domeWY_ = 0.0, domeWZ_ = 0.0;
    bool domeOn() const { return opt_.domeRadius > 0.0f && clip_.ok; }
    Vec3 domeLocal() const {
        return Vec3(float(domeWX_ - clip_.originX), float(domeWY_), float(domeWZ_ - clip_.originZ));
    }
    void tickCamPath();   // --cam-path, platform/app_capture.cpp
    void holdInDome() {
        if (!domeOn() || world_.staged() || world_.levelOn()) return;   // (the deck and the level: not the wood's dome)
        const Vec3 c = domeLocal();
        const Vec3 v = player_.pos - c;
        const float l = length(v), r = opt_.domeRadius - kDomeSkinM;
        if (l > r) player_.pos = c + v * (r / l);
    }
    static constexpr float kShotHeardM = 150.0f;   // (60 until 2026-11-19 -- "all life should sprint away": a rifle carries)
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

