// ---------------------------------------------------------------------------
// app.h -- walking around inside the render.
//
// The bargain is unchanged from every engine in this lineage, and it survives
// the move to Falcor for the same reason it survived the move to the GPU: it is
// about what the eye can use, not about what the renderer is.
//
//   MOVING   one sample per pixel and a short path. Noisy, but the frame rate
//            is high enough that the noise is moving too, and you can navigate
//            by it.
//   STILL    keep the accumulation, add a sample per frame, let the path run to
//            full length. The image converges under you while you stand still.
//
// CONTROLS follow the earlier engines deliberately, so the muscle memory
// carries between them. ESC IS A LADDER OF THREE: the first press gives the
// mouse back, the second steps into the pause room, the third switches the
// picture off and leaves. Each rung is a smaller commitment than the one above
// it, and every one of them is reachable from the one before -- see the note at
// the key itself.
//
// WHAT THE FRAMEWORK REPLACED. v2 owned a GLFW window, a fixed-function OpenGL
// blit, a hand-rolled GDI text panel and a settings menu drawn as characters
// into a bitmap, with its own hit testing so a click could find a row. All of
// that was infrastructure for showing a number and offering a slider, and it is
// gone: Falcor's SampleApp brings the window, the swapchain and Dear ImGui, so
// onGuiRender below is the whole settings menu and the whole readout.
//
// The one thing the framework does NOT bring is mouse capture, so that is still
// done by hand -- see setCapture.
// ---------------------------------------------------------------------------
#pragma once

#include <chrono>
#include <thread>
#include "Core/SampleApp.h"
#include "Core/API/BlendState.h"
#include "Core/API/RenderContext.h"
#include "Core/Pass/FullScreenPass.h"
#include "Utils/UI/Gui.h"
#include "Utils/Timing/Profiler.h"
#include <imgui.h>
// ShadeVertsLinearColorGradientKeepAlpha, for the gradient on a slider handle
// -- see hoverSlider. ImDrawList has AddRectFilledMultiColor and nothing of the
// kind for a circle, so the only way to put two colours in one is to emit it
// flat and interpolate its vertices, and that function is where ImGui keeps
// the loop for doing so. It is the only internal symbol this engine uses.
#include <imgui_internal.h>
#include "Utils/UI/InputState.h"

#include <algorithm>
#include <limits>
#include <cmath>
#include <map>
#include <set>
#include <unordered_set>   // (the car's drift marks -- SkidMarks, app_car.inl)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <memory>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include "platform/splash.h"
#include "ui/redstone.h"   // redstone.bat's lever, wire and bulb (ForestApp::redstone_)
#pragma comment(lib, "dwmapi.lib")
// ...AND DXGI, FOR THE ONE THING FALCOR'S Device::Info DOES NOT CARRY: how
// much video memory this card has. See the gpu line in the boot report.
#pragma comment(lib, "dxgi.lib")

#include "core/defaults.h"
#include "render/neural.h"
#include "render/streamline.h"
#include "platform/dynres.h"
#include "platform/framelows.h"
#include "platform/keybinds.h"
#include "platform/webpanel.h"   // the game's web browser (ui/app_web.cpp)
#include "render/nrc.h"
#include "render/nrcsdk.h"
#include "render/atmosphere.h"
#include "render/volfog.h"
#include "render/cuda.h"
#include "render/clusters.h"
#include "player/physics.h"
#include "player/pxcar.h"   // (the car on PhysX's Vehicle SDK -- carPx_, app_car.inl)
#include "render/tracer.h"
#include "render/waveworks.h"
#include "world/world.h"
#include "world/clipground.h"   // the streamed ground (the streaming test)
#include "world/treestream.h"   // ...and its trees, by region
#include "world/groundmesh.h"   // ...and its triangles, for every ray but the camera's
#include "world/colcache.h"
#include "platform/audio.h"
#include "render/camera.h"
#include "player/arrows.h"
#include "player/bullets.h"
#include "ai/bees.h"
#include "ai/critters.h"
#include "render/particles.h"
#include "render/gas.h"
#include "ai/lifehit.h"
#include "ai/birds.h"
#include "ai/butterflies.h"
#include "player/drops.h"
#include "player/helditem.h"
#include "ui/holotext.h"
#include "ai/birdflock.h"
#include "ai/eagles.h"
#include "ai/flies.h"
#include "player/playerbody.h"
#include "player/botbrain.h"
#include "platform/netplay.h"   // the other players (player/app_net.cpp)
#include "ai/bunnies.h"
#include "ui/assetedit.h"
#include "ai/lake.h"
#include "player/toolsound.h"
#include "platform/lifesound.h"
#include "platform/soundscape.h"
#include "player/footsteps.h"
#include "core/loadtrace.h"
#include "platform/livereload.h"   // live.bat only (V2_LIVE): re-mesh after a terrain reload
#include "player/vitals.h"
#include "player/player.h"
#include "core/assetroot.h"
#include "platform/recorder.h"
#include "platform/streamer.h"   // the game live on the website (2026-11-02)
#include "platform/videoedit.h"
#include "platform/crashlog.h"
#include "world/daynight.h"
#include "world/palplate.h"

namespace v2 {
// THE CINEMA'S LENS (user 2026-12-01: "when in cinema mode, let me adjust the speed of the camera with shift + scroll wheel. just scroll wheel should trigger zoom in and out"): the free
// flight's zoom, x0.5 (wider) to x8 -- gCineLensGoal set by the bare wheel, gCineLens eased to it each frame (processInput);
// viewFov narrows by it. 1 out of the cinema
extern float gCineLens, gCineLensGoal;

using Falcor::Fbo;
using Falcor::Gui;
namespace Input = Falcor::Input;  // a namespace, not a type
using Falcor::KeyboardEvent;
using Falcor::MouseEvent;
using Falcor::SampleApp;
using Falcor::SampleAppConfig;

// ---------------------------------------------------------------------------
// Everything the command line can set. Parsed in main.cpp.
// ---------------------------------------------------------------------------
extern int gTreeDistAtLoad;   // Options::treeDist as the map was loaded (app_load.cpp; [L] -> world's note)
struct Options {
    RenderSettings r;

    std::string out = "forest.png";
    bool outGiven = false;  // absent means: open a window instead
    bool writeHdr = false;
    bool stats = false;
    // --hitch: record every frame's main-thread cost. See printHitch.
    bool hitch = false;

    // -- THE COMPASS (user 2026-09-21) ---------------------------------
    //
    // "add a compass feature. put it in the top middle of the screen. v1 had
    //  this feature. let it be toggleable in the settings under visuals. make
    //  the compass color gold. like the fps."
    //
    // OFF BY DEFAULT (user 2026-09-21). It shipped on, on the reasoning that a
    // compass nobody finds is a compass nobody has -- but the strip sits in
    // the top middle of the screen, which is the one part of the frame a
    // player is always looking through. The settings row under Visuals turns
    // it on; --compass does too. See the HUD draw for the strip itself.
    bool compass = false;

    // -- WHOLE SCREEN, OR THE WINDOW IT OPENED IN ---------------------------
    //
    // (user 2026-09-22: "add a fullscreen mode to the settings menu. under
    //  visuals... by default it will always be windowed mode".)
    //
    // NOT PERSISTED, and it is not written to windowStateFile -- see
    // saveWindowPlacement, which has to be told to ignore a fullscreen rect for
    // exactly the same reason it already ignores a maximised one.
    //
    // TWO RULES (user 2026-09-24: "make it fullscreen by default. but for me
    // personally, I want to keep it windowed. make different rules for me and
    // for the players"). main() decides it from which exe is running: the
    // INSTALLED game, voxelbit.exe, opens fullscreen; the dev build, v1.exe
    // from run.bat, opens windowed. --fullscreen / --windowed override both.
    bool fullscreen = false;
    bool fullscreenGiven = false;
    // -- THE PLAYERS' BUILD (user 2026-10-01: "remove certain things out of the
    //    .exe build. these are things I want as a developer but players cant
    //    have") -- flight [F], the console [T], the day speed [X]+wheel and the
    //    arcade [O] do nothing, and the controls list does not show them. Told
    //    apart the way fullscreen is: the installed exe is voxelbit.exe, the
    //    dev build's is v1.exe. --player / --dev override.
    bool playerBuild = false;
    bool playerBuildGiven = false;
    // THE PLAYERS' SAVES WITHOUT THE PLAYERS' LIMITS (user 2026-11-24: "I WANT THE player game to get the same earth.bat
    // that I play" -> every developer key and command, saves kept): --player-saves on a --dev launch keeps the place, the
    // kit, the world, the barrels, the discoveries and the shipped cabin as the players' build does. The launcher's run
    // line passes it (tools/publish_update.py); --player implies it
    bool playerSaves = false;
    // [B] BUILD MODE, run.bat's only (user 2026-10-21: "bring the blue cottage back to the b keybind only on
    // run.bat") -- --build-mode loads game/assets/build/cottage.vox and opens [B]; developer.bat and player.bat
    // never pass it. See ForestApp::loadBuildHouse.
    bool buildMode = false;
    // ...the WORLD/LIFE switches as the settings file had them, kept while a players' build runs with
    // every layer on (main) and written back unchanged (saveSettings)
    struct WorldFile { bool trees, shrubs, boulders, flowers, grass, water, life, mushrooms, wind; };
    WorldFile worldFile{};
    // THE SETTINGS FILE WAS NOT READ (an automated run -- --background / --out / --render, see
    // loadSettings), so this run's values are the defaults, not the player's: it must not write them
    // back. 2026-10-16: one such run saved the wiped world's defaults over the player's file -- every
    // WORLD layer, life and wind off -- and every launcher opened on bare ground.
    bool settingsSkipped = false;

    // -- THE MARK IN THE MIDDLE OF THE SCREEN -------------------------------
    //
    // (user 2026-09-22: "let me toggle the cursor off and on the settings under
    //  visual".)
    //
    // ON BY DEFAULT, because it is what you aim with. Off is for looking at the
    // wood rather than playing in it -- which is also why the recorder has
    // always dropped it from a take, with or without this. See drawCrosshair.
    bool crosshair = true;

    // THE FRAME RATE, AND THE EXTRA INFO UNDER IT (user 2026-10-07: "give me 1%
    // lows and 0.1% lows underneath fps. give me VRAM usage ... a separate toggle
    // for just fps and the extra information underneath it"). Two rows under
    // visuals, "FPS" and "Extra info"; saved as "fps" and "extrainfo".
    // FPS ON, EXTRA INFO OFF BY DEFAULT (user, same day: "make sure that the fps
    // only is on by default but the extra info is off by default").
    bool showFps = true;
    bool extraInfo = false;
    // THE PLAYER'S KEYS (user 2026-10-07) -- see platform/keybinds.h. 0 = that
    // action's default; saved as "bind_<name> <key>" only where it differs.
    uint32_t binds[kBindActs] = {};

    // DYNAMIC RESOLUTION (user 2026-10-07: "build dynamic resolution and put it
    // on the settings menu under visuals so it can be toggleable"). On: frames
    // heading past the target trace a smaller DLSS input -- see platform/dynres.h.
    // --dynres / --no-dynres at launch.
    // OFF, AND OFF THE MENU (user 2026-10-07: "can you turn off dynamic
    // resolution then", "take it off of settings"): Ray Reconstruction takes
    // nothing below half the output, so in Performance it has no room to work.
    // Not saved -- a setting with no row must not stay on invisibly.
    bool dynRes = false;

    // PHASE B -- separate the lighting from the texture before denoising.
    //
    // Off by default, and that is not laziness. The default route is DLSS Ray
    // Reconstruction, which is handed the COMPOSITED colour plus its albedo and
    // specular guides and demodulates INTERNALLY -- it is trained on exactly
    // that input. Feeding it radiance the engine has already divided would
    // demodulate the frame twice and is the "never double-process a buffer"
    // rule applied one layer up. So this comes on for the routes that genuinely
    // need pre-demodulated input: NRD, and the Super Resolution path.
    bool demodulate = false;

