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

// THE WATCHER'S SHOT (V2_SHOT_WATCH=<folder> -- user 2026-11-30: "would it be possible to take my game that Im running and
// have a watcher looking at the scene ... and make changes in real time until it is solved" -> "go ahead and build it"):
// twice a second the game looks for <folder>\shot.req; when it is there it is deleted and the next frame -- as [6] takes
// it, the picture without the interface -- is written to <folder>\live.png, then <folder>\live.txt with where it was
// taken (local x y z, yaw, pitch; the map's origin). No message on screen, nothing else touched. Unset: nothing
static std::string gWatchOut;
void ForestApp::tickScreenshot(Falcor::RenderContext *ctx) {
    {   // THE BODY IN FIRST PERSON (app_frame.cpp gBodyFPHide): the head and the arms stay a shadow, the rest is drawn
        extern unsigned char gBodyFPHide[16];
        for (int k = 0; k < 16; ++k) gBodyFPHide[k] = 0;
        // (...ONLY IN THE CANOE, and its hips and legs only -- user 2026-12-01, a look down in first person: the chest
        //  filled the view under the eye and a hand stood beside it -> "just show the body when in the canoe")
        extern int gBodyFPShow;
        gBodyFPShow = 0;   // (...AND NOT IN THE CANOE EITHER -- user 2026-12-01: "actually remove the body now from the canoe")
        for (const char *nm : {"head", "chest", "upperarm_l", "upperarm_r", "lowerarm_l", "lowerarm_r", "hand_l", "hand_r"}) {
            const int i = playerBody_.partOf(nm);
            if (i >= 0 && i < 15) gBodyFPHide[i] = 1;
        }
        gBodyFPHide[15] = 1;   // (the spare: the fist's tool shadow -- World::setHeldInstance)
    }
    {   // THE OAR IN THE WATER'S AIM (app_frame.cpp oarAimed): the canoe's right and its waterline, each frame while in one
        extern float gOarAim[4];
        if (car_.on && car_.shown && carSpec_.name == "canoe") {
            const float th = car_.yaw;   // (forward (sin, 0, cos); his right = forward x up)
            gOarAim[0] = -std::cos(th), gOarAim[1] = std::sin(th), gOarAim[2] = car_.pos.y, gOarAim[3] = 1.0f;
        } else {
            gOarAim[3] = 0.0f;
        }
    }
    static const char *watchDir = std::getenv("V2_SHOT_WATCH");
    static int watchTick = 0;
    if (watchDir && *watchDir && ++watchTick >= 30) {
        watchTick = 0;
        std::error_code ec;
        const std::string req = std::string(watchDir) + "\\shot.req";
        if (gWatchOut.empty() && !screenshotAsk_ && screenshotWait_ <= 0 && std::filesystem::exists(req, ec)) {
            std::filesystem::remove(req, ec);
            gWatchOut = std::string(watchDir) + "\\live.png";
            screenshotAsk_ = true;
        }
        // ...AND A CONSOLE LINE (2026-12-01, the black blobs: the watcher asks the running game what it holds): <folder>\cmd.req's
        // first line run as typed in the console (runCommand, no '/'), its answer to <folder>\cmd.out. Quietly, as the shot
        const std::string creq = std::string(watchDir) + "\\cmd.req";
        if (std::filesystem::exists(creq, ec)) {
            char line[512] = {};
            if (FILE *f = std::fopen(creq.c_str(), "rb")) {
                if (!std::fgets(line, sizeof line, f)) line[0] = 0;
                std::fclose(f);
            }
            std::filesystem::remove(creq, ec);
            std::string cmd(line);
            while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == ' ')) cmd.pop_back();
            if (!cmd.empty() && cmd.front() == '/') cmd.erase(cmd.begin());
            std::string ans;
            if (cmd.rfind("laketop", 0) == 0 && clip_.ok) {   // TEMP: LAKETOP X Z -- the lake top the columns hold vs the ground's top, 5 x 5 at 1 m
                double gx = 0.0, gz = 0.0;
                std::sscanf(cmd.c_str() + 7, "%lf %lf", &gx, &gz);
                ans = "laketop (lake top - ground top, m; '-' no lake; ground top m) at " + std::to_string(int(gx)) + " " + std::to_string(int(gz)) + "\n";
                for (int j = -2; j <= 2; ++j) {
                    for (int i = -2; i <= 2; ++i) {
                        const double wx = gx + i, wz = gz + j;
                        const double lx = wx - clip_.originX, lz = wz - clip_.originZ;
                        const int lt = clip_.lakeTopVox(int(std::floor(lx / ClipGround::kCell0)), int(std::floor(lz / ClipGround::kCell0)));
                        uint32_t v = 0;
                        const bool got = clip_.texelAny(wx, wz, &v);
                        const float gt = got ? float(v & 0xFFFFu) * 0.1f : -1.0f;
                        char b[48];
                        if (lt == ClipGround::kNoLake) std::snprintf(b, sizeof b, "  -  (%6.1f)", double(gt));
                        else std::snprintf(b, sizeof b, " %5.2f(%6.1f)", double(float(lt + 1) * 0.1f - gt), double(gt));
                        ans += b;
                    }
                    ans += "\n";
                }
            } else if (cmd.rfind("meshvx", 0) == 0 && clip_.ok) {   // TEMP: MESHVX X Z -- ring 0/1's vertex height there (GroundMesh::gather's rule) vs the drawn top
                double gx = 0.0, gz = 0.0;
                std::sscanf(cmd.c_str() + 6, "%lf %lf", &gx, &gz);
                DemTiles &dt = const_cast<DemTiles &>(clip_.demTiles());
                char b[400];
                ans = "meshvx at " + std::to_string(int(gx)) + " " + std::to_string(int(gz)) + " (m over the datum)\n";
                for (int r = 0; r <= 1; ++r) {
                    const double cell = r == 0 ? 1.0 : 4.0;
                    const DemTiles::View v = dt.view(0, gx - cell - 1.0, gz - cell - 1.0, gx + cell + 1.0, gz + cell + 1.0);
                    float lo = 1e30f;
                    const int reach = int(std::lround(cell));
                    for (int q = -reach; q <= reach; ++q)
                        for (int p = -reach; p <= reach; ++p) lo = std::min(lo, v.heightM(gx + p, gz + q));
                    const float sl = clip_.shoreLowM(gx - cell, gz - cell, gx + cell, gz + cell);
                    const float dl = clip_.drawnLowM(gx - cell, gz - cell, gx + cell, gz + cell);
                    uint32_t tv = 0;
                    const float top = clip_.texelAny(gx, gz, &tv) ? float(tv & 0xFFFFu) * 0.1f : -1.0f;
                    std::snprintf(b, sizeof b, "  ring %d: DEM low %.2f, shoreLow %.2f, drawnLow %.2f -> vertex %.2f | drawn top here %.2f\n", r,
                                  double(lo), double(sl > 1e29f ? -1.0f : sl), double(dl > 1e29f ? -1.0f : dl),
                                  double(std::min(lo, sl) - 0.15f - (r <= 1 ? 0.0f : 1.0f)), double(top));
                    ans += b;
                }
            } else if (cmd.rfind("campathgo ", 0) == 0) {   // TEMP: CAMPATHGO <file> -- fly a --cam-path file now, on the game's clock
                opt_.camPath = cmd.substr(10);
                const std::string at = std::to_string(simMs_ * 0.001);
                _putenv_s("V2_CAMPATH_SIM", at.c_str());
                ans = "campathgo " + opt_.camPath + " from " + at + " s";
            } else if (cmd.rfind("campathstop", 0) == 0) {   // TEMP: the path let go, the camera the player's again
                opt_.camPath.clear();
                _putenv_s("V2_CAMPATH_SIM", "");
                if (cinema_) toggleCinema();
                ans = "campathstop";
            } else if (cmd.rfind("clouds", 0) == 0) {   // CLOUDS [blocky|cumulus] -- the [J] switch, from the watcher (12-07: the cloud look-alike's shots)
                if (cmd.find("blocky") != std::string::npos) tracer_.blockyClouds = true;
                else if (cmd.find("cumulus") != std::string::npos) tracer_.blockyClouds = false;
                ans = tracer_.blockyClouds ? "clouds: blocky" : "clouds: cumulus";
            } else if (cmd.rfind("fishcensus", 0) == 0) {   // TEMP: the lake's living fish by species (LakeLife::census)
                int by[32] = {};   // (LakeLife::kFishSpecies, private)
                int pads = 0, flies = 0;
                lake_.census(by, &pads, &flies);
                ans = "fish (salmon bass koi minnow catfish bluegill ...):";
                for (int k = 0; k < 32; ++k) ans += " " + std::to_string(by[k]);
            } else if (cmd.rfind("oarset", 0) == 0) {   // TEMP: OARSET OUT DEEP GRIP BLADELOW -- the oar in the water (app_frame.cpp oarAimed)
                extern float gOarOutM, gOarDeepM, gOarGripAt;
                extern int gOarBladeLow;
                float o = gOarOutM, d = gOarDeepM, g = gOarGripAt;
                int bl = gOarBladeLow;
                std::sscanf(cmd.c_str() + 6, "%f %f %f %d", &o, &d, &g, &bl);
                gOarOutM = o, gOarDeepM = d, gOarGripAt = g, gOarBladeLow = bl;
                ans = "oarset out " + std::to_string(o) + " deep " + std::to_string(d) + " grip " + std::to_string(g) + " bladeLow " + std::to_string(bl);
            } else if (cmd.rfind("oarout", 0) == 0) {   // TEMP: the oar leaned out of the fist, radians -- app_frame.cpp gOarOut
                extern float gOarOut;
                gOarOut = float(std::atof(cmd.c_str() + 6));
                ans = std::string("oarout ") + std::to_string(gOarOut);
            } else if (cmd.rfind("oarflip", 0) == 0) {   // TEMP: the oar's blade-down turn, 0 pitch / 1 yaw / 2 roll -- app_frame.cpp oarFlip
                extern int gOarFlipMode;
                gOarFlipMode = std::atoi(cmd.c_str() + 7);
                ans = std::string("oarflip ") + std::to_string(gOarFlipMode);
            } else if (cmd.rfind("meshoff", 0) == 0) {   // TEMP: the secondary rays' ground mesh off (1) / on (0) -- tracer.cpp gV2MeshOffDbg
                extern int gV2MeshOffDbg;
                gV2MeshOffDbg = std::atoi(cmd.c_str() + 7);
                ans = std::string("meshoff ") + std::to_string(gV2MeshOffDbg);
            } else if (cmd.rfind("colgrid", 0) == 0 && clip_.ok) {
                // COLGRID X Z [STEP]: the ground's top as the GPU holds it, minus the DEM, on a 13 x 13 grid round world (X, Z)
                // -- rows north to south; 'w' where the texel is water. The bank curve's cut, cell by cell
                double gx = 0.0, gz = 0.0, st = 1.0;
                std::sscanf(cmd.c_str() + 7, "%lf %lf %lf", &gx, &gz, &st);
                DemTiles &dt = const_cast<DemTiles &>(clip_.demTiles());
                ans = "colgrid (top - DEM, m; w water) at " + std::to_string(int(gx)) + " " + std::to_string(int(gz)) + "\n";
                for (int j = -6; j <= 6; ++j) {
                    for (int i = -6; i <= 6; ++i) {
                        const double wx = gx + i * st, wz = gz + j * st;
                        uint32_t v = 0;
                        char b[16];
                        if (!clip_.texelAny(wx, wz, &v)) std::snprintf(b, sizeof b, "   .  ");
                        else if (ClipGround::texelWet(v)) std::snprintf(b, sizeof b, " w%4.1f", double(ClipGround::texelWater(v)) * 0.1);   // (its depth, m)
                        else std::snprintf(b, sizeof b, " %5.2f", double(float(v & 0xFFFFu) * 0.1f - float(dt.heightM(wx, wz))));
                        ans += b;
                    }
                    ans += "\n";
                }
            } else if (cmd.rfind("wetscan", 0) == 0 && clip_.ok) {
                // WETSCAN [R] (the black blobs -- "IT KEEPS COMING BACK. WHYYY"): the ground the crosshair meets, and every texel
                // within R m (120) the GPU holds as WATER where the map's cover is land ("land made wet": shaded as under the
                // lake, black), and the other way round; the first few with their tops. Here, not a console verb: a change to
                // runCommand's body is a blink reload it refuses (its local structs)
                const double R = cmd.size() > 8 ? std::clamp(std::atof(cmd.c_str() + 8), 10.0, 400.0) : 120.0;
                const Vec3 e = player_.eyePosition(), fw = forward();
                Vec3 hp = e;
                bool got = false;
                for (float t = 1.0f; t < 1500.0f && !got; t += 0.5f) {
                    const Vec3 p = e + fw * t;
                    if (p.y <= lifeGroundM(p.x, p.z)) hp = p, got = true;
                }
                if (!got) {
                    ans = "wetscan: the crosshair meets no ground";
                } else {
                    const double cx = clip_.originX + double(hp.x), cz = clip_.originZ + double(hp.z);
                    DemTiles &dt = const_cast<DemTiles &>(clip_.demTiles());
                    int nLandWet = 0, nWaterDry = 0, n = 0, nCut = 0, nCut1 = 0;
                    float cutMax = 0.0f, cutTop = 0.0f;
                    double cutX = 0.0, cutZ = 0.0;
                    double sx = 0.0, sz = 0.0;
                    float cellM = 0.0f;
                    std::string ex;
                    for (double dz = -R; dz <= R; dz += 0.5)
                        for (double dx = -R; dx <= R; dx += 0.5) {
                            uint32_t v = 0;
                            float cm = 0.0f;
                            if (!clip_.texelAny(cx + dx, cz + dz, &v, &cm)) continue;
                            ++n, cellM = cm;
                            const bool wetT = ClipGround::texelWet(v), wetC = (dt.coverAt(cx + dx, cz + dz) >> 4) == 5;
                            if (wetT && !wetC) {
                                ++nLandWet, sx += cx + dx, sz += cz + dz;
                                if (ex.size() < 600) {
                                    char b[160];
                                    std::snprintf(b, sizeof b, " (%.1f %.1f top %.2f water %.1f m, DEM %.2f)", cx + dx, cz + dz,
                                                  double(v & 0xFFFFu) * 0.1, double(ClipGround::texelWater(v)) * 0.1,
                                                  double(dt.heightM(cx + dx, cz + dz)));
                                    ex += b;
                                }
                            }
                            if (!wetT && wetC) ++nWaterDry;
                            // (...and LAND CUT: its top under the DEM by more than 0.4 m -- the bank curve's -- the deepest kept)
                            if (!wetT && !wetC) {
                                const float cut = float(dt.heightM(cx + dx, cz + dz)) - float(v & 0xFFFFu) * 0.1f;
                                if (cut > 0.4f) {
                                    ++nCut;
                                    if (cut > cutMax) cutMax = cut, cutX = cx + dx, cutZ = cz + dz, cutTop = float(v & 0xFFFFu) * 0.1f;
                                    if (cut > 1.0f) ++nCut1;
                                }
                            }
                        }
                    char r[1600];
                    std::snprintf(r, sizeof r, "wetscan at world %.1f %.1f (R %.0f m, %d samples, cells %.1f m): %d land made wet (middle %.0f %.0f), %d water drawn dry; e.g.%s",
                                  cx, cz, R, n, double(cellM), nLandWet, nLandWet ? sx / nLandWet : 0.0, nLandWet ? sz / nLandWet : 0.0, nWaterDry,
                                  ex.c_str());
                    ans = r;
                    char r2[256];
                    std::snprintf(r2, sizeof r2, " | land cut under the DEM by >0.4 m: %d (>1 m: %d), deepest %.2f m at %.1f %.1f (top %.2f)", nCut, nCut1,
                                  double(cutMax), cutX, cutZ, double(cutTop));
                    ans += r2;
                }
            } else {
                ans = cmd.empty() ? std::string("(empty)") : runCommand(cmd);
            }
            if (FILE *f = std::fopen((std::string(watchDir) + "\\cmd.out.part").c_str(), "wb")) {
                std::fputs(ans.c_str(), f);
                std::fclose(f);
                std::filesystem::rename(std::string(watchDir) + "\\cmd.out.part", std::string(watchDir) + "\\cmd.out", ec);
            }
        }
    }
    if (screenshotWait_ <= 0 || --screenshotWait_ > 0) return;
    if (!gWatchOut.empty()) {   // (the watcher's: its own file, quietly)
        const std::string out = gWatchOut;
        gWatchOut.clear();
        const bool ok = tracer_.takeCapture(ctx, out);
        if (FILE *f = std::fopen((std::string(watchDir) + "\\live.txt").c_str(), "wb")) {
            std::fprintf(f, "%s local %.2f %.2f %.2f yaw %.2f pitch %.2f origin %.2f %.2f map %s\n", ok ? "ok" : "failed", double(pos_.x),
                         double(pos_.y), double(pos_.z), double(yaw_), double(pitch_), clip_.originX, clip_.originZ, place().name.c_str());
            std::fclose(f);
        }
        return;
    }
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
    // (OBS IS OUT OF THE GAME -- user 2026-11-23: "remove obs from the game". The key drove OBS from 11-22; the in-game
    //  recorder below is the only one again. platform/obsrec.* kept in source/removed-obs-2026-11-23)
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
