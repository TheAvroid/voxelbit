// app_sun.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: sun, sky, night, and screen recording
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // Push the clock's sun into the sky, and say whether it moved enough to
    // matter.
    //
    // THE THRESHOLD IS THE POINT. At 1x the sun sweeps 0.3 degrees a second, so
    // every single frame moves it a little and a naive "did it change?" would
    // throw the accumulation away sixty times a second and never let a still
    // frame converge at all.
    // -----------------------------------------------------------------------
    // THE SUN'S COLOUR FOLLOWS WHICHEVER SKY IS ON, through the same air the
    // dome is integrated through. Negative hands sky.h back to its own
    // Kasten-Young fit, so the Preetham path stays bit-for-bit what it was.
    //
    // Its own function because there are TWO places that place the sun -- the
    // day/night clock, and --sun-az/--sun-el on the offline path -- and the
    // offline one deliberately never runs applySun. Returns whether the value
    // changed, so the caller only pays for a rebuild when it has to.
    bool syncSunToSky();

    // -----------------------------------------------------------------------
    // IS THE SUN DOWN? -- the fireflies' whole existence, and ONE reading of it.
    //
    // OFF THE SKY AND NOT OFF THE CLOCK, which is the difference between a test
    // that is right on both paths and one that is right on the interactive one.
    // The clock drives the sun while the viewer is running; an OFFLINE render
    // takes its sun from --sun-az/--sun-el and leaves the clock at its default
    // (see the note over the --water-flags branch in onLoad -- "the clock is a
    // VIEWER concept"). So `--out --time 23` asked for midnight and the report
    // said "daylight -- none expected", which is the report being asked the
    // wrong question.
    //
    // world_.sky is what actually lit the frame, both ways round. To render
    // fireflies offline, name the sun: --sun-el -10.
    //
    // A SHADE BELOW THE HORIZON rather than at it, so they come up as the light
    // goes rather than the instant it crosses zero. v1 swaps its flyer band on
    // the sun vector's own sign at -0.06, which is this angle.
    bool isNight() const { return world_.sky.elevationDeg() < -3.4f; }

    bool applySun(bool force);

    // -----------------------------------------------------------------------
    // The night level, fanned out to the two lights it is a master over.
    //
    // BOTH OF THEM HAVE TO BE PUSHED, and neither pushes itself on a paused
    // night -- which is exactly the state somebody tuning this is in. The
    // moon's key reaches the GPU only through setSun, and the floor only
    // through a sky-view rebuild that is skipped on every frame the sun has not
    // moved. Without these two lines a paused midnight would take the new value
    // and go on showing the old picture until something else moved the sun.
    void applyNightLevel() {
        world_.sky.moonKeyScale = moonKeyBase_ * nightLevel_;
        atmo_.nightFloor = nightFloorBase_ * nightLevel_;
        applySun(true);
        atmo_.invalidate();
        invalidate();
    }

    // -----------------------------------------------------------------------
    // Opening the menu hands the mouse back, and closing it takes it again if
    // it had it. A menu you can see but not point at is worse than no menu.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHERE A TAKE OR A SCREENSHOT GOES: the recordings folder, not the
    // working directory.
    //
    // v2.bat deliberately runs the exe from the repo root so that output lands
    // "next to the launcher where it can be found", and for one screenshot that
    // was right. It stops being right the moment the recorder exists: a
    // afternoon of takes and shots buries the repo root in v2_take_004.mp4 and
    // has to be swept up by hand. recordings/ already existed for exactly this
    // sort of thing.
    //
    // AND IT NEVER OVERWRITES. The counters start at zero every run, so before
    // this a second session quietly wrote over the first one's v2_take_000.mp4
    // -- which mattered little when the file was in your face at the repo root
    // and matters a great deal once takes accumulate somewhere tidy. The index
    // walks forward until it finds a name nobody is using.
    //
    // Falling back to the working directory if the folder cannot be made:
    // losing a recording because a directory was read-only would be a worse
    // failure than putting it in the wrong place.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHERE A TAKE GOES, AND WHY IT IS NOT JUST "recordings".
    //
    // Relative to the working directory is right for a developer -- that is
    // the repo, and every take this engine has ever made is in
    // voxelbit/recordings. It is WRONG for a player: the launcher runs the
    // game from its unpack root under %LOCALAPPDATA%, so a packaged take was
    // written to a folder named after a build hash that the next build is
    // entitled to delete. The recording worked; it was simply gone.
    //
    // VOXELBIT_HOME is the directory voxelbit.exe sits in -- the one the
    // player chose -- and the launcher sets it. Unset for a direct run, which
    // keeps the developer's behaviour exactly as it was.
    //
    // IT FALLS BACK RATHER THAN FAILING. voxelbit.exe may sit somewhere
    // unwritable (Program Files, a read-only share), and a take that cannot be
    // filed is still a take worth keeping -- so the working directory remains
    // the last resort.
    // -----------------------------------------------------------------------
    static std::string recordingsDir();

    // WHERE A TAKE FOR THE EDITOR IS WRITTEN: %TEMP%/voxelbit/takes, not the
    // recordings folder -- the take is the editor's working copy, and only
    // export files anything (see VideoEditor::setScratchDir). Anything a
    // crash left in it a day ago is swept on the way in. Empty if there is no
    // temp folder, and then the take goes to recordings as it always did.
    static std::string scratchTakeDir();

    static std::string outputPath(const char *fmt, int *counter);

    // mm:ss for the REC badge. Not the editor's timecode helper: that one
    // carries tenths, which on a badge that is already pulsing is a digit
    // flickering in the corner of the eye for no information at all.
    static std::string clockLabel(double seconds) {
        const int t = int(seconds < 0.0 ? 0.0 : seconds);
        char b[16];
        std::snprintf(b, sizeof(b), "%02d:%02d", t / 60, t % 60);
        return b;
    }

    // -----------------------------------------------------------------------
    // 6. A SCREENSHOT, written from the tracer's displayed frame -- the same
    // picture --shot writes, so no crosshair and no interface -- into the
    // recordings folder beside the takes, numbered like them.
    // -----------------------------------------------------------------------
    bool screenshotAsk_ = false;
    double chopAtX_ = 0.0, chopAtZ_ = 0.0;   // /chopgo's tree, WORLD metres (/standing reports what is drawn there)
    bool chopAt_ = false;
    int screenshotWait_ = 0;   // frames until the copy taken at the blit is read -- see app_frame
    int screenshotIndex_ = 0;
    void tickScreenshot(Falcor::RenderContext *ctx);

    // -----------------------------------------------------------------------
    // R. One key, two states: the second press stops, and the file is written.
    // -----------------------------------------------------------------------
    void toggleRecording();

    // -----------------------------------------------------------------------
    // A take that has finished encoding -- and the editor opens on it.
    //
    // (user 2026-09-27: "when the user presses r to record, then r again to
    //  finish, have it automatically open the video editor with the video in
    //  it already. look to the original v1".)
    //
    // v1 did exactly this (veLoadBlob: "pop the editor open so a fresh capture
    // is ready to trim"). v7 had it too and it was removed on 2026-09-06 at the
    // user's word -- "just automatically download the file ... remove the video
    // editor ui menu" -- which is why this used to say the file was the whole
    // product. It is asked for again, so the panel is back; the file is still
    // written first and exactly as before, so closing the editor without
    // touching anything leaves the take where it always was.
    //
    // NOT FOR A SCRIPTED TAKE. --rec exits the moment the take is written and
    // --rec-test is counting key presses; neither has anyone to edit anything.
    // -----------------------------------------------------------------------
    void onTakeSaved(const vb::Take &take, double nowSec);

    // --edit FILE and --edit-test FILE, once there is a picture to draw over.
    void tickEditArgs();

    // -----------------------------------------------------------------------
    // THE CONSOLE, AND WHAT /locate DOES.
    //
    // The biomes are bands running north-south and repeating forever, so every
    // one of them is somewhere specific and "take me there" is a well-posed
    // request: walk east from the pine band's centre and you reach the birch
    // band's. /locate finds the NEAREST band of the named kind rather than a
    // fixed coordinate, so it is a short hop from wherever you are standing
    // instead of a trip back to the origin.
    //
    // ADDING A BIOME IS ONE ROW IN THIS TABLE. That is the point of writing it
    // as a table at all -- the parser, the completion in the error message and
    // the teleport all read it, so a new wood cannot be half-registered.
    // -----------------------------------------------------------------------
    struct BiomeName { const char *name; const char *alias; Biome biome; };