    // Prove the split is lossless, then exit.
    //
    // Traces exactly one sample, splits it, divides the textures out, multiplies
    // them straight back with NOTHING denoising in between, and compares the
    // result against the composited image the same trace produced. The two
    // should agree to floating-point rounding on every pixel. If they do not,
    // the demodulation is losing or inventing light, and every denoiser
    // downstream of it is being fed a lie.
    bool checkDemod = false;

    // WHERE THE TIME ACTUALLY GOES, printed once at exit.
    //
    // A mean frame rate is the wrong instrument for the thing this engine is
    // worst at. Streaming a chunk in costs the MAIN thread a structure build
    // and a top-level rebuild, and that lands in one frame rather than being
    // spread over the second it took to earn -- so a run can average 90 fps and
    // still stutter every time you cross a boundary. An average hides that by
    // construction; a p99 and a worst case do not.
    //
    // It also splits the main thread's streaming cost into its three parts,
    // because "chunk loading is slow" is not actionable and "the structure
    // build waits 14 ms on the device" is.
    bool profile = false;

    // Open minimised, never take the foreground, never take the mouse.
    //
    // For AUTOMATED launches -- benchmarks, screenshots, anything a script
    // starts while a person is using the machine. Without it every test run
    // yanks the cursor out of whatever window had it, which is intolerable if
    // you are playing your own copy at the time.
    bool background = false;
    // --warm-shaders (2026-10-11, tools/autobuild.ps1): hidden like --background, but WITH the
    // saved settings, and quits on the third frame -- it exists to fill bin\Release\.shadercache
    // with the variants the player's own launch compiles, so that launch does not sit on its
    // first frame for 30-40 s compiling them ("the loading screen gets stuck at the end").
    bool warmShaders = false;
    // THE WIND (NVIDIA Flow, 2026-10-05) -- see world/world_wind.h. --no-wind: a still day.
    bool windOn = true;
    // THE LOADING SCREEN IN THE GAME'S WINDOW, not over the whole monitor
    // (user 2026-09-28: "make a seperate one for me that only does the usual
    // window"). run.bat passes it; a plain launch keeps the fullscreen one.
    // See platform/splash.h.
    bool loadingWindow = false;

    // THE GAME'S RESOLUTION, as a fraction of the window.
    //
    // Not a window size, and deliberately not one: the window is whatever the
    // person dragged it to, and this is how many pixels get MADE inside it
    // before the swapchain stretches the result back up to fill it. Dropping it
    // is the cheapest frame rate in the engine and the only one that gives up
    // nothing but sharpness -- no geometry leaves the ring, no bounce is
    // surrendered, no sample is skipped.
    //
    // With Ray Reconstruction on this is what DLSS is asked to PRODUCE, and the
    // quality mode picks what gets traced into it, so the two stack rather than
    // one of them silently overruling the other.
    float scale = defaults::kScale;

    // DLSS RAY RECONSTRUCTION, on by default.
    //
    // It is not an optional polish step here, it is the answer to the thing
    // every engine in this lineage has been worst at: a path tracer that
    // accumulates looks superb standing still and like television static the
    // moment you walk, because walking throws the film away. Reconstruction
    // carries the history across the motion instead, so walking and standing
    // look the same -- which is the same goal `constantGrain` had, reached from
    // the other end and at a far better noise level.
    //
    // --no-dlss turns it off and hands the frame back to the accumulator, which
    // is also what happens automatically if the driver or GPU cannot do it.
    bool dlss = true;
    // AMD FSR (render/fsr.h) in Ray Reconstruction's place: -1 = when Ray Reconstruction is not there (an AMD or Intel
    // card -- the one game for both, user 2026-11-07), 1 = --fsr (instead of DLSS even on an RTX), 0 = --no-fsr
    int fsr = -1;
    // AMD FRAME GENERATION (render/fsr.h, fsrfg): -1 = on a card that is not an NVIDIA one (with FSR), 1 = --fsr-fg
    // (even on an RTX, without Streamline), 0 = --no-fsr-fg. Runs while [Y]'s frame generation is not Off.
    int fsrFg = -1;
    // WHICH GPU (--gpu amd|nvidia|intel|<index>): empty = the NVIDIA one if there is one (main.cpp), as always
    std::string gpuPick;
    // BALANCED, and it is no longer selectable in the menu -- so this is not a
    // starting point, it is the mode. Quality upscales from more pixels than a
    // canopy needs at this frame rate; Balanced is where the samples the saving
    // buys are worth more than the resolution they cost. --dlss <mode> still
    // names all five, for an offline render or a benchmark.
    // PERFORMANCE BY DEFAULT (user 2026-09-23: "put it on performance mode by
    // default"). Settings are not saved between launches, so this is the mode
    // every start opens in; the menu and --dlss still change it.
    // ...PERFORMANCE ON EVERY CARD since 2026-11-14 (user: "make 6x frame gen the default and performance on dlss default")
    // ULTRA PERFORMANCE, and an RTX 50 raised to Performance at load (app_load rtxGeneration) -- user 2026-11-17: "make
    // ultra performance the default on the 4000 series and performance the default on 5000 series" (11-14 had made
    // Performance the default everywhere; a --dlss or a saved [Y] pick still wins)
    DlssQuality dlssQuality = DlssQuality::UltraPerformance;
    // ...PER CARD since the same day (user: "ultra performance by default for 4000
    // series cards. for 5000 series card, default it to performance"): raised to
    // Performance at load on an RTX 50 or newer -- see rtxGeneration in app_load.
    // Only the default moves; --dlss, or a mode the player picked on [Y], wins.
    bool dlssQualityGiven = false;
    // THE WIND IN THE PLANTS (user 2026-10-11: "turn off all foilage sway" -> "create a settings menu
    // for these toggles. when pressing l give me another box ... put a toggle there for wind" -> "put
    // it under the water settings" -> "remove the other wind bullet points that are not wind"): one
    // switch for the trees, bushes, flowers and grass alike, OFF by default. Saved.
    bool swayOn = false;
    // [L]'s SHADOWS box (user 2026-11-22: "can you put shadow settings on the world settings"), saved with the settings:
    // the long shadows (grass, flowers, stones, animals cast them longer than the sun does) and how long; how high and how
    // far out the grass's own shadows are traced (the rings of 10 / 20 / 40 cm columns that carry blades: 1 ~100 m, 2 ~205,
    // 3 ~410)
    bool longShadows = true;
    float longShadowX = 4.0f;
    float grassShadeM = 1.0f;
    int grassShadeRings = 3;
    // THE TREES' DETAIL DISTANCE (user 2026-11-22, two shots from the jet: "can you double the distance of the tree
    // detail"): how far every tree is drawn whole before the far ones thin -- 0 auto (2x -- "I want the 2x tree distance on
    // by default" -- but 1x on a card under 7.5 GB of budget), 1 = 1x (2.7 km on dia80), 2 = 1.5x, 3 = 2x (5.4 km: 2.7x the far trees, ~1 GB more video memory,
    // the frame time the same -- measured on the jet path). Taken when the map loads ([L] -> world)
    int treeDist = 0;
    // ...and the rest (user 2026-11-22: "your not giving me all the shadow settings"): the sun's size for its shadows (their
    // edges' softness; 0.265 deg is the real sun, 0.318 the game's since 2026-10-13), the lamps', the far trees' and your own
    // shadows, and the slopes' smoothing (a slope's 10 cm steps do not shade each other). The sun's and the sky's samples
    // are r.shadowRays and r.skyRays
    float sunSizeDeg = 0.318f;
    bool lampShadows = true, farTreeShadows = true, bodyShadow = true, slopeSmooth = true;
    // ...AND THE LIFE, its own box under it (user, same day: "let me toggle the life on and off under
    // the wind settings"): every animal and bird, asleep and out of sight while off. Saved.
    // -- THE WORLD WIPED, TO BE BUILT BACK ONE THING AT A TIME (user 2026-10-11: "wipe the world
    //    again. keep everything in code/memory, but I want to add things back one at a time" -- bare
    //    Tahoe terrain, "keep the lighting of course", toggles in the [L] panel): every layer OFF by
    //    default, each on its own switch in the WORLD box under LIFE. Saved.
    bool lifeOn = false;
    // THE BLOCKY CLOUDS on [L]'s WORLD page (user 2026-12-06: "import these new clouds to earth.bat but put them on a toggle in
    // the l menu" / "in the world tab somewhere") -- BlockyClouds.slang; off at every start, NOT saved (12-06: "make sure the cumulus clouds are on by default")
    bool blockyClouds = false;
    bool showTrees = false, showShrubs = false, showBoulders = false, showFlowers = false, showGrass = false,
         showWater = false;
    // the forest's mushrooms (TreeStream::enableMushrooms, 2026-10-11) -- ON BY DEFAULT, the one layer that is
    // (user: "make mushrooms on by default"). Saved as world_fungi: the first key, world_mushrooms, was
    // written 0 by every save before the switch was ever touched, and would have kept them off.
    bool showMushrooms = true;
    // ...and of those, only the [Y] pick is SAVED ("dlss_mode"): a --dlss for one
    // benchmark run must not become the next launch's mode.
    bool dlssQualityPicked = false;
    // WHICH Ray Reconstruction MODEL, as the NGX preset hint. Pinned rather
    // than left to the driver -- see the note in Dlss::resize for the
    // measurement. 0 hands the choice back to whatever the driver ships.
    int rrPreset = kDlssPresetDefault;

    // proven thing in the engine, it only exists on a device with cooperative
    // vectors, and a renderer whose default configuration depends on a network
    // that might be diverging is not a renderer anyone can debug.
    // DLSS 3 FRAME GENERATION, ON AT 2x BY DEFAULT.
    //
    // It was off, on the grounds that it needs the gfx.dll interposer patch and
    // an RTX 40-series card, so the safe default was the one that works
    // everywhere. That argument is weaker than it looked: every one of those
    // conditions is CHECKED at startup, and when any of them fails the engine
    // says so and runs without it. Defaulting to off meant the feature was
    // present, working, and silent unless you knew the flag.
    //
    // 2x rather than higher because 3x and 4x are DLSS 4 multi-frame generation
    // and need a 50-series; on Ada they are clamped to 2x anyway, so asking for
    // more would be asking for something that cannot happen.
    //
    // --fg off turns it back off.
    // ...AND SETTLED THE SAME EVENING (user 2026-10-04: "make sure frame gen is
    // 2x by default, (4x on 5000 series cards) with low latency on by default",
    // after "2x fg with low latency feels the best"): 2x here, raised to 4x at
    // load when DLSS-G reports multi-frame generation (see app_load.inl), with
    // Reflex low latency on (Streamline::reflexOn_). --fg off|2x|4x overrides.
    // ...3x BY DEFAULT SINCE 2026-10-30 (user: "can you make 3x frame gen the default"): a card that cannot do 3x is
    // clamped to the most it does (2x on a stock RTX 40); an RTX 50 is still raised to 4x at load.
    // ...6x BY DEFAULT SINCE 2026-11-14 (user: "make 6x frame gen the default and performance on dlss default"): clamped to
    // the most the card does (a stock RTX 40: 2x; an RTX 50: 4x; this PC's 4070 with the MFG Unlock: 6x)
    FrameGen frameGen = FrameGen::On6x;
    // THE FRAME CAP, in frames SHOWN a second (0 = off) -- user 2026-10-06: "The
    // fps needs to become as stable as possible without sacrificing visual
    // quality" / "I can live with the current top fps count". Reflex's own
    // limiter holds the RENDERED rate at cap / the generation factor, so every
    // frame gets the same slot and the GPU's 21-vs-27 ms swings stop showing.
    // OFF BY DEFAULT and out of the settings since the same evening (user:
    // "remove the fps cap from the settings and remove the cap by default");
    // --fps-cap N at launch is the one way to set it, and it is not saved.
    int fpsCap = 0;
    // --fg was given: main() then leaves frameGen alone on a hybrid laptop.
    bool frameGenGiven = false;
    // ...or picked on [Y] (user 2026-10-20): saved as "frame_gen" from then on, as the DLSS mode is -- until then the
    // per-card default (3x, 4x on an RTX 50) stays the default
    bool frameGenPicked = false;
    // Streamline: -1 decide (off on a hybrid laptop), 0 --no-sl, 1 --sl.
    int streamline = -1;

