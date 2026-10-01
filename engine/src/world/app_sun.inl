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
    bool syncSunToSky() {
        const Vec3 want = (atmo_.enabled && atmo_.available())
                              ? atmo_.sunTransmittance(world_.sky.sunDir())
                              : Vec3(-1.0f, -1.0f, -1.0f);
        const Vec3 had = world_.sky.sunTransOverride;
        if (fabsf(want.x - had.x) + fabsf(want.y - had.y) + fabsf(want.z - had.z) < 1e-6f)
            return false;
        world_.sky.sunTransOverride = want;
        return true;
    }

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

    bool applySun(bool force) {
        const float el = clock_.elevationDeg();
        const float az = clock_.azimuthDeg();
        // THE PHASE IS PART OF THE "HAS ANYTHING CHANGED" TEST. It runs on its
        // own clock, hundreds of times slower than the sun.s elevation, so
        // leaving it out meant the moon only ever changed face when the sun
        // happened to move enough -- and never at all on a paused night.
        // Scaled up because a phase delta is tiny in absolute terms.
        const float ph = opt_.moonPhaseGiven
                             ? opt_.moonPhase
                             : (clock_.days + clock_.tday) / Sky::MOON_PERIOD_DAYS;
        const float moved =
            fabsf(el - sunEl_) + fabsf(az - sunAz_) + fabsf(ph - moonPh_) * 720.0f;
        if (!force && moved < 0.02f) return false;
        sunEl_ = el;
        sunAz_ = az;
        moonPh_ = ph;
        world_.sky.setMoonPhase(ph * Sky::MOON_PERIOD_DAYS);
        world_.sky.setSun(az, el);
        // AFTER setSun, because it needs the direction setSun just computed --
        // and then setSun again, because the colour it produces is baked by the
        // fit rather than read per frame. Two rebuilds only on the frames the
        // sun actually moved, which applySun has already established.
        if (syncSunToSky()) world_.sky.setSun(az, el);
        return true;
    }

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
    static std::string recordingsDir() {
        std::error_code ec;
        if (const char *home = std::getenv("VOXELBIT_HOME")) {
            if (*home) {
                const std::string want = std::string(home) + "/recordings";
                if (std::filesystem::exists(want, ec) ||
                    std::filesystem::create_directories(want, ec))
                    return want;
            }
        }
        if (std::filesystem::exists("recordings", ec) ||
            std::filesystem::create_directories("recordings", ec))
            return "recordings";
        return std::string();
    }

    // WHERE A TAKE FOR THE EDITOR IS WRITTEN: %TEMP%/voxelbit/takes, not the
    // recordings folder -- the take is the editor's working copy, and only
    // export files anything (see VideoEditor::setScratchDir). Anything a
    // crash left in it a day ago is swept on the way in. Empty if there is no
    // temp folder, and then the take goes to recordings as it always did.
    static std::string scratchTakeDir() {
        std::error_code ec;
        const std::filesystem::path tmp = std::filesystem::temp_directory_path(ec);
        if (ec || tmp.empty()) return std::string();
        const std::filesystem::path dir = tmp / "voxelbit" / "takes";
        if (!std::filesystem::exists(dir, ec) && !std::filesystem::create_directories(dir, ec)) return std::string();
        static bool swept = false;
        if (!swept) {
            swept = true;
            const auto now = std::filesystem::file_time_type::clock::now();
            for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
                std::error_code ec2;
                const auto t = std::filesystem::last_write_time(e.path(), ec2);
                if (!ec2 && now - t > std::chrono::hours(24)) std::filesystem::remove(e.path(), ec2);
            }
        }
        return dir.generic_string();
    }

    static std::string outputPath(const char *fmt, int *counter) {
        std::error_code ec;
        const std::string into = recordingsDir();
        const bool dir = !into.empty();
        char name[64];
        for (int guard = 0; guard < 10000; ++guard) {
            std::snprintf(name, sizeof(name), fmt, *counter);
            ++*counter;
            std::string path = dir ? (into + "/" + name) : std::string(name);
            if (!std::filesystem::exists(path, ec)) return path;
        }
        return dir ? (into + "/" + name) : std::string(name);
    }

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
    int screenshotWait_ = 0;   // frames until the copy taken at the blit is read -- see app_frame
    int screenshotIndex_ = 0;
    void tickScreenshot(Falcor::RenderContext *ctx) {
        if (screenshotWait_ <= 0 || --screenshotWait_ > 0) return;
        const std::string path = outputPath("v2_screenshot_%03d.png", &screenshotIndex_);
        if (tracer_.takeCapture(ctx, path)) {
            std::printf("v2: screenshot %s (%dx%d)\n", path.c_str(), tracer_.shotWidth(), tracer_.shotHeight());
            const size_t slash = path.find_last_of("/\\");
            consoleMsg_ = "screenshot saved -- " + (slash == std::string::npos ? path : path.substr(slash + 1));
        } else {
            std::printf("v2: could not write the screenshot %s\n", path.c_str());
            consoleMsg_ = "screenshot failed";
        }
        std::fflush(stdout);
        consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
    }

    // -----------------------------------------------------------------------
    // R. One key, two states: the second press stops, and the file is written.
    // -----------------------------------------------------------------------
    void toggleRecording() {
        ++recAsks_;
        if (recorder_.recording()) {
            recorder_.stop();
            std::printf("v2: recording stopped -- encoding\n");
            std::fflush(stdout);
            return;
        }
        // Still writing the last one. Refuse rather than queue: two sink
        // writers and two encoder threads for one hardware encoder is a way to
        // make both takes worse.
        if (recorder_.busy()) {
            std::printf("v2: still finishing the last take\n");
            std::fflush(stdout);
            return;
        }

        if (tracer_.displayWidth() <= 0) return;

        // A TAKE FOR THE EDITOR IS SCRATCH -- see scratchTakeDir. A scripted
        // one (--rec, --rec-test) has no editor and is the product, so it is
        // filed in recordings as before.
        std::string take;
        const std::string scratch =
            opt_.recSeconds > 0.0f || opt_.recTest ? std::string() : scratchTakeDir();
        if (!scratch.empty()) {
            videoEdit_.setScratchDir(scratch);
            char nm[64];
            std::error_code ec;
            do {
                std::snprintf(nm, sizeof(nm), "/v2_take_%03d.mp4", takeIndex_++);
                take = scratch + nm;
            } while (std::filesystem::exists(take, ec) && takeIndex_ < 100000);
        } else
            take = outputPath("v2_take_%03d.mp4", &takeIndex_);
        const char *name = take.c_str();
        const double nowSec =
            std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        if (!recorder_.start(name, tracer_.displayWidth(), tracer_.displayHeight(),
                             opt_.recMaxWidth, opt_.recFps, 1, nowSec)) {
            std::fprintf(stderr, "v2: could not start recording\n");
            return;
        }
        std::printf("v2: recording to %s -- %dx%d @ %d fps (F9 again to stop)\n", name,
                    recorder_.captureWidth(), recorder_.captureHeight(), opt_.recFps);
        std::fflush(stdout);
    }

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
    void onTakeSaved(const vb::Take &take, double nowSec) {
        savedTake_ = take;
        savedAt_ = nowSec;
        if (opt_.recSeconds > 0.0f || opt_.recTest) return;
        openVideoEditor(take);
        // The editor names the take in its own header; the fading line would
        // only be waiting underneath it for when it closes.
        if (videoEdit_.isOpen()) {
            savedTake_ = vb::Take{};
        } else if (videoEdit_.isScratch(take.path)) {
            // NO EDITOR TO OWN IT, so it is filed after all: a take nobody can
            // export is still a take nobody should lose.
            std::error_code ec;
            const std::string to = outputPath("v2_take_%03d.mp4", &takeIndex_);
            std::filesystem::rename(take.path, to, ec);
            if (ec) {
                std::filesystem::copy_file(take.path, to, ec);
                if (!ec) std::filesystem::remove(take.path, ec);
            }
            if (!ec) savedTake_.path = to;
        }
    }

    // --edit FILE and --edit-test FILE, once there is a picture to draw over.
    void tickEditArgs() {
        if (opt_.editPath.empty() || tracer_.displayWidth() <= 0) return;
        if (editStage_ == 0) {
            editStage_ = 1;
            vb::Take t;
            t.path = opt_.editPath;
            openVideoEditor(t);
            if (!videoEdit_.isOpen()) {
                if (opt_.editTest) askShutdown(1);
                editStage_ = 2;
                return;
            }
            if (opt_.editTest) {
                // Two separated quarters, so the export has to jump a gap and
                // butt two clips together -- the one thing a single range
                // would never exercise.
                const int64_t n = videoEdit_.frameCount();
                videoEdit_.setClips({{n / 8, 3 * n / 8}, {5 * n / 8, 7 * n / 8}});
                videoEdit_.startExportNow();
            }
            return;
        }
        if (editStage_ == 1 && opt_.editTest && !videoEdit_.exporting()) {
            editStage_ = 2;
            const bool ok = !videoEdit_.lastSaved().empty();
            std::printf("v2: edit-test %s %s\n", ok ? "wrote" : "FAILED",
                        videoEdit_.lastSaved().c_str());
            std::fflush(stdout);
            askShutdown(ok ? 0 : 1);
        }
    }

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
