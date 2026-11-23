// ---------------------------------------------------------------------------
// app_sun.cpp -- the BODIES of the ForestApp methods declared in world/app_sun.inl.
//
// The class is still declared in platform/app.h with world/app_sun.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "platform/obsrec.h"   // (the record key driving OBS)

namespace v2 {

bool ForestApp::syncSunToSky() {
    const Vec3 want = (atmo_.enabled && atmo_.available())
                          ? atmo_.sunTransmittance(world_.sky.sunDir())
                          : Vec3(-1.0f, -1.0f, -1.0f);
    const Vec3 had = world_.sky.sunTransOverride;
    if (fabsf(want.x - had.x) + fabsf(want.y - had.y) + fabsf(want.z - had.z) < 1e-6f)
        return false;
    world_.sky.sunTransOverride = want;
    return true;
}

bool ForestApp::applySun(bool force) {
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
    world_.sky.setMoon(clock_.moonAzimuthDeg(), clock_.moonElevationDeg());   // (the sun's path, half a day on)
    world_.sky.setSun(az, el);
    // AFTER setSun, because it needs the direction setSun just computed --
    // and then setSun again, because the colour it produces is baked by the
    // fit rather than read per frame. Two rebuilds only on the frames the
    // sun actually moved, which applySun has already established.
    if (syncSunToSky()) world_.sky.setSun(az, el);
    return true;
}

std::string ForestApp::recordingsDir() {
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

std::string ForestApp::scratchTakeDir() {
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

std::string ForestApp::outputPath(const char *fmt, int *counter) {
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

void ForestApp::tickScreenshot(Falcor::RenderContext *ctx) {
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

void ForestApp::toggleRecording() {
    ++recAsks_;
    // THE KEY DRIVES OBS (user 2026-11-22: "I want to import a new video recording... as ours doesnt work great" -> "Drive
    // OBS from the game"; ours was choppy and slowed the game): Enter / F9 start and stop OBS recording a Game Capture of
    // this window (platform/obsrec.h). A scripted take (--rec, the loading screen's), a hidden run, and V2_RECORDER=builtin
    // keep the in-game recorder below
    if (obsrec::enabled() && !opt_.background && opt_.recSeconds <= 0.0f && !opt_.recTest && !recorder_.recording() &&
        !recorder_.busy() && getWindow()) {
        if (obsrec::busy()) {
            consoleMsg_ = "obs: still answering the last press";
            consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
            return;
        }
        consoleMsg_ = obsrec::active() ? "obs: stopping..." : "obs: starting...";
        consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
        obsrec::toggle((void *)getWindow()->getApiHandle());
        return;
    }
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
    // THE WINDOW AS THE SCREEN SHOWS IT (user 2026-11-16: "build window recording" -- frame generation's frames in the
    // take; Recorder::screenHwnd): not in a --background run (nothing on a screen) and not for a lock-step take (each
    // rendered frame IS its slot there -- vr.bat's loop, V2_REC_LOCKSTEP's website footage)
    {
        static const bool recLock = std::getenv("V2_REC_LOCKSTEP") != nullptr;
        const bool lockstep = vrLoopSec() > 0.0 || recLock;
        // (V2_REC_SCREEN=force: even in a --background run -- the test of the screen take's clock and fallback, hidden)
        const char *rs = std::getenv("V2_REC_SCREEN");
        const bool force = rs && std::strcmp(rs, "force") == 0;
        recorder_.screenHwnd =
            ((!opt_.background || force) && !lockstep && getWindow()) ? (void *)getWindow()->getApiHandle() : nullptr;
    }
    // A SCREEN TAKE AT THE SCREEN'S OWN RATE (user 2026-11-19: "when recording footage the playback is still lagging... its
    // not keeping up with the fps in game.... double check that frame generation is playing on playback as well"): the
    // takes DID hold frame generation's frames (earth.log: 1845 of 1886 from the screen) -- but at 60 a second, against a
    // 120 Hz monitor the game fills with ~150. The window's monitor's refresh now (59 -> 60, 119 -> 120 ...), 60..120;
    // an asked --rec-fps (anything but the default 60) and every engine-frame take keep theirs
    int takeFps = opt_.recFps;
    if (recorder_.screenHwnd && opt_.recFps == 60) {
        HMONITOR mon = ::MonitorFromWindow((HWND)recorder_.screenHwnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof mi;
        DEVMODEW dm{};
        dm.dmSize = sizeof dm;
        if (mon && ::GetMonitorInfoW(mon, &mi) && ::EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmDisplayFrequency > 1) {
            const int hz = int(dm.dmDisplayFrequency) + (int(dm.dmDisplayFrequency) % 10 == 9 ? 1 : 0);
            takeFps = std::clamp(hz, 60, 120);
        }
        // ...NEVER PAST WHAT H.264 TAKES (user 2026-11-19, the same evening: "when pressing enter it doesnt record anymore"
        // -- every 3820x1990 take at 120 came out 0 frames, "did not produce a usable file"): the encoder's highest level
        // carries ~4K at 60 (3840 x 2160 x 60 pixels a second), so a take's rate is held under that for its size -- 4K
        // stays 60, a 1440p window may go to 120
        const double px = double(tracer_.displayWidth()) * double(std::max(1, tracer_.displayHeight()));
        const int maxFps = int(std::floor(3840.0 * 2160.0 * 60.0 / std::max(1.0, px)));
        // ...AND A WHOLE SHARE OF THE SCREEN'S RATE (user 2026-11-19: "the playback is STILL not performing well" -- the cap
        // above made a 3820x1990 take 65 fps, and 65 frames on a 120 Hz screen are shown one and two refreshes by turns: a
        // judder however fast it decodes). The screen's rate, or a half, a third, a quarter of it -- the highest that fits
        const int hz = takeFps;
        takeFps = 30;
        for (int div = 1; div <= 4; ++div)
            if (hz % div == 0 && hz / div <= maxFps && hz / div >= 30) {
                takeFps = hz / div;
                break;
            }
    }
    if (!recorder_.start(name, tracer_.displayWidth(), tracer_.displayHeight(),
                         opt_.recMaxWidth, takeFps, 1, nowSec)) {
        std::fprintf(stderr, "v2: could not start recording\n");
        return;
    }
    vrLoopRecT0_ = nowSec, vrLoopRecN_ = 0;   // (the loop take's clock -- vrLoopSec, app_frame)
    std::printf("v2: recording to %s -- %dx%d @ %d fps (F9 again to stop)\n", name,
                recorder_.captureWidth(), recorder_.captureHeight(), takeFps);
    std::fflush(stdout);
}

void ForestApp::onTakeSaved(const vb::Take &take, double nowSec) {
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

void ForestApp::tickEditArgs() {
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
        if (opt_.editTest) videoEdit_.togglePlay();   // the preview first -- see the script below
        // V2_EDIT_LAYER=<file>: --edit-test brings a second file in as a layer at 40 % size -- the tracks and
        // the composited export (2026-10-14, "multiple layers of video and sound like davinci resolve")
        if (opt_.editTest)
            if (const char *layer = std::getenv("V2_EDIT_LAYER")) videoEdit_.importFile(layer, 0.4f);
        return;
    }
    // --edit-test's PREVIEW SCRIPT (2026-10-12, the lag): play 3 s, then drag the playhead BACKWARD through the
    // take for 2 s (every step a seek), let go, settle 1 s -- run with V2_EDIT_PROBE=1 to see what each costs
    // the render thread -- and only then the export.
    if (editStage_ == 1 && opt_.editTest && editScriptT0_ > 0.0) {
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count() -
                         editScriptT0_;
        const int64_t n = videoEdit_.frameCount();
        // (V2_EDIT_TEST_PLAY_S=<s>: how long the script plays before it drags -- 3 s, or longer to measure the playback)
        static const double playS = [] { const char *e = std::getenv("V2_EDIT_TEST_PLAY_S"); return e ? std::max(1.0, std::atof(e)) : 3.0; }();
        if (t < playS) return;
        if (t < playS + 2.0) {
            if (videoEdit_.isPlaying()) videoEdit_.togglePlay();
            videoEdit_.testScrubTo(int64_t(double(n) * (0.9 - 0.4 * (t - playS))));
            return;
        }
        videoEdit_.testRelease();
        if (t < playS + 3.0 || videoEdit_.importing()) return;
        editScriptT0_ = -1.0;
        // Two separated quarters, so the export has to jump a gap and
        // butt two clips together -- the one thing a single range
        // would never exercise.
        videoEdit_.setClips({{n / 8, 3 * n / 8}, {5 * n / 8, 7 * n / 8}});
        videoEdit_.startExportNow();
        return;
    }
    if (editStage_ == 1 && opt_.editTest && editScriptT0_ == 0.0) {
        editScriptT0_ = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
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

}  // namespace v2