    // RESTIR GI. Off by default -- it changes how indirect light is estimated,
    // and a renderer whose default estimator is the newest thing in the tree is
    // one nobody can get a reference image out of.
    // Issue a real cluster build at startup. Off by default -- see the note at
    // the call site.
    bool clusterTest = false;



    bool nrc = false;

    // THE OLD SHaRC KEY, KEPT FOR COMPARISON ONLY. v2 files cache entries under
    // an exact voxel face; this puts the SDK's distance-quantised hash grid
    // back. It is a startup flag rather than a menu toggle because the key is a
    // shader define -- the two builds of Trace.cs.slang cannot both be live.
    // See the long note at the top of the voxel-key section in Sharc.slang.
    bool sharcHashGrid = false;
    // Count what the cache is actually doing, and how long it remembers.
    bool sharcStats = false;
    int sharcStale = 0;   // 0 leaves gpu/sharc.h's own default alone
    int sharcEntries = 0; // cache entries; 0 leaves the default 2^21

    // ReSTIR GI. Off by default: it trades a path tracer's white noise for
    // correlated, lower-variance noise, which is better under a denoiser and
    // worse in a still accumulating frame, so it is asked for rather than
    // assumed.
    bool restir = false;
    // The NRC's OLD frequency encoding, for comparison against the voxel-native
    // one. See the encoding note in shaders/Nrc.slang.
    bool nrcFreqEncoding = false;
    // Stop training: the network answers from the weights it was given.
    bool nrcFrozen = false;
    // NVIDIA's Neural Radiance Cache (RTXGI 2.x) instead of v2's own. Runs on
    // D3D12, where the denoiser is -- see gpu/nrcsdk.h.
    bool nrcSdk = false;
    // An NrcResolveMode to visualise instead of rendering. 11 = DirectCacheView.
    int nrcSdkDebug = 0;
    float nrcSdkRadiance = 1.0f;
    // Use the SDK's own Resolve instead of v2's custom one.
    bool nrcSdkBuiltin = false;
    // 0 leaves gpu/nrc.h's own default alone.
    float nrcLr = 0.0f;
    // Weights in and out. The whole point of the voxel encoding is that these
    // are worth keeping between runs and between worlds.
    std::string nrcLoad, nrcSave;
    // ...and the world-space reservoirs inside it, on whenever ReSTIR is, with
    // this to take them away for comparison. See shaders/RestirWorld.slang.
    bool noRestirWorld = false;
    // How much confidence a world reservoir may bring into a disoccluded
    // pixel -- restir.h worldMaxM. Exposed to sweep it.
    int restirWorldM = 16;


    // Run the viewer for a fixed number of frames, write the result and quit.
    //
    // This exists because a TEMPORAL renderer cannot be checked any other way.
    // --out renders one frame offline, which is exactly the case Ray
    // Reconstruction does not apply to: it has no history on frame one, and
    // what it is being judged on is what it converges to over a couple of
    // seconds of walking. So the only honest screenshot of it is one taken from
    // the running viewer, after it has had frames to work with.
    //
    // It also walks, optionally, because the whole argument for reconstruction
    // is about what the picture looks like WHILE MOVING -- a still comparison
    // flatters the accumulator, which converges beautifully when nothing moves.
    std::string shotPath;

    // A PHOTOGRAPH OF THE WINDOW, not of the render.
    //
    // --shot writes what the tracer produced, which is the right thing for
    // judging a picture and the wrong thing for judging an interface: the
    // crosshair is inverted into the WINDOW's pixels after the blit, and the
    // menu is drawn by the GUI after the frame is handed back. Neither is in
    // the render at all.
    //
    // This captures the target framebuffer instead, at the top of a frame --
    // which is where it still holds the previous frame, fully composited. It is
    // how the interface gets checked without opening a window at somebody.
    std::string shotUi;
    // Open the settings panel at startup, so a scripted capture can see it.
    bool menuAtStart = false;
    // Opens the water panel on the first frame, so --shot-ui can photograph it
    // with no window and no keystroke. Same trick menuAtStart is for.
    bool waterPanelAtStart = false;
    bool roomAtStart = false;   // --room: put the pause buttons up once spawned
    // Everything but the world reflection -- see kWFDefault in Shared.slang,
    // which is where this number is explained. Kept as a literal because
    // app.h does not include the shader header.
    // 0x1DF -- EVERYTHING EXCEPT kWFSunPath (user 2026-09-18: "turn off sunlight
    // to bed on default"). That term is the other half of Beer-Lambert: it
    // darkens the BED's albedo by the sun's own slant path down through the
    // water, so a deep lake stops wearing its shallows' brightness. Off, the
    // sun reaches the bed at full strength and the water reads clearer. See
    // kWF* in Shared.slang; [L] toggles it back.
    // 0x3DF -- the ten water terms, less kWFSunPath. Bit 9 (kWFSunGlare) is
    // ON by default because it is what a lake actually does; it has a switch
    // now because it is also the brightest thing in the frame and it used to be
    // impossible to turn off without losing the sparkle with it.
    // 0x35F since 2026-09-28 -- kWFRipple (bit 7) OFF by default too (user: "turn off
    // the surface ripple on default"). The water panel ([L]) turns it back on.
    // 0x75F since 2026-10-06 -- kWFSpectrum (bit 10) ON: the waves come from
    // the wind (render/waterwaves.h); off on the panel is v1's four trains.
    // 0xF5F since 2026-10-06 -- kWFOcean (bit 11) ON: water v3, the FFT ocean as
    // voxel columns (render/watergrid.h).
    // 0x75F AGAIN since 2026-10-06 (user: "bring back v1 water") -- kWFOcean OFF:
    // the waves from the wind (v1 of that day) are the water again. v3/v4 (the
    // FFT columns + the Celeris surf model) stay built; the panel's "voxel
    // ocean (v3)" row or --water-flags 3935 turns them back on.
    // 0xF5F AGAIN since 2026-10-06 (user: "none of the water has looked good. In
    // the ocean I want high waves that people surf"): water v5, the surf, rides
    // on kWFOcean (render/surfwaves.h); lakes and ponds still. 1887 (0x75F) = v1.
    // 0xF5B since 2026-10-06 -- kWFReflect (bit 2) OFF (user: "turn off world
    // reflection from the water by default"): the surface mirrors the sky only.
    // The water panel turns it back on.
    // 0x31B since 2026-10-06 (user: "get rid of all waves", "everything is still
    // water"): kWFOcean (v5 surf), kWFSpectrum (v1's wind waves) and kWFSwell
    // (the voxel wave march) OFF -- every sea, lake and pond lies flat. [\] and
    // the water panel still switch a wave model on to compare.
    // 0x39B since 2026-10-06 (user: "on the water settings, turn off world
    // reflection, sunlight to bed, voxel swell, waves from the wind and voxel
    // ocean v3 by default" + "leave everything else on by default"): those five
    // OFF, all seven others ON -- which turns kWFRipple (bit 7, the moving
    // surface normal) back on; the surface still has no voxel waves.
    // 0x3BB since 2026-10-11 -- kWFSunPath (bit 5, "sunlight to bed") ON again (user: "make the
    // water a lighter blue. make it transparent, make it have caustics"): with the water now clear
    // (TraceWater.slang's waterMediumAt), a bed the sun reaches at full strength glowed pool
    // turquoise under 15-60 m of Emerald Bay. The light's loss on the way DOWN is what turns deep
    // water blue while the shallows stay turquoise. The water panel still turns it off.
    // 0x2BB since 2026-10-14 -- kWFFoam (bit 8, "shore foam") OFF (user: "remove shore foam by default"); the
    // water panel still turns it on.
    uint32_t waterFlags = 0x2BBu;
    // THE NEW WATER ([L] -> water's first switch -- user 2026-11-28: "can you put this new water on a toggle on earth.bat...
    // under the l panel. toggle the new and old water"): water.bat's pond water on any map -- the reflection on, the small
    // ripple normal and the caustics off, the unsurveyed beds in organic layers cascading down (ClipGround::setPondTerraces),
    // and the ripples you and the fish make (render/ripplesim.h). Saved ("new_water"); V2_NEW_WATER=1 (water.bat) forces it
    // on and writes the file's own value back (newWaterFile), so the pond never flips earth.bat's choice.
    bool newWater = false;
    bool newWaterFile = false;
    bool groundStats = false;

    // -- the built-in recorder, on R -------------------------------------
    //
    // A FIXED CAPTURE RATE, NOT THE DISPLAY'S. The WebGPU game derived its
    // rate from the refresh rate, because it was sampling the compositor and
    // had no choice; this recorder owns its own timeline and can simply state
    // one. 60 is stated: it is what the footage will be watched at, it is
    // below what this engine sustains, and a rate that is not a property of
    // whichever monitor the window happened to be on is a rate two takes can
    // be cut together at.
    // The sun glare and lens flare, 0 = off. Given rather than defaulted so the
    // slider and a bake stay the source of truth when the flag is absent.
    float flare = 1.0f;
    bool flareGiven = false;
    int recFps = 60;
    // A SCRIPTED TAKE. Record this many seconds from startup, then exit --
    // exactly what --shot is for a still, and for the same reason: the only
    // honest way to check a recorder is to look at the file it produced, and
    // reaching that file through a window a person has to press R in is not
    // something a script or a headless run can do. Pairs with --shot-walk,
    // which is the case worth capturing: a still take tells you nothing about
    // frame pacing.
    float recSeconds = 0.0f;
    // --rec-after S: the scripted take waits S seconds of play before it starts
    // (2026-10-05, a clip of the plants in the wind: the wind and the sway need a
    // moment to be up before there is anything to film)
    float recAfter = 0.0f;
    // --cam-path FILE: a scripted camera for trailers -- see ForestApp::tickCamPath
    std::string camPath;
    // THE SMOOTH FFT WATER IS THE DEFAULT (user 2026-10-11: "make the smooth waves the default");
    // --v16-water starts on the v1.6 sheet instead, [\] swaps them live (--smooth-water: the default)
    bool smoothWater = true;
    // --water waveworks|smooth|v16 (user 2026-11-14: "implement nvidia wave works 2 and replace our current water. let me
    // toggle the waters"): which water to start on -- 2 NVIDIA WaveWorks 2 (render/waveworks.h), 1 our FFT lake, 0 the
    // v1.6 sheet; -1 = as smoothWater says. [\] steps them live, /water names one
    int waterMode = -1;
    // --edit FILE opens a take in the video editor once the first frame is
    // up; --edit-test FILE does that, keeps [N/8,3N/8) and [5N/8,7N/8), exports
    // and exits -- the headless check that the export path writes what the
    // timeline says, picture and sound together.
    std::string editPath;
    bool editTest = false;
    // The recording is never wider than this. Hardware H.264 stops at 4096 and
    // the encoder is the one thing in the pipeline that cannot be told to try
    // harder, so a 5K window records at 3840 rather than failing to record.
    int recMaxWidth = 3840;

    int shotFrame = 240;
    // Hold W while the frames run. The point is to judge the picture WHILE
    // MOVING -- a still comparison flatters the accumulator, which converges
    // beautifully when nothing moves and is exactly not the case in question.
    bool shotWalk = false;
    // Start in fly mode.
    //
    // Added for the profiler, and it is not a convenience. A scripted walk is
    // subject to collision, so pointing it at a trunk parks the camera against
    // the bark and reports 40 m/s while the position never changes -- which is
    // exactly what the first --profile run did, and it measured a stationary
    // camera in a fully resident ring. Flying passes through, so the ring
    // genuinely moves and the streamer is genuinely exercised.
    bool startFly = false;
    // --terrain-classic: the generator as it was before the wipe (the DEM, the
    // puzzle, water, trees). Without it the world is the blank plane -- see
    // VoxelTerrain::flatWorld (user 2026-09-26: "wipe the terrain from the world").
    bool terrainClassic = false;
    // THE STREAMING TEST (2026-10-09): the clipmap ground (world/clipground.h)
    // over this 1 m DEM and its cover. --clip-dem <.vbdem> (the .vbcov beside
    // it), --no-clip: the empty world.
    bool clipOn = true;
    // THE DOME round the streamed ground (the Kebler prototype): its radius, m.
    // --dome R, --no-dome. 15 km: the circle inside the 30 km block.
    float domeRadius = 15000.0f;
    // ...AND IS IT DRAWN: the hexagons are OFF by default (user 2026-10-10: "toggle off
    // the hexagone") -- the boundary still holds the player in. --dome-visible draws them.
    bool domeVisible = false;
    // --granite: the bare ground is DECOMPOSED GRANITE, pale grey-tan (Lake Tahoe,
    // 2026-10-10: the Rockies' grey-brown and red-brown dirt came out pink over the
    // Sierra's granite) -- see TraceGround.slang, gClip6.y
    bool graniteSoil = false;
    // --random-spawn: a random spot in the lidar wood every spawn -- see pickRandomSpawn
    bool randomSpawn = false;
    std::string clipDem = asset("engine/assets/dem/forest.vbdem");
    // --places "name=map.vbdem;name=map.vbdem" (user 2026-11-13: "put the smokies in the same earth.bat as washington ...
    // on a seperate level. when I press the navigation icon in the esc menu, bring up the locations"): the Esc menu's
    // compass lists them; picking another saves and relaunches the game on it (ui/app_locate.cpp switchPlace)
    std::string places;
    std::string mapUrl;   // --map-url / V2_MAP_URL: the map STREAMED from a server (world/mapstream.h) -- clipDem becomes its cache
    // A MEASURED WORLD WAS ASKED FOR BY NAME (--dem, --acadia, --ouachita,
    // --lauterbrunnen): its DEM loads and the blank plane stands aside.
    bool measuredWorld = false;
    // Open ground in the cover grows dense turf (VoxelTerrain::lushMeadows).
    bool lushMeadows = false;
    // The Sierra's montane chaparral on the ground (VoxelTerrain::sierraShrubs).
    bool sierraShrubs = false;
    // Share of the tree stand kept (VoxelTerrain::standThin). --tahoe: 0.5.
    float standThin = 1.0f;
    // A measured pine forest grows a birch wood in its wet basins
    // (VoxelTerrain::buildBirchMap): the share of the land it takes, 0 for none.
    float birchWood = 0.0f;
    // ...or a whole real birch forest west of this world x (tools/vbjoin.cpp
    // joins one beside the pine); applies when birchRegion is set.
    bool birchRegion = false;
    float birchSeamX = 0.0f;
    // PIN THE WHOLE WORLD TO ONE WOOD. Without either of these the biomes are
    // bands you walk between and /locate takes you to one; with one of them the
    // world is that wood everywhere, which is what a reproducible screenshot or
    // a profile run wants. See Biome and birchWeight in scene/voxelworld.h.
    bool birch = false;
    // PINE WAS THE WHOLE WORLD AND THE BIRCH IS BACK (user 2026-09-18: "also
    // fix the birch forest. its not in the world").
    //
    // This was TRUE from 2026-09-17 ("pine is the whole world now"), which set
    // `terrain.forced` in the ordinary game -- so `woodMix` returned pure pine
    // at every x and the birch and oak landforms, species tables and life gates
    // were never reached. Nothing was deleted and nothing had to be restored:
    // false is the three bands, exactly as they were.
    //
    // AND IT IS WHY /locate birch COULD ONLY REFUSE. With the world pinned
    // there was no birch anywhere to travel to, and the reply told the player
    // to "restart without it" -- a flag they had never typed, because this
    // default was doing the pinning. See the biome branch in app_console.inl.
    //
    // `--pine` still pins it, which is what a reproducible capture wants.
    bool pineOnly = false;
    // --oak: pin the world to the oak wood, as --pine and --birch do for
    // theirs. Worth more here than for the other two: the band tiling
    // moved when the oak was inserted, so a coordinate is no longer a
    // reliable way to name a wood and this is.
    bool oakOnly = false;
    // --cherry: pin the world to the cherry wood, as --oak does for the oak.
    // It is the OAK's ground with pink crowns and its own two species, so this
    // is the flag for looking at blossom without walking 2.8 km for it.
    bool cherryOnly = false;
    // --desert: pin the world to the open sand. Its own landform, its own
    // floor, no water and no forest life -- see Biome::Desert.
    bool desertOnly = false;
    // --arctic: pin the world to the ice. Its floor, its sea and its penguins
    // everywhere -- see Biome::Arctic. A pinned world has no seams, so it
    // stands on whatever DEM is loaded rather than the grafted Antarctic
    // strip; the band in the ordinary world is where the real coast is.
    bool arcticOnly = false;
    // --coords: open with the x/y/z readout already up. The same flag [F3]
    // toggles and the settings checkbox drives -- see showCoords_.
    bool coords = false;
    // Simulated seconds per frame during a capture, INSTEAD of the wall clock.
    //
    // Without this a capture is not reproducible and two of them are not
    // comparable: the walk is driven by dt, so a run at 240 fps covers a
    // quarter of the ground a run at 60 fps does over the same frame count, and
    // an A/B between two renderers of different speeds ends up comparing two
    // different places in the wood. Pinning dt makes N frames mean the same
    // journey every time.
    float shotDt = 1.0f / 60.0f;
    int movingDepth = defaults::kMovingDepth;
    float speed = defaults::kSpeed;

    // HOW FAR THE VIEW TURNS FOR A PIXEL OF MOUSE, in degrees.
    //
    // Degrees per pixel rather than a multiplier of something, because that is
    // what the number physically is and it is the only form in which two
    // machines can be compared. A multiplier is a multiplier of whatever this
    // engine happened to be hardcoded to, which was 0.12 and was chosen by
    // nobody in particular.
    float sensitivity = defaults::kSensitivity;
    float eye = defaults::kEye;
    float timeOfDay = defaults::kTimeOfDay;
    float cycleSpeed = defaults::kCycleSpeed;

    // Samples traced per DISPLAYED frame.
    //
    // The headroom knob, and it exists because the still image was never the
    // problem -- a still camera piles up samples until it converges, and a
    // moving one starts again from one sample every frame. Spending spare frame
    // time on more of them is the cheapest noise reduction available: it is the
    // same estimator, so noise falls as sqrt(n) with no blur, no history,
    // nothing to go wrong on a disocclusion.
    //
    // ONE by default, because this is a frame-rate decision and it is not mine
    // to make. The menu row moves it live with the fps counter above it.
    int samplesPerFrame = 1;

    // CONSTANT GRAIN: hold a still camera at exactly the noise a moving one
    // has, so the picture never settles.
    //
    // Asked for deliberately, and it is not a bug being papered over. Noise
    // that erupts the moment you walk and melts away the moment you stop is
    // noise you WATCH -- the change is what the eye catches, not the level.
    // Pinned flat it stops being an event and reads as film grain, and the
    // frame looks the same whatever the camera is doing.
    bool constantGrain = true;

    // 15, not 12: measured 2026-09-18, 384 m instead of 307 m at the SAME
    // ~68 fps and 7.6 GB of a 12 GB card. 18 is where the card fills and
    // the driver starts spilling to host memory, so this is the last rung
    // that is free rather than the last one that runs.
    int view = 15;
    // THE FAR RING (2026-09-27, "double the render distance"): chunks from
    // `view` out to `farView` are drawn at `farStep` voxels a cell -- 0.4 m at
    // the default, about a pixel at 384 m. 30 is 768 m, twice the near disc.
    // --far 0 turns it off. See world/lodmesh.h for why this is not a loss of
    // anything the screen can show.
    int farView = 30;
    float horizonM = 0.0f;   // --horizon M: coarse land past the far ring (0 = off; OFF by default since 2026-10-01: "the LODS broke")
    int farStep = 4;
    // HALVED (user 2026-09-18: "can you reduce the pine tree density by 50%").
    // 0.3210 -> 0.1605. This is the knob app_load pushes into World::treeDensity
    // and the one the scatter multiplies by stemFill, so halving it halves the
    // offered sites everywhere the stand table is not already saturating.
    float treeDensity = 0.1605f;
    // THE OAK'S SHARE, AND IT IS NOT treeDensity. Halving the number is not
    // halving the wood: this is the share of lattice cells that OFFER a
    // candidate, and the spacing rejection culls from that, so the headcount
    // moves by LESS than the knob does -- count ~ density^0.93 on the current
    // models. 0.0975 is the value that actually halves the wood, measured;
    // the ladder is over ChunkMesher::oakDensity.
    float oakDensity = 0.0975f;

    // -- A MEASURED 10 cm PATCH, LAID OVER THE DEM -------------------------
    // --inset <file.vbins> --inset-at <x> <z>. Built by tools/pc2vox.exe from
    // a point cloud; see src/world/inset.h for why it is a height and not a
    // volume. Empty means the DEM alone, which is the default.
    std::string insetPath;
    float insetX = 0.0f, insetZ = 0.0f;
    float grass = 0.105f, flowers = 0.45f, rocks = 0.010f;
    int grassMin = 3, grassMax = 6;
    std::string pines = asset("game/assets/foilage/pine9");
    std::string decor = asset("game/assets/decoration");

    // ---- the face every letter in the engine is drawn in -----------------
    //
    // THE GAME'S OWN PIXEL FONT, out of the same asset tree as the models
    // above and for the same reason. v1 drew its readout, its hints and its
    // title in this face (`font-family: px3`) while the engine drew everything
    // in Consolas, and two halves of one game do not get to disagree about
    // what text looks like.
    //
    // "off" -- or nothing -- gives the framework's Consolas back. A pixel font
    // is a strong look and this is the way out of it that does not need a
    // rebuild; a path that cannot be opened takes the same way out rather than
    // taking the interface down with it.
    std::string font = asset("game/3x3-pixel.otf");

    // ---- the wood's ambience (render/audio.h) --------------------------
    //
    // IN THE GAME'S SOUND FOLDER, not one of v2's own, for the same reason
    // `pines` and `decor` point into its asset tree: there is one set of
    // assets for this project and two engines that read them. v2 owns no
    // assets at all, and this is not the feature to start it owning some.
    //
    // `ambience` is a MASTER gain, not a level -- what actually reaches the
    // voice is this times the canopy closure at the listener's feet. 1.0 is
    // the bed at the level it was baked (peak -3 dBFS, mean -23.6), which is
    // a background at a normal system volume rather than a foreground.
    //
    // A QUARTER OF THE BAKED LEVEL. This was 0.75 on the argument that the
    // birds sat too far forward at unity; a quarter is the same argument
    // carried to where it actually lands. It is a LINEAR AMPLITUDE, so 0.25
    // is -12 dB rather than "a quarter as loud" -- roughly half the perceived
    // loudness of the old default, which is the difference between a bed you
    // notice and one you only miss when it stops.
    //
    // The compressor in render/dynamics.h is upstream of this and unaffected:
    // it decides the SHAPE of the bed, this decides how much of it you get.
    // --ambience 1.0 still restores the baked level.
    //
    // FROM THE BAKE NOW, like every other setting with a row in the menu.
    // The quarter used to be written here and nowhere else, so the one
    // control that changes it -- the Volume slider -- was the only one in the
    // Y menu whose value a bake silently threw away: tune the wood down, bake,
    // rebuild, and it came back at whatever this line said. defaults.h is
    // where a tuned setting belongs, and the volume is a tuned setting.
    std::string sound = asset("game/sound/bird_ambience.mp3");
    float ambience = defaults::kAmbience;
    bool soundOn = true;
    // -- ...AND THE ONE OVER BOTH OF THEM ---------------------------------
    //
    // (user 2026-09-22: "can you create a sound settings box. have it have the
    //  master volume, the ambient volume, the SFX volume".)
    //
    // `volume` MULTIPLIES THE TWO BUSES, it is not a third bus. `ambience` and
    // `sfx` stay exactly what they were -- the level each half of the mix sits
    // at relative to the other -- and this is the one number that takes the
    // whole game down without disturbing that balance, which is the only thing
    // a master fader is for.
    //
    // APPLIED AT THE VOICES, NOT AT THE MASTERING VOICE, and that is a choice
    // the recorder makes for us. IXAudio2MasteringVoice::SetVolume is the
    // obvious one-line answer, but the capture tap is an APO in the mastering
    // voice's EFFECT CHAIN -- effects run BEFORE the voice's own volume -- so a
    // master implemented there would be inaudible in everything R records. Per
    // bus, it is upstream of the tap and the recording is the mix the player
    // actually heard, which is what app_load.inl promises. See applyVolumes().
    //
    // NOT BAKED AND NOT A FLAG. The two bus levels are tuning and live in
    // defaults.h; a master is what somebody drags because the room is quiet,
    // and it starts at unity every run on purpose.
    float volume = defaults::kVolume;   // (1.0 until 2026-11-19 -- the user's level, the slider's middle)
    // ---- what the tools sound like (render/toolsound.h) ------------------
    //
    // The DIRECTORY, not a file: it holds a dozen cues in three subfolders and
    // naming them one by one on a command line would be absurd. In the game's
    // asset tree with the models and the bed, for the same reason they are.
    //
    // `sfx` is the JS engine's SFX BUS -- a second slider under the master, for
    // the sounds the world makes. One number here where it has four, because
    // v2 has two things that make sound rather than five.
    std::string soundDir = asset("game/sound");
    // --snow: winter, in every wood but the desert. See VoxelTerrain::snowOn,
    // and the toggle in the settings that turns it on without a relaunch.
    bool snow = false;
    float sfx = defaults::kSfx;   // (1.0 until 2026-11-19 -- the user's level, the slider's middle)
    // THE FOOTSTEPS' OWN LEVEL (user 2026-09-30: "put a slider in settings
    // under sound for the footstep sounds") -- a gain over the footfalls (and
    // the landing thuds, and v1's grass loop where that is what plays), ON TOP
    // of the SFX bus: SFX still takes them with everything else, this takes
    // them alone. --footsteps on the command line.
    float footsteps = defaults::kFootsteps;

    // ---- how much the hand moves (render/helditem.h) --------------------
    //
    // A GAIN over the stride and the breath. The constants in helditem.h are
    // the 1.00 look; this is how much of it you get, and it is 2.00.
    //
    // COMMAND LINE AND BAKE, with no row in the Y menu. It had one for a few
    // minutes on 2026-09-08 and the answer it produced was "2.00, and take the
    // slider away" -- which is the same shape kBloom and kAutoExposure have,
    // and the menu is shorter for every setting that has stopped being a
    // question.
    float handSway = defaults::kHandSway;

    // ---- what is in the player's hand (render/helditem.h) ---------------
    //
    // IN THE GAME'S ASSET TREE, for the same reason `pines`, `decor` and the
    // ambience bed are: there is one set of assets for this project and two
    // engines that read them, and v2 owns none of its own.
    //
    // A path rather than a flag, so a second tool is a command line away
    // without anything here changing. --no-axe opens with an empty hand.
    std::string axe = asset("game/assets/stone_tools/stone_axe.vox");
    std::string pick = asset("game/assets/stone_tools/stone_pick.vox");
    std::string shovel = asset("game/assets/stone_tools/stone_shovel.vox");
    std::string hoe = asset("game/assets/stone_tools/stone_hoe.vox");
    std::string bow = asset("game/assets/stone_tools/bow_arrow/bow/base.vox");
    std::string arrow = asset("game/assets/stone_tools/bow_arrow/arrow.vox");
    // THE FISHING ROD AND THE STONE SPEAR (user 2026-10-24: "retrieve fishing_rod.vox ... put it in the players hand",
    // "import the stone_spear vox file and put it in the players hand") -- see ForestApp::loadRod
    std::string rod = asset("game/assets/stone_tools/fishing_rod.vox");
    std::string spear = asset("game/assets/stone_tools/stone_spear.vox");
    // ...AND THEY ARE THE WHOLE OPENING KIT on run.bat and developer.bat (user 2026-10-24: "on run.bat the player should
    // spawn with a rod and nothing else" + "make sure all of this works on developer.bat as well"): every dev launch
    // that is not headless. --rod-kit forces it (a --background test), --no-rod-kit keeps the bare arm. See rodKit().
    int rodKit = -1;   // -1 by the launch, 0 off, 1 on
    bool axeOn = true;

    // ---- what is flying through it (render/butterflies.h) ----------------
    //
    // In the game's asset tree with everything else, and a COUNT rather than a
    // switch: nought is the empty wood, and the ceiling is kFlyerInstances --
    // how many slots the acceleration structure reserves. Twenty-four over the
    // eighty-metre disc the flock lives in works out at one butterfly per
    // twenty-odd metres of wood, which is a few in view at a time in the open
    // and one at a time under a canopy.
    std::string butterflyDir = asset("game/assets/life/butterfly");
    // The three species' folders sit under this one -- see Birds::init.
    std::string birdDir = asset("game/assets/life");
    // A .vbdem written by tools/dem2raw.cpp. Empty means the invented
    // landform; set it and the ground becomes measured elevation.
    std::string demPath = asset("engine/assets/dem/rmnp50.vbdem");
    float demBaseM = 20.0f;
    // HOW MANY REAL METRES IN ONE WORLD METRE. Colorado at true scale puts
    // only ~29 DEM postings across the 300 m view disc, so a 10 km mountain
    // arrives as one smooth ramp with no shape in it. Six packs 175 postings
    // into the same disc. demExag puts vertical back after the shrink.
    // ------------------------------------ SIX REAL METRES TO THE WORLD METRE
    // Taken to 1.0 on 2026-09-18 and REVERTED the same day at the user's word
    // ("revert the pine forest scale changes"). True scale worked -- it built
    // and rendered at 55-120 Mpaths/s, and nothing structural objected, because
    // chunks are indexed in X and Z only and the GRADE is identical either way.
    // What it costs is the view: the chunk ring is a 300 m disc, so at 1:1 a
    // mountain is only visible once you are standing on it, and the 50 km
    // window is mostly somewhere you will never walk.
    //
    // `--dem-scale 1` still does all of it, and everything it needed is still
    // here: stemDiv derives from this, the cover's jitter is capped in world
    // metres (CoverField::raw) and the timberline fade converts on load.
    float demScale = 6.0f;
    float demExag = 1.0f;
    // 0: THE MEASURED GROUND AND NOTHING ADDED TO IT (user 2026-09-18: "we're
    // looking for smooth terrain without noise"). This scales BOTH noise
    // octaves on the DEM path -- see VoxelTerrain::heightM -- so --dem-detail
    // 0.45 restores the old roughness exactly and anything between fades it in.
    float demDetail = 0.0f;   // sub-metre roughness over the measured ground
    // --dem-rough: the SAME argument answered per cover class instead of
    // globally. 0 is off and is the default; 1 is the table in
    // VoxelTerrain::roughFor. It scales itself down as the source posting
    // improves, so a 1 m .vbdem invents 18% of what a 10.29 m one does.
    float demRough = 0.0f;
    // Force chooseSpawn() to run even on the --out path, which normally skips
    // it. Without this the only spawn reachable headlessly is the pinned one,
    // so the code the game actually opens with cannot be tested at all.
    bool spawnPick = false;
    bool yawGiven = false;   // --yaw was passed; do not aim the spawn
    // Wave amplitude as a gain on the shader's kWave table. 0 = flat water,
    // which is what v1 ships and what a mapped lake wants.
    // ------------------------------------------------- THE WAVES ARE ON
    // (user 2026-09-18: "you turned off the waves. turn them back on.")
    //
    // This was 0 because the Gerstner field WAS the "water mounds" reported
    // twice -- the four components sum to 0.256 m of displacement over a 5.2 m
    // longest wavelength, which is a sea state, and on a still alpine lake it
    // reads as rolling humps rather than as water moving.
    //
    // ZEROING IT WAS THE WRONG SHAPE OF FIX. "No waves" and "the wrong waves"
    // are not the only two options, and the amplitude was never the thing
    // anyone asked to lose. 0.45 is a bit under half the authored sea state:
    // 0.115 m of displacement, which is chop you can watch without a hump you
    // can stand on. 1.0 is the full table and it is one slider away on [L].
    // 1.000 -- THE FULL AUTHORED TABLE (user 2026-09-18: "make the default wave
    // height 1.000"). 0.256 m of displacement over a 5.2 m longest wavelength.
    // 0.45 was a hedge against the "water mounds" this term caused when it had
    // no slider; it has one on [L] now, so the default can be the real thing.
    float waves = 1.0f;
    // Real hectares per world hectare for stand density. 0 = shrink^2 (36 at
    // shrink 6, one world tree per real tree). 6 gives a fuller wood.
    float stemDiv = 0.0f;
    // Aerial-imagery land cover on the same grid as the DEM. Decides where
    // trees stand and where the ground is bare, from a photograph rather
    // than from a threshold. Empty or missing = the old behaviour.
    std::string coverPath = asset("engine/assets/dem/rmnp50.vbcov");
    // THE ARCTIC'S OWN GROUND -- Deception Island, South Shetlands, set into
    // every arctic piece at load. See VoxelTerrain::carveWorld and
    // engine/assets/dem/README.md. Empty leaves the arctic pieces on the main
    // DEM like every other biome.
    std::string arcticDemPath = asset("engine/assets/dem/deception17.vbdem");
    // WHETHER THE IMAGERY IS BELIEVED ABOUT THE GROUND as well as about the
    // water. See VoxelTerrain::coverGround: --acadia turns it off because the
    // Colorado classifier reads a Maine forest as bare rock, and --cover-water
    // is the flag for any other window it gets wrong.
    bool coverGround = true;
    // TWELVE, HALVED FROM 24 (user 2026-09-14: "reduce the butterflies in
    // half"). The band still reserves 64 -- a reservation is not a population,
    // and shrinking it would cost a structure rebuild to change your mind. This
    // is the number flock_.wanted is set from at load; --butterflies overrides
    // it, and 0 switches them off entirely.
    int butterflies = 12;

    // WHERE THE NOCKED ARROW STARTS, in whole voxels -- the same three numbers
    // the settings panel edits, and applied through the same path, so a value
    // tuned by hand can be pinned on a command line and photographed without
    // being baked into kArrowPos first.
    //
    // NOT `arrow`, which is a few lines up and is the arrow MODEL's path. Two
    // fields called the same thing in one struct is the sort of collision that
    // compiles the day the second one is a different type.
    ArrowOffset arrowNudge;
    // Which tool the hand opens with, as an index into the kit. Exists for the
    // same reason --swing-hold does: a tool you can only reach by scrolling
    // cannot be photographed, measured or regression tested.
    int tool = 0;
    // Print what every swing ran into. Off by default -- it is a line per blow
    // and the blows repeat while the button is held -- but it is the only way
    // to see the reach and the aim without a bite to look at.
    bool swingLog = false;
    // Fell a tree headlessly and print the body's trajectory -- see runFellTest.
    bool fellTest = false;
    // ...and the same fell INSIDE THE REAL FRAME LOOP, rendering -- see
    // tickFellLive. The headless test cannot see what the render path costs.
    bool fellLive = false;
    // Dig the ground out from under a tree with no window, and report whether
    // it came down -- see runFloatTest.
    bool floatTest = false;
    // ...and the shovel's, which needs no window either. See runDigTest.
    bool digTest = false;
    // Survey every row of the /locate life table and check where it lands you
    // -- see runLocateTest. No window either; its whole output is stdout.
    bool locateTest = false;
    // -- HOW MANY [G] PRESSES TO REPLAY, HEADLESS -------------------------
    //
    // (user 2026-09-22: "if 2056 is already the first row of the pine forest,
    //  its not working. fix it".)
    //
    // tests/biome_hop_probe.cpp answers this from a TRANSCRIPTION of
    // respawnToNextBiome, which is exactly the weakness its own header warns
    // about -- it agrees with what the function used to do, not with what it
    // does. This drives the real one.
    int hopTest = 0;
    bool clipTest = false;
    bool wheatTest = false;
    bool biteTest = false;
    bool aimTest = false;
    bool loadTrace = false;
    std::string palProbe;
    bool foodTest = false;   // --food-test: pick an apple and eat it
    bool floatAudit = false;   // --float-audit: what the level leaves unsupported
    // --float-sweep: the WHOLE world's floating geometry, with nothing excused.
    // See runFloatSweep for why --float-test was not enough.
    bool floatSweep = false;
    // --rip-test: shoot the level's walls headlessly and measure the SHAPE of
    // whatever the hanger sweep cuts loose. See runRipTest.
    bool ripTest = false;
    bool chipHoldTest = false;   // --chip-hold-test, see runChipHoldTest
    bool glideTest = false;      // --glide-test, see runGlideTest
    bool levelResetTest = false;
    // --pole-test: cut every free-standing post in the level and check it
    // comes down. The companion to --rip-test; see runPoleTest for why
    // neither may be the only one run.
    bool poleTest = false;
    int refreshFrame = -1;   // --refresh-frame N: press G on frame N
    bool hoeTest = false;
    bool recTest = false;
    bool shaftTest = false;
    bool killTest = false;
    // --duck-test: does a brood outlive its mother? See runDuckTest.
    bool duckTest = false;
    // --lbug-test: does the ladybug double its rate near the player?
    bool lbugTest = false;
    bool soilTest = false;
    // -- WRITE THE LIVE PALETTE OUT AS A MAGICAVOXEL PLATE, THEN EXIT -------
    //
    // The table is built at boot and has never existed as a file, so authoring
    // a new asset has meant guessing at what colours -- and therefore what
    // MATERIALS -- are already in it. See scene/palplate.h for the whole of
    // why, and runPaletteVox for where in the load order it is read.
    bool paletteVox = false;
    // AND NOT OVER game/assets/palette.vox. That file is v1's table, written
    // by tools/palette_vox.py out of a browser and regenerated by
    // tools/hooks/pre-commit whenever a v1 asset moves. The two engines hold
    // DIFFERENT tables that happen to be read the same way, and overwriting
    // one with the other would be silently wrong in both directions.
    std::string paletteVoxOut = asset("game/assets/palette_v2.vox");
    // WHAT A BROKEN WHEAT PLANT PAYS OUT. Files rather than ids, like every
    // other model this engine loads, so an artist can swap them without a
    // build -- see --axe and its siblings.
    std::string wheat = asset("game/assets/decoration/wheat.vox");
    std::string seeds = asset("game/assets/decoration/seeds.vox");
    // ...AND THE RAW MEAT A KILL LEAVES BEHIND (user 2026-09-14: "have
    // life drop a raw steak"). v1's own file, at v1's own path -- its
    // note calls it "RAW MEAT, which a killed land mammal leaves behind".
    // base.vox is the source; the numbered frames beside it are that
    // engine's eat animation, which v2 has nothing to do with.
    std::string steak = asset("game/assets/food/meat/steak/base.vox");
    // THE TWO FRUIT, AND THEY ARE THE FILES THE TREES USE -- see the kit note
    // for why one model serves both the crown and the hand.
    std::string apple = asset("game/assets/decoration/fruit_apple.vox");
    std::string orange = asset("game/assets/decoration/fruit_orange.vox");
    // -- THE ASSAULT RIFLE, WHICH IS THE LEVEL'S AND NOT THE WOOD'S --------
    //
    // (user 2026-09-17: "spawn the player in with an assault rifle when
    // spawning into the o. dont let the player have the gun in the regular
    // sandbox yet.")
    //
    // A path like every other held model, and the FIRST FRAME of the fire
    // strip rather than a base.vox -- this gun has no base.vox. The numbered
    // frames beside it are v1's muzzle flash and its reload, which v2 has
    // nothing to do with yet; 00 is the gun at rest and that is all this needs.
    //
    // IT IS STOWED AT START-UP AND GIVEN ONLY BY [O]. See the kit block below,
    // and App::standInLevel / leaveLevel for the door that hands it over.
    // Loading it here rather than on the keypress is not an optimisation -- it
    // is the rule the pause room and the stone tools were both broken by:
    // colours are served first-come at start-up, and a model that waits for a
    // keypress is asking last, when the table is full. See
    // HeldItem::prewarmColors.
    std::string rifle = asset("game/assets/guns/assault_rifle/fire/00.vox");
    // -- ...AND THE NINE FRAMES OF ITS RELOAD ------------------------------
    //
    // (user 2026-09-18: "there are animations for the reload cycle. look in
    // the assault file.")
    //
    // A DIRECTORY, NOT A LIST OF FILES. HeldItem::addGun takes every .vox in
    // it in numeric order, so re-timing the cycle is a matter of adding or
    // removing frames on disk -- see stripFiles for why a list in the source
    // would be a frame that silently never plays.
    //
    // NOT DERIVED FROM `rifle` ABOVE, though it sits beside it. A path built
    // by string surgery on another path is a path that breaks the day somebody
    // points --rifle at a gun whose rest pose is called base.vox, which is what
    // every OTHER gun in the folder has.
    std::string rifleReload = asset("game/assets/guns/assault_rifle/reload");
    // -- THE HUNTING RIFLE, THE SANDBOX'S GUN (user 2026-09-29: "load in the
    //    hunting rifle into the sandbox") -- its rest pose and its reload
    //    strip, as the assault rifle's. (base.vox in the folder is the
    //    MagicaVoxel scene the frames were cut from; addGun skips it.)
    std::string huntRifle = asset("game/assets/guns/hunting_rifle/00.vox");
    std::string huntRifleReload = asset("game/assets/guns/hunting_rifle/reload");
    std::string huntRifleFire = asset("game/assets/guns/hunting_rifle/fire");   // the bolt, after each shot
    // -- THE PISTOL, WHICH IS THE LEVEL'S SECOND GUN -----------------------
    //
    // (user 2026-09-18: "import the pistol asset into the fps mode. put it in
    // the inventory, when the player scrolls up it selects it.")
    //
    // SAME SHAPE AS THE RIFLE ABOVE: a rest pose and a reload strip beside it,
    // loaded through HeldItem::addGun. This one's rest pose lives under
    // `shoot/` rather than `fire/` and there is no base.vox here either -- the
    // folder is v1's sheet, cut up, and every gun in it is numbered frames and
    // nothing else.
    //
    // 22 VOXELS IN 13 SHADES over the whole strip, three of which the rifle
    // already owns. See the palette note beside the prewarm list: the ten it
    // mints are the reason that list has to know about the reload frames too --
    // four of them carry two shades the rest pose does not.
    std::string pistol = asset("game/assets/guns/pistol/shoot/00.vox");
    std::string pistolReload = asset("game/assets/guns/pistol/reload");
    // -- ...AND THE LAMP YOU PLACE THEM WITH -------------------------------
    //
    // (user 2026-09-17: "put a bulb in my hand when I scroll up from the
    // assault rifle".) The pause room's own art, which is also what gets
    // stamped into the map -- so what is in your hand is the thing you are
    // putting on the ceiling and not a picture of it.
    std::string bulb = asset("source/wip/technology/lightbulb.vox");
    // THE FEATHER (user 2026-10-12: "can you find the feather hand held item? ... when pressing e, have the feather
    // appear in the right hand") -- the crafting grid's quill
    std::string feather = asset("game/assets/life/tropical_life/feather.vox");
    // Hold the swing from the first frame, exactly as --shot-walk holds W. It
    // exists for the same reason that one does: an animation you can only see
    // by holding a mouse button cannot be photographed, measured or regression
    // tested, and picking a --shot-frame off the 570 ms curve is how you look
    // at one phase of it. 34 frames is a whole swing at the default 1/60 dt.
    bool swingHold = false;
    // Hold the DRAW from the first frame, as --swing-hold holds the swing and
    // --shot-walk holds W. Releasing it is what looses an arrow, so a scripted
    // shot draws for --shot-frame frames and never fires; use --shot-loose N to
    // let go on frame N.
    bool drawHold = false;
    // DROP THE HELD ITEM ON A NAMED FRAME, the same idea as --shot-loose above
    // it and for the same reason: a still of an item leaving the hand, or of
    // one lying in the wood, has to be reproducible. Negative never drops.
    int dropFrame = -1;
    // ...AND A SCRIPTED BURST, for the same reason and on the same clock:
    // a shader change cannot be type-checked and an emissive material is
    // exactly the kind that fails SILENTLY -- see the private-material
    // note in render/particles.h. --spark-frame N --shot out.png renders
    // one with the sparks in the air.
    int sparkFrame = -1;
    // ...AND A SCRIPTED ROUND, which is the only way to see the rifle's
    // chip without a hand on the mouse. --level --fire-frame N pulls the
    // trigger on frame N through fireRifle() itself -- not a copy of it --
    // and reports what came out of the wall six frames later, by which
    // time a 120 m/s round has certainly landed.
    int fireFrame = -1;
    // ...AND A SCRIPTED DISCOVERY, in the same family and for the same reason.
    // The banner is earned by the first arrow ever loosed, which is a draw, a
    // release and a shaft in flight -- none of which a headless run can do. On
    // frame N this calls unlockProjectile() itself, so what gets photographed
    // is the real banner on the real path and not a picture of one.
    int achFrame = -1;
    // ...AND A SCRIPTED RELOAD, for the same reason as --fire-frame and on the
    // same clock. Nine drawn frames that only ever play while a magazine is
    // empty cannot be looked at, measured or regression tested by hand: the
    // whole cycle is 1800 ms and it starts on a keypress nobody can time.
    // --level --reload-frame 40 --shot-frame 70 photographs the middle of it,
    // and the pair of them is the only way to see that the gun does not jump
    // when the box grows two rows to hold the magazine. See kReloadMs.
    int reloadFrame = -1;
    // TURNS OF THE WHEEL AFTER ARRIVING IN THE LEVEL, so what one scroll up
    // puts in the hand can be photographed. See the --level dispatch.
    int scroll = 0;
    // -- THE SPARK'S EMISSION, ON THE COMMAND LINE -----------------------
    //
    // A COLOUR THAT HAS TO SURVIVE A TONE CURVE CANNOT BE CHOSEN ON PAPER.
    // The first value looked like a warm amber written down and rendered as
    // pure white, because acesFilmic is per channel and every channel was past
    // its shoulder -- see kSparkEmit. Finding the ratio that comes out orange
    // is a sweep, and a sweep that costs a four-minute BUILD per guess is a
    // sweep nobody finishes. Negative means "use the compiled value".
    float sparkR = -1.0f, sparkG = -1.0f, sparkB = -1.0f;
    // ...and the smoke's, for the same sweep. Negative keeps the compiled one.
    float smokeIor = -1.0f;
    // THE FOUR SPARKS ALONE, for --spark-frame. The smoke is white and opaque
    // now, so a render of the whole burst has no way to tell a spark pixel from
    // a smoke one -- not by brightness and not by hue once the spark is pale.
    // Measuring a colour against a picture that contains two white things is
    // how the last sweep came back saying a lighter yellow was darker.
    bool sparkOnly = false;
    // --tear-only: the death burst frame throws TEARS instead. See above.
    bool tearOnly = false;
    // ...AND THE SAME FOR THE HIT FLASH, which is the other half of this
    // feature that only a picture can check: V6Instance::hurt is a new field
    // and a new branch in the shader, and Slang compiles at runtime, so the
    // C++ build has never seen either. --hurt-frame N walks up to the nearest
    // animal, aims at it and lights it; run it against -1 and diff.
    int hurtFrame = -1;
    // Empty the health bar on this frame -- see --die-frame. For shooting the
    // game over screen, which otherwise needs a live death to look at.
    int dieFrame = -1;
    // --cmd-at N "/tp x z": run one console command on frame N -- how a
    // headless run reaches anything the console can do (a hop, a /locate).
    // Repeatable (2026-10-11): each its own frame and command.
    std::vector<std::pair<int, std::string>> cmdsAt;
    // ...AND THE OTHER HALF OF THE A/B. The walk-up and the aim happen either
    // way; only the flash itself is switched, so the two pictures are of the
    // same animal from the same place and every pixel that differs differs
    // because of the one field being tested. Without this the 'off' run stood
    // somewhere else entirely and the diff was the whole frame.
    bool hurtDim = false;
    // Open straight into the asset editor -- what U does, without the key.
    bool stageAtStart = false;
    // ...with the 1 cm trees on it (--deck-1cm <dir>, 1cm.bat): tools/tree1cm.py's laser-scanned trees, not the world's
    std::string deck1cm;
    // ...with the VR HEADSET on it instead, floating, filmed in cinema mode (--deck-vr, vr.bat; ui/vrheadset.h)
    bool deckVr = false;
    // ...or the ASSET EDITOR'S TREES in that showcase's room instead (--deck-vr-trees, asseteditor.bat): no headset, no
    // podium, no bushes, no buck -- the deck's tree on the cove's floor, , and . to step (deckVr is set with it)
    bool deckVrTrees = false;
    // ...and THE COW ALONE in that room instead of the trees (--deck-cow, asseteditor.bat since 2026-11-18 -- user: "import
    // the cow into the asset editor. nothing else in the asset editor"): the game's own life/cow, its idle clip
    bool deckCow = false;
    // ...and THE APPLE'S END CARD in that room instead (--deck-apple, apple.bat -- user 2026-11-21: "create me a apple.bat that
    // showcases the apple spinning in a white room... make it look similar to the loading screen ... make a cool animation
    // for it for the ending of our trailer"): the loading screen's "voxelbit" in 3D voxels, its letters dropping in one by
    // one, then the game's apple falling in as the dot of the i and spinning -- ForestApp::publishDeckApple
    bool deckApple = false;
    // ...and straight into the building level, which is what O does. Same
    // reason --stage exists: a shot of the level has to be a shot of the place
    // the key opens, not of a second arrangement that can drift from it -- and
    // it is the only way to check the level headlessly, since a key press is
    // not something --shot-frame can make.
    bool levelAtStart = false;
    // --fps-kit (fps.bat's forest map, 2026-11-08): arrive holding the assault rifle, the pistol in the next slot, both
    // loaded, nothing else in the wheel -- what the arcade's levels hand you at the door (standInLevel), on a terrain map
    bool fpsKit = false;
    // --level-no-guns (earth.bat, 2026-11-10: "on earth.bat remove the guns. just have the players hand"): a level hands
    // you the bare hand at the door, on a reset and on getting up again -- not the rifle and pistol (standInLevel)
    bool levelNoGuns = false;
    // --bot-fight (fps.bat, 2026-11-09): the bot summoned at the level's far end with the assault rifle, fighting you
    // (/bot fight; player/app_bot.cpp) -- he shoots you, you shoot him, he respawns
    bool botFight = false;
    // --zombie (fps.bat, 2026-11-13: "put the zombie on the fps.bat map"): one zombie walks in from the map's far end a
    // moment after you arrive, and another comes back each time you kill him (player/app_zombie.cpp)
    bool zombie = false;
    // --tdm (fps.bat, 2026-11-14: "a 4v4 team mode. just team death match"): you + 3 red jacks v 4 greens (player/app_team.cpp)
    bool tdm = false;
    // --spawn-plane (earth.bat, user 2026-11-14: "on spawn, automatically spawn me in a plane... just like what /plane does"):
    // /plane on every spawn -- the first, and each respawn after a death (ForestApp::tickCar)
    bool spawnPlane = false;
    // --start-kit (earth.bat, user 2026-11-14: "in the players inventory.... spawn an axe and a hunting rifle"): the stone
    // axe and the hunting rifle in the wheel at the start (kitTool's two), the bare hand in front -- see app_load
    bool startKit = false;
    // --kit stone_axe,hunting_rifle (physics.bat, '_' = a space; user 2026-11-26: "spawn the player with an axe and hunting rifle"):
    // --start-kit with ITS OWN tools, by name, comma-separated -- in place of kitTool's rod/rifle/pick, at the start and on
    // every respawn. Empty: kitTool's as ever
    std::string kitNames;
    // --forest-sound (fps.bat, 2026-11-09: "can you give me the ambient sounds of the run.bat forest. on fps.bat"): a
    // level heard as if stood in the wood -- the birds' bed, the wind in the trees, the woods' calls (app_frame)
    bool levelForestSound = false;
    // ...or straight into ONE named map of it (--level-map ridgeline).
    std::string levelMapAtStart;
    // ...AND WITH THE SUBJECT ALREADY PICKED, which is what the mouse does.
    // 0 none, 1 the move arrows, 2 the rotation rings. It exists for the same
    // reason --stage does, and the note there gives it: a shot of the deck has
    // to be a shot of the thing the key opens. The handles cannot be reached
    // from a script any other way -- selecting is a click, and a click needs a
    // hand -- so without this the one part of the editor that is pure geometry
    // is the one part no capture can check.
    int gizmoAtStart = 0;
    int shotLoose = -1;

    float sunAz = defaults::kSunAz;
    float sunEl = defaults::kSunEl;
    float turbidity = 2.8f;
    float fogAniso = 0.7f;
    bool fogAnisoGiven = false;
    int pineconesPerTree = 14;
    bool collideProbe = false;
    float fogAmbient = 0.60f;
    bool fogAmbientGiven = false;

    // How much sky light reaches air the up-ray finds under canopy. 1.0 is the
    // old unshadowed term and brings the sun blur back with it.
    float fogSkyUnder = 0.65f;
    bool fogSkyUnderGiven = false;

    // The cloud deck. Given-flags because the defaults live in gpu/clouds.h
    // beside the reasoning for them.
    float cloudCut = 0.45f;
    bool cloudCutGiven = false;
    float cloudVar = 0.26f;
    bool cloudVarGiven = false;
    float cloudSun = 2.2f;
    bool cloudSunGiven = false;
    float cloudMoonKey = 16.0f;
    bool cloudMoonKeyGiven = false;
    // The Hillaire sky. Defaulted from defaults.h like every other start-up
    // setting, so --no-atmosphere is the override rather than --atmosphere
    // being the opt-in.
    bool atmosphere = defaults::kAtmosphere;

    // Airglow and starlight, which the scattering model has no term for -- at 0
    // a deep night is physically honest and visually useless. Only reachable
    // here now that the sky group has left the menu; the default lives on
    // Atmosphere itself, so an unset flag changes nothing.
    float nightFloor = 0.0f;
    bool nightFloorGiven = false;

    // HOW DARK THE NIGHT IS, as one number, and it is a MULTIPLIER over the two
    // things that light a wood after dark rather than a third light of its own:
    // the moon's key (sky.h moonKeyScale) and the airglow floor above it.
    //
    // BOTH, because either alone is a control that lies. The moon is worth tens
    // of times the floor while it is up and near nothing when it is new, so a
    // slider that moved only one of them would do nothing at all on half the
    // nights of the month. 1.0 is the night this engine has always rendered.
    float nightBrightness = defaults::kNightBrightness;

    // -- the sampler's pattern, and the two passes before the curve ---------
    //
    // GATED, AND OFF BY DEFAULT. All three change what a given seed puts on the
    // screen -- the mask by moving where the error lands, the other two by
    // moving the whole picture's level -- so defaulting them on would silently
    // invalidate every reference image this engine has ever been compared
    // against. Each is one flag away.
    bool blueNoise = defaults::kBlueNoise;
    bool autoExposure = defaults::kAutoExposure;
    float bloom = defaults::kBloom;
    float bloomThreshold = 1.0f;
    bool bloomThresholdGiven = false;
    float expKey = 0.14f;
    bool expKeyGiven = false;
    // the auto-exposure multiplier's rails (Post::expMin / expMax) -- --exposure-min 1 = it only ever BRIGHTENS past the
    // manual stop (user 2026-11-27: "its very dark on the floor" -- a wood floor lifted, an open view left as tuned)
    float expMin = 0.15f, expMax = 6.0f;
    bool expMinGiven = false, expMaxGiven = false;
    float moonScale = 1.0f;
    bool moonScaleGiven = false;
    // Pins the phase, 0 full .. 0.5 new. Without it the phase runs off the day
    // counter, which an offline render has no way to advance.
    float moonPhase = 0.0f;
    bool moonPhaseGiven = false;
    float moonKey = 1.0f;
    bool moonKeyGiven = false;

    // SPAWN IN THE TREES, NOT ON THE SUMMIT. World (0,0) is the middle of
    // the DEM window, and that window is centred on Mount Elbert -- so the
    // old default put the player on the bare rock of a 14er, 890 m above
    // the timberline, and the wood reported "0 trees, 710 rocks". This is
    // a forested bench 534 m BELOW the treeline at a 20% grade, with the
    // ground still rising 256 m within the view disc so there is a
    // mountain to look at. --cam-x/--cam-z still override.
    // ON A LAKE SHORE IN ROCKY MOUNTAIN NATIONAL PARK, 2,554 m. REAL metres
    // from the window centre (app_load.inl divides by the shrink).
    //
    // Found by scoring every water body in the window on size AND on how much
    // the ground rises within one view disc of it: this one is 18,240 water
    // samples with 409 m of rise inside 1.8 km, which is water in front and
    // mountain behind. The park's biggest lake scored worse -- 91,886 samples
    // but only 81 m of relief, which is a pond on a flat.
    float camX = -12173.0f, camZ = 8026.0f;
    // Whether the two above were ASKED for. A named camera is a named camera:
    // it pins the offline render, it pins a scripted capture, and it turns the
    // random spawn off. Without this the flags would be silently overwritten by
    // a spawn the user did not ask for.
    bool camGiven = false;
    // -- ...AND WHETHER A *FLAG* NAMED THE PLACE, WHICH IS NOT THE SAME THING -
    //
    // (user 2026-09-19: "have the player spawn at different locations that have
    // water. pick a biome at random.")
    //
    // chooseSpawn roams the whole window now, so the pair above is only a
    // STARTING POINT -- and five flags set it without setting camGiven, which
    // splits into two kinds:
    //
    //   * --lake, --peak and --front NAME A FEATURE. "Take me to the lake" has
    //     one right answer and roaming would quietly turn it into "somewhere
    //     else entirely" while still printing a happy spawn line -- the same
    //     class of silent wrongness the picker itself just had. These set it.
    //
    //   * --acadia and --ouachita pick a WORLD, and their coordinate is a hint
    //     inside it. Both of their own notes already say the picker is meant
    //     to wander off it, and --acadia's was scored for RELIEF rather than
    //     water, which is why it spawned 400 m from any. These do not.
    //
    // So: camGiven is "do not pick at all", camPlace is "pick, but near here".
    bool camPlace = false;
    // --tahoe: roll the spawn at random in the PINE wood each launch, then let
    // the camPlace search settle it -- see chooseSpawn. --cam-x/--cam-z pin it,
    // --spawn N repeats one.
    bool randomPineSpawn = false;
    // 0 means "somewhere new", which is the default for the viewer. Any other
    // value returns to the same place -- the seed is printed on every launch so
    // a spot worth finding again can be. It chooses the BIOME and the shore as
    // well now, so one number still reproduces the whole spawn.
    uint32_t spawnSeed = 0;
    float yaw = 205.0f, pitch = 7.0f;
    float fov = defaults::kFov;
    float aperture = 0.055f;
    float focus = 0.0f;


    // THERE IS NO POINTER ACCELERATION AND NO VIEW WEIGHT (user, 2026-09-06:
    // "remove mouse accel, remove mouse weight from the game"). Both existed,
    // both were sliders, and both are gone rather than defaulted to zero: a
    // setting whose only correct value is off is a row in a menu that can only
    // make the game worse, and the code behind them -- a speed estimate from
    // the event clock, a buffer of owed degrees and an exponential drain --
    // could not be left in place without still being the thing that turns the
    // camera. `sensitivity` is now the whole of the mouse. See applyMouseLook.
    // Metres to advance the camera per frame, offline only. This exists to make
    // the noise while WALKING measurable: comparing two hand-flown screenshots
    // compares two different views as much as two settings. With --walk the
    // camera path is identical in both runs.
    float walk = 0.0f;

    Options() {
        r.width = defaults::kWidth;
        r.height = defaults::kHeight;
        r.maxDepth = defaults::kDepth;
        r.exposure = defaults::kExposure;
        r.shadowLift = defaults::kShadowLift;
    }
};

// Measured on an RTX 4070 at a maximised 3820x1990 window under the OptiX
// engine, and carried over unchanged: they encode a RELATIONSHIP, not a frame
// rate. The single most useful thing they say is that PIXELS COST AND BOUNCES
// ARE NEARLY FREE -- going from three bounces to eight costs a few percent,
// while halving the render scale nearly doubles the frame rate. Left to a
// command line, the instinct is always to cut bounces first, which gives up
// most of the lighting for almost none of the speed.
struct Preset {
    const char *name;
    float scale;
    int depth;
    const char *note;
};

inline const std::vector<Preset> &presets() {
    static const std::vector<Preset> kPresets = {
        {"Max FPS", 0.25f, 3, "noisy until it settles"},
        {"Fast", 0.35f, 8, "full lighting"},
        {"Balanced", 0.50f, 6, ""},
        {"Sharp", 0.70f, 8, ""},
        {"Native", 1.00f, 12, "every pixel traced"},
    };
    return kPresets;
}

// ---------------------------------------------------------------------------
// THE LOOK IS v2's, and the reasoning behind it came with it.
//
// v2 drew its panels by hand -- GDI text into a bitmap, uploaded as a texture,
// hit-tested against its own character grid. Falcor brings Dear ImGui, so none
// of that machinery survives the port. The DESIGN did, because none of it was
// about the machinery:
//
//   AMBER for a title, CYAN for the value you are changing, near-white for a
//   label you can act on, grey for one you can only read. Four roles, four
//   colours, and nothing decorative.
//
//   CONSOLAS, because a column of numbers that does not line up is a column of
//   numbers you have to read one at a time. Falcor registers the same face v2
//   asked GDI for; it only has to be switched on.
//
//   ROUNDED IN PROPORTION TO THE TEXT, clamped at both ends -- below about ten
//   pixels the arc is indistinguishable from a square corner, and much above
//   twenty it stops reading as a rounded rectangle and starts reading as a
//   lozenge.
//
//   THE PANEL DIMS WHAT IS BEHIND IT, so an oversized one is not harmless: it
//   dims a band of the render for no reason. Sized from its content.
// ---------------------------------------------------------------------------
namespace ui {

// v2's, verbatim.
inline ImVec4 rgb(int r, int g, int b, float a = 1.0f) {
    return ImVec4(float(r) / 255.0f, float(g) / 255.0f, float(b) / 255.0f, a);
}
// AMBER ONCE, GOLD NOW, AND IT IS READ NOWHERE -- kept only so a caller that
// reaches for a "title colour" gets the one gold rather than reinventing a
// second. See the unification note over kGreen.
inline ImVec4 kTitle() { return rgb(191, 161, 80); }
// #ffd76a, AND IT IS ONE GOLD RATHER THAN TWO. Lifted from the JS engine's
// style-console.css, where the same value dresses the copyright watermark, the
// menu button hover and the button labels -- and its note says why it is not a
// fresh number: "two golds a few hex apart read as a mistake rather than a
// choice". The frame-rate readout and the watermark share it here for exactly
// that reason. The alpha is the caller's; the watermark asks for 0.64, which
// is that engine's opacity for it, and the readout takes it whole.
// -- A QUARTER DARKER (user 2026-09-22: "make the gold ui 25% darker. again
//    it should be matching the voxelbit all rights reserved text color").
//
//    #ffd76a * 0.75 ON EVERY CHANNEL, which is what "25% darker" means for a
//    colour and is why it is not a fresh hue picked by eye: the ratios between
//    the channels are untouched, so this is the same gold with less light on
//    it rather than a different one.
//
//    IT MOVES THE WATERMARK TOO, and that is the point rather than a side
//    effect -- the ask is that everything keeps matching that text, and the
//    only way that survives a change like this is for the text to be reading
//    the same constant as everything else. It is; see the unification note
//    over kGreen.
inline ImVec4 kGold(float a = 1.0f) { return rgb(191, 161, 80, a); }
// -- ...AND THE WATERMARK KEEPS THE ORIGINAL -----------------------------
//
// (user 2026-09-22: "you seemed to have make the voxelbit all rights reserved
//  text darker? restore the color of that text to the lighter gold".)
//
// #ffd76a, WHICH IS WHERE ALL OF THIS STARTED. The JS engine's style-console.css
// dresses its copyright watermark, its menu button hover and its button labels
// with this one value, and that is the gold the panel was asked to match.
//
// SO THERE ARE TWO AGAIN, AND IT IS DELIBERATE THIS TIME. The unification note
// over kGreen is still right that four golds a few hex apart read as a mistake
// -- but "the UI a quarter darker" and "the watermark unchanged" cannot both be
// true of one constant. This is the reference the rest was measured against, so
// it is the one that does not move; everything else reads kGold and moves
// together. If the watermark should follow the panel down, delete this and put
// the call site back on kGold.
inline ImVec4 kGoldLight(float a = 1.0f) { return rgb(255, 215, 106, a); }
inline ImVec4 kText() { return rgb(226, 232, 240); }
inline ImVec4 kDim() { return rgb(150, 158, 170); }
inline ImVec4 kHot() { return rgb(126, 220, 255); }  // cyan: the live value
inline ImVec4 kNote() { return rgb(128, 140, 155); }
inline ImVec4 kBar() { return rgb(38, 52, 70); }
// 214 of 255, as v2 composed its panel.
inline ImVec4 kPanel() { return rgb(16, 20, 27, 214.0f / 255.0f); }

// -- THE GAME'S OWN THREE ------------------------------------------------
//
// (user 2026-09-20: "remember that the games colors are light green and red.
//  with gold accents".)
//
// The panel was slate and cyan, which is a developer's colour scheme -- it
// belonged to nothing on screen. These are the wood's: the light green is the
// sward's lit end rather than a fresh hue, the red is the hurt flash's, and the
// gold is kGold above, which is already the discovery banner's and the
// watermark's.
//
// -- GOLD LEADS NOW, AND RED IS STILL RESERVED --------------------------
//
// (user 2026-09-20: "instead of green ui theme, make it gold.")
//
// THE NAMES ARE KEPT AND THE COLOURS MOVED, which is the smaller change of
// the two available and the one that cannot miss a call site. kGreen is read
// in nine places across the panel -- the card edge, the titles, the rules, the
// slider grabs, the checkmarks, three hover states -- and renaming it would be
// nine chances to leave one behind and a diff nobody can read. What the theme
// IS lives here; what reads it does not care.
//
// TWO GOLDS, for the reason there were two greens: kGold is the discovery
// banner's and the watermark's and it is bright, which is right for a thing
// you are meant to look at once. A panel wears it on every row, so the lead is
// a shade below that and the dim one is a bronze rather than a grey -- an
// edge and a hover have to read as the same family as the accent, not as its
// absence.
//
// RED IS UNTOUCHED. It means something in this game -- it is what the screen
// does when you are hit -- so it is spent on the one row that destroys work
// (the defaults) and nowhere else. A palette that uses its alarm colour for
// decoration has no alarm colour, and that is as true of a gold theme as of a
// green one.
// =========================================================================
// ONE GOLD. #ffd76a, AND NOTHING ELSE IS GOLD.
// =========================================================================
//
// (user 2026-09-22: "make the gold everywhere match the gold on the voxelbit -
//  all right reserved text color. there should only be one unified gold color
//  everywhere. also make the outlines of the ui box the same color".)
//
// THERE WERE FOUR GOLDS AND THEY WERE ALL DEFENSIBLE SEPARATELY. kGold is the
// watermark's, the frame rate's and the compass's; kGreen was "a shade below
// that" so a panel wearing it on every row would not shout; kGreenDim was "a
// bronze rather than a grey" for edges and hovers; kCardEdge was darker still.
// Four hues a few dozen units apart, which is the exact thing kGold's own note
// warns about -- "two golds a few hex apart read as a mistake rather than a
// choice" -- arrived at one row at a time.
//
// THE ALPHAS STAY AND THAT IS THE WHOLE TRICK. Every one of those four was
// reaching for LESS PRESENCE, not a different colour, and opacity is how you
// say that without a second hue: a separator at 0.35 and a hover at 0.55 read
// exactly as they did, against the same gold the watermark wears. So the
// hierarchy this palette was built for survives and there is one colour in it.
//
// THE NAMES ARE STILL WRONG AND THAT IS STILL DELIBERATE. kGreen has not been
// green since 2026-09-20; it is read in nine places and renaming it would be
// nine chances to leave one behind, in a diff nobody can read. What the theme
// IS lives here; what reads it does not care.
inline ImVec4 kGreen(float a = 1.0f) { return rgb(191, 161, 80, a); }
inline ImVec4 kGreenDim(float a = 1.0f) { return rgb(191, 161, 80, a); }
inline ImVec4 kRed(float a = 1.0f) { return rgb(232, 96, 96, a); }
// The card a settings category sits in, and its edge. Barely lighter than the
// panel behind it: a box you can see the corners of, not a second surface.
inline ImVec4 kCard() { return rgb(24, 30, 39, 232.0f / 255.0f); }
// THE CARD'S EDGE IS THE SAME GOLD, at full strength (user 2026-09-22: "also
// make the outlines of the ui box the same color"). It was rgb(82, 68, 34) --
// "barely lighter than the panel behind it: a box you can see the corners of,
// not a second surface" -- which was written when the edge was one pixel. It
// is four now, and four pixels of near-black around a gold panel reads as a
// gap rather than an outline.
inline ImVec4 kCardEdge() { return rgb(191, 161, 80, 1.0f); }

// =========================================================================
// ...AND THE TWO ENDS OF IT, FOR THE GRADIENT.
// =========================================================================
//
// (user 2026-09-22: "give me a gradient on the ui sliders. a gold gradient.
//  make the gradient top to bottom, lighter color on top. apply the gradient
//  to everything else as well in the ui".)
//
// 1.25x AND 0.75x OF kGold, so the pair AVERAGES to the flat colour it
// replaces. That is what keeps this a gradient rather than a re-tint: a panel
// lit from above still reads as the same gold it was asked to be a quarter
// darker than, and no element changes its apparent weight against the ones
// that are not gold.
//
// THE TOP LANDS ON #efc964, a hair under the watermark's #ffd76a -- which is
// the right relationship and not a coincidence. The watermark is the reference
// the whole palette was measured against (see kGoldLight); the panel now
// catches that colour at its highlight and falls away below it.
inline ImVec4 kGoldTop(float a = 1.0f) { return rgb(239, 201, 100, a); }
inline ImVec4 kGoldBot(float a = 1.0f) { return rgb(143, 121, 60, a); }

}  // namespace ui

// (the caves' own types, named in world/app_cave.inl -- defined in world/cavegen.h and world/cavefield.h)
namespace cave { struct Shape; }
namespace cavefield { class Field; }

// ---------------------------------------------------------------------------
class ForestApp : public SampleApp {
  public:
    // FALCOR'S "Initializing Falcor" BAR GOES AT ONCE -- the voxelbit loading
    // screen (platform/splash.h) is up over it from the first line of main().
    ForestApp(const SampleAppConfig &config, const Options &opt) : SampleApp(config), opt_(opt) {
        getProgressBar().close();
    }

    #include "platform/app_load.inl"
    #include "platform/app_frame.inl"
// (2026-10-30 12:40: a full recompile forced -- see world.h's last line)
