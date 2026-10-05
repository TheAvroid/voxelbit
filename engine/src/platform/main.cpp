// ---------------------------------------------------------------------------
// v2 -- an endless voxel pine forest, path traced on NVIDIA Falcor.
//
//   The world is 10 cm voxels, the same grid the pine_1..9 assets are authored
//   on, so a trunk stands in ground made of the same lattice it is. The terrain
//   is a height field evaluated as a pure function of position and meshed to
//   its exposed faces only -- interior voxels never become geometry. You walk
//   it as a person: 20 voxels to the eye, gravity, a jump, and a head bob.
//
//   WHAT IS NEW IS THE PIPELINE, and nothing else. The world, the walk, the
//   day/night clock, the sky, the BSDFs and the integrator are v2's, carried
//   across with their numbers untouched. What changed is that the renderer
//   underneath them stopped being an OptiX pipeline and became one compute
//   shader doing inline ray tracing.
//
//   THAT IS THE WHOLE POINT OF THIS ENGINE. OptiX is built for offline
//   rendering, and it shows in the shape it forces on a game: a shader binding
//   table that has to be allocated, published and kept in step with what is
//   resident; a device artefact on disk that has to match the exe field for
//   field or the next launch dies with an illegal address; a continuation stack
//   sized for the deepest path any thread might take. None of that is about
//   drawing a forest. Under DXR inline ray tracing there is no table, no
//   separate artefact, and no stack -- the path loop is an ordinary loop in an
//   ordinary kernel, and a ray is a call. See shaders/Trace.cs.slang.
//
// Run with no --out to walk around; with --out to render one frame and exit.
// Scene, camera and sun are all reproducible from --seed.
// ---------------------------------------------------------------------------
#include "Core/SampleApp.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#include <dxgi1_4.h>   // is the screen on the chosen GPU -- see main()
#pragma comment(lib, "dxgi.lib")

#include "core/assetroot.h"
#include "core/loadtrace.h"
#include "platform/crashlog.h"
#include "platform/dred.h"
#include "platform/app.h"
#include "render/streamline.h"

// D3D12 reads this out of the PROCESS IMAGE before anything of ours runs, so it
// has to be exported from the executable and cannot live inside Falcor.dll.
// Without it the redistributable D3D12 runtime beside the exe is ignored, the
// OS one is used instead, and Falcor says so at startup.
FALCOR_EXPORT_D3D12_AGILITY_SDK

using namespace v2;

namespace {

void usage() {
    std::printf(
        "v2 -- voxel pine forest, path traced on Falcor (DXR inline ray tracing)\n"
        "\n"
        "  With no --out, v2 opens a window and you can walk around in it.\n"
        "  With --out, it renders one frame offline and exits.\n"
        "\n"
        "  --width N --height N      image / window size    (default 1280x720)\n"
        "  --terrain-classic         the old terrain (DEM, biomes, water, trees); default is a blank plane\n"
        "  --tahoe                   a true pine forest: Emerald Bay / Desolation Wilderness, Lake Tahoe\n"
        "  --rocky                   the Earth through Rocky (tools/rockybridge/rocky2vb output)\n"
        "  --lauterbrunnen           the Swiss Alps from swisstopo tiles, with the lidar's trees\n"
        "  --spp N                   samples per pixel      (default 64, offline only)\n"
        "  --spf N                   samples traced per displayed frame (viewer)\n"
        "  --shadow-rays N           sun samples per vertex           (default 1)\n"
        "  --shadow-ray-depth N      bounces that get them            (default 1)\n"
        "  --settle                  let a still camera converge; default holds the grain\n"
        "  --background              open minimised, never take focus or the mouse\n"
        "  --loading-window          the loading screen in the game's window, not fullscreen\n"
        "                            (and silent -- see --no-sound)\n"
        "  --ambience F              forest ambience gain, 0 = silent   (default 0.25)\n"
        "                            what you hear is this times the canopy overhead\n"
        "  --sound PATH              the ambience bed; any file Media Foundation reads\n"
        "  --no-sound                open no audio device at all\n"
        "  --axe PATH --pick PATH    the .vox models the hand carries\n"
        "  --shovel PATH             ...and the shovel, which takes the loose ground\n"
        "  --no-axe                  open empty-handed; H toggles, the wheel changes tool\n"
        "  --swing-log               print what each swing ran into\n"
        "  --swing-hold              hold the swing, as --shot-walk holds W\n"
        "  --fell-test               fell a tree with no window and print what the\n"
        "                            body does, frame by frame, then exit\n"
        "  --float-test              dig the ground out from under a tree and a rock\n"
        "                            with no window, and report whether they fall\n"
        "  --dig-test                with no window: what a column is made of, which\n"
        "                            tool takes which band, and twelve swings at one\n"
        "                            spot to prove a pit is dug rather than repeated\n"
        "  --locate-test             with no window: ask /tp for every animal it\n"
        "                            knows, print what each found and how far off, and\n"
        "                            check that standing next to one is dry and clear\n"
        "  --clip-test               with no window: tick every population for a minute\n"
        "  --hoe-test                with no window: swing the hoe at your own feet and\n"
        "  --shaft-test              with no window: dig four metres straight down\n"
        "                            and follow the spoil out of the hole\n"
        "                            check it turns the earth, refuses to dig itself\n"
        "                            deeper, and grows back over\n"
        "  --rec-test                with no window: press R, tab+R and ctrl+R empty-handed and\n"
        "                            with the gun up, and print which one each starts\n"
        "  --wheat-test              with no window: find a stand of wheat, swing at it,\n"
        "                            and check it breaks, pays one wheat and one seed, and\n"
        "                            that both can be walked over and absorbed\n"
        "  --palette-vox [FILE]      with no window: write the LIVE material table out as a\n"
        "                            MagicaVoxel plate and exit, so new art can be authored\n"
        "                            against the colours the table already holds. Defaults\n"
        "                            to game/assets/palette_v2.vox; add --stage or --level\n"
        "                            to include what those places register\n"
        "                            and report any creature that is inside a tree or a\n"
        "                            rock. Run it in BOTH woods -- see --pine\n"
        "  --tool N                  which tool the hand opens with (0 axe, 1 pick,\n"
        "                            2 shovel, 3 bow, 4 empty hand)\n"
        "  --bow PATH --arrow PATH   the bow's draw strip, and what it looses\n"
        "  --draw-hold               hold the draw, as --swing-hold holds the swing\n"
        "  --shot-loose N            ...and let go on frame N, so a shot can be filmed\n"
        "  --reload-frame N          empty the rifle on frame N and reload it, which is\n"
        "                            the only way to photograph the nine-frame cycle\n"
        "  --rifle-reload DIR        where those frames live (numeric .vox order)\n"
        "  --walk F                  offline: advance F m/frame, film resets as it would\n"
        "                            when walking\n"
        "  --depth N                 max path length        (default 10)\n"
        "  --rr N                    first bounce Russian roulette may kill (default 1)\n"
        "  --clamp F                 firefly ceiling on indirect light, 0 = off (default 24)\n"
        "  --out PATH                render offline to this png and exit\n"
        "  --scale F                 game resolution as a fraction of the window   (0.70)\n"
        "                            NOT the window size -- the frame is MADE this big\n"
        "                            and stretched up to fill the window. Under DLSS it\n"
        "                            is what gets produced; the mode picks what is traced.\n"
        "  --flare F                 sun glare and lens flare, 0 = off             (2.0)\n"
        "  --rec SECONDS             record a take this long from startup, then exit\n"
        "  --edit FILE.mp4           open a take in the video editor at startup\n"
        "  --edit-test FILE.mp4      export two quarters of FILE through the editor, then exit\n"
        "  --rec-fps N               recorder capture rate, frames/s                 (60)\n"
        "  --rec-width N             cap the recording width; H.264 stops at 4096  (3840)\n"
        "  --speed F                 walk speed, m/s; sprint is 1.85x it           (4.97)\n"
        "  --sensitivity F           mouse look, degrees of turn per pixel         (0.087)\n"
        "  --eye F                   eye height, metres -- 20 voxels               (2.00)\n"
        "  --seed N                  world seed            (default 20260904)\n"
        "  --view N                  chunks of 25.6 m kept resident, radius, max 24  (15)\n"
        "  --far N                   far ring radius in chunks, drawn at coarse cells; 0 = off  (30)\n"
        "  --far-step N              far ring cell in voxels, 2/4/8/16; doubles past 563 m  (4)\n"
        "  --haze S                  distance haze per metre; 0 = no haze and no rim fade  (0.0001)\n"
        "  --density F               how thick the wood is, 0..1                 (0.3210)\n"
        "  --butterflies N           how many are in the air at once, 0 = none       (24)\n"
        "  --sfx F                   tool and weapon volume; 0 silences them        (1.0)\n"
        "  --arrow-pos X Y Z         nudge the nocked arrow, in whole 10 cm voxels:\n"
        "                            across, along the shaft, up -- the .vox file's own\n"
        "                            axes, and the three the settings panel edits (0 0 0)\n"
        "  --grass F                 fraction of grass columns with a strand      (0.105)\n"
        "  --grass-rows MIN MAX      strand height in voxels                        (3 6)\n"
        "  --flowers F               how thick a flower bed is, 0..1               (0.45)\n"
        "  --rocks F                 rock density                                (0.0075)\n"
        "  --pines DIR               folder with pine_1..9.vox\n"
        "  --decor DIR               folder with rocks/ and flowers.vox\n"
        "  --font PATH               the face all text is drawn in; \"off\" for Consolas\n"
        "                            (default the game's own 3x3-pixel.otf)\n"
        "  --sun-az DEG --sun-el DEG sun position, offline\n"
        "  --no-atmosphere           the OLD Preetham fit instead of Hillaire\n"
        "                            scattering -- cheaper, and its sunset freezes\n"
        "                            once the sun is under the horizon\n"
        "  --night-floor V           airglow/starlight the sky never goes below\n"
        "  --night-brightness M      how dark the night gets -- one master over the\n"
        "                            moon's key light AND the floor above. 1 is as\n"
        "                            rendered, 0 is black, 3 is a readable midnight\n"
        "  --blue-noise              void-and-cluster sampling on the shallow\n"
        "                            dimensions -- same variance, less of it visible\n"
        "  --auto-exposure           a trimmed histogram sets the stop, and adapts\n"
        "  --exposure-key V          what the middle of the frame is aimed at\n"
        "  --bloom V                 lens bloom strength, 0 off\n"
        "  --bloom-threshold V       where highlights start to bloom, exposed units\n"
        "  --time H                  viewer start hour, 0-24\n"
        "  --cycle N                 day/night speed, negative rewinds (default 1)\n"
        "                            a day is 20 minutes at 1x; X + wheel changes it\n"
        "  --turbidity F             haze, 2 clear .. 8    (default 2.8)\n"
        "  --cam-x F --cam-z F       camera ground position -- naming either one also\n"
        "                            turns off the random spawn\n"
        "  --spawn N                 spawn seed; 0 (the default) is somewhere new every\n"
        "                            launch. The world is unchanged -- only where in it\n"
        "                            you wake up. Viewer only; --out keeps its camera.\n"
        "  --yaw DEG --pitch DEG     camera direction      (default 205, 7)\n"
        "  --fov DEG                 vertical fov          (default 80)\n"
        "  --aperture F              OFFLINE lens diameter, metres      (0.055)\n"
        "  --focus F                 offline focus distance      (default: auto)\n"
        "  --exposure F              tone-map exposure\n"
        "  --shadow-lift F           tone curve toe, 0.03 crushed .. 0.20 open  (0.100)\n"
        "  --fog F                   haze density         (default 0.00164)\n"
        "  --fog-sky-under F         how much sky light reaches fog under the\n"
        "                            canopy, 0-1. The sky fill used to be added\n"
        "                            unshadowed, which piled up along whichever\n"
        "                            sightline was longest and read as a sun\n"
        "                            glare that followed the camera. 1 is that\n"
        "                            old behaviour back            (default 0.65)\n"
        "  --demodulate              PHASE B: split the lighting from the texture\n"
        "                            before denoising, and multiply it back after.\n"
        "                            Needed by NRD and the Super Resolution route;\n"
        "                            Ray Reconstruction demodulates internally and\n"
        "                            does NOT want it\n"
        "  --check-demod             prove the split is lossless -- one sample in,\n"
        "                            divided and multiplied straight back, compared\n"
        "                            against the composited trace -- then exit\n"
        "  --no-dlss                 turn off DLSS Ray Reconstruction and accumulate\n"
        "                            instead -- unbiased, and far noisier while walking\n"
        "  --rr-preset N             which Ray Reconstruction model: 5 = preset E\n"
        "                            (the default), 4 = D, 0 = the driver's own pick\n"
        "  --dlss MODE               ultra-performance | performance | balanced |\n"
        "                            quality | dlaa            (default performance)\n"
        "  --shot PATH               run the viewer, write a png, quit -- the only way\n"
        "                            to see a TEMPORAL renderer, which --out cannot\n"
        "  --shot-frame N            how many frames first          (default 240)\n"
        "  --shot-walk               hold W while they run\n"
        "  --shot-ui PATH            photograph the WINDOW instead -- the crosshair and\n"
        "                            the menu live there, not in the render\n"
        "  --menu                    open the settings panel at startup\n"
        // Listed now that it is the ONLY way in -- the panel had a key (I, then
        // O, then L) and has none any more. See App::onKeyEvent.
        "  --water-ui                open the water panel at startup; it has no key\n"
        "  --level                   start in the BUILDING rather than the wood --\n"
        "                            what [O] opens, for a shot that needs no keypress\n"
        "  --level-map <name>        ...straight into one map of it (/tp <name>)\n"
        "  --stage                ...and the same for the asset editor's deck\n"
        "  --ground-stats            print what the ground is made of, region by region,\n"
        "                            and what it is lit by -- sun against sky -- then exit\n"
        "  --fly                     start in fly mode -- no collision, so a scripted\n"
        "  --acadia                  ACADIA NATIONAL PARK: the birch wood on real\n"
        "                            USGS elevation of Mount Desert Island, 10 km at\n"
        "                            true scale with Cadillac Mountain in it. Sets\n"
        "                            --dem, --no-cover, --dem-scale 1 and --birch;\n"
        "                            anything after it on the line still wins\n"
        "  --birch                   pin the world to the birch wood: low rounded\n"
        "                            hills, one light green, beehives in 1%% of trees\n"
        "  --pine                    pin the world to the pine wood. WITHOUT either flag\n"
        "                            the two are BANDS you walk between -- T, /tp birch\n"
        "  --cherry                  pin the world to the cherry wood: the oak's own\n"
        "  --coords                  open with the x y z readout up (F3 toggles it)\n"
        "  --desert                  pin the world to the open sand: dunes, cacti,\n"
        "                            scrub and no water at all\n"
        "  --arctic                  pin the world to the ice: snow, glacier ice,\n"
        "                            bare rock, a sea and penguins. Unpinned, the\n"
        "                            arctic pieces stand on REAL Antarctic ground --\n"
        "                            Deception Island -- and the game opens there\n"
        "  --no-arctic-dem           leave the arctic band on the main DEM\n"
        "  --deathvalley             ...on the REAL thing -- 50 km of Death Valley,\n"
        "                            California, centred on the Mesquite Flat dunes\n"
        "                            ground with pink crowns, pink butterflies and\n"
        "                            the pink songbird. /tp cherry walks there\n"
        "                            walk cannot park itself against a trunk\n"
        "  --shot-dt F               simulated seconds per frame  (default 1/60), so\n"
        "                            two captures cover the same ground\n"
        "  --stats                   print per-frame timings in the viewer\n"
        "  --profile                 measure --shot-frame frames and print where the\n"
        "                            time went -- percentiles, hitches, and how much of\n"
        "                            the main thread the streamer took. No png needed.\n"
        "  --restir                  ReSTIR GI: resample the indirect bounce across\n"
        "                            pixels and frames instead of tracing it fresh\n"
        "  --no-restir-world         ...without the world-space reservoirs, which are\n"
        "                            filed against the voxel face they were found on\n"
        "                            so a disocclusion has something to fall back on\n"
        "  --restir-world-m N        how much confidence one of those may carry (16)\n"
        "  --sharc-stats             count cache occupancy and hit rate, and print\n"
        "                            them with --profile\n"
        "  --sharc-stale N           frames an unwritten cache entry survives (32)\n"
        "  --sharc-hash-grid         file the radiance cache under the SDK's\n"
        "                            distance-quantised hash instead of the exact\n"
        "                            voxel face -- for comparing the two\n"
        "  --nrc-freq                the neural cache's old frequency encoding\n"
        "  --nrc-frozen              load weights and stop training\n"
        "  --nrc-load PATH           start from weights trained earlier -- the voxel\n"
        "                            encoding is what makes these transfer between\n"
        "                            worlds at all\n"
        "  --nrc-save PATH           write the trained weights out on exit\n"
        "  --vulkan                  use Vulkan instead of D3D12\n"
        "  --debug                   turn on the graphics debug layer (slow)\n"
        "  --hdr                     also write a linear .pfm\n");
}

bool argFloat(int argc, char **argv, int &i, float *out) {
    if (i + 1 >= argc) return false;
    *out = std::strtof(argv[++i], nullptr);
    return true;
}
bool argInt(int argc, char **argv, int &i, int *out) {
    if (i + 1 >= argc) return false;
    *out = std::atoi(argv[++i]);
    return true;
}
// Seeds are unsigned and use the whole range. atoi would saturate the top half
// of it at INT_MAX, so a seed the engine printed could not be typed back in.
bool argUint(int argc, char **argv, int &i, uint32_t *out) {
    if (i + 1 >= argc) return false;
    *out = uint32_t(std::strtoul(argv[++i], nullptr, 10));
    return true;
}

// ---------------------------------------------------------------------------
// The cache and resampling flags, lifted OUT of the else-if chain below.
//
// NOT A TIDY-UP. That chain is one nested block per option as far as the
// compiler is concerned, and MSVC stops at 128 of them -- "compiler limit:
// blocks nested too deeply", which is exactly what adding these seven in line
// produced. Anything further of this kind belongs here too.
// ---------------------------------------------------------------------------
// The wood's life, the hand, and what they sound like -- lifted out of the
// else-if chain for the reason the note above gives, and because these six were
// what pushed it back over the limit.
bool parseLifeOpt(const std::string &a, int argc, char **argv, int &i, Options *o) {
    if (a == "--butterflies") { argInt(argc, argv, i, &o->butterflies); return true; }
    if (a == "--butterfly-dir") {
        if (i + 1 < argc) o->butterflyDir = argv[++i];
        return true;
    }
    if (a == "--sound-dir") {
        if (i + 1 < argc) o->soundDir = argv[++i];
        return true;
    }
    if (a == "--sfx") { argFloat(argc, argv, i, &o->sfx); return true; }
    if (a == "--footsteps") { argFloat(argc, argv, i, &o->footsteps); return true; }
    // Three numbers, in whole voxels -- see ArrowOffset in render/bow.h.
    if (a == "--arrow-pos") {
        argInt(argc, argv, i, &o->arrowNudge.across);
        argInt(argc, argv, i, &o->arrowNudge.along);
        argInt(argc, argv, i, &o->arrowNudge.up);
        return true;
    }
    if (a == "--drop-frame") { argInt(argc, argv, i, &o->dropFrame); return true; }
    if (a == "--spark-frame") { argInt(argc, argv, i, &o->sparkFrame); return true; }
    if (a == "--ach-frame") { argInt(argc, argv, i, &o->achFrame); return true; }
    if (a == "--snow") { o->snow = true; return true; }
    if (a == "--fire-frame") { argInt(argc, argv, i, &o->fireFrame); return true; }
    if (a == "--reload-frame") { argInt(argc, argv, i, &o->reloadFrame); return true; }
    if (a == "--scroll") { argInt(argc, argv, i, &o->scroll); return true; }
    if (a == "--rifle-reload") {
        if (i + 1 < argc) o->rifleReload = argv[++i];
        return true;
    }
    if (a == "--hurt-frame") { argInt(argc, argv, i, &o->hurtFrame); return true; }
    if (a == "--die-frame") { argInt(argc, argv, i, &o->dieFrame); return true; }
    if (a == "--hurt-dim") { o->hurtDim = true; return true; }
    if (a == "--spark-only") { o->sparkOnly = true; return true; }
    if (a == "--tear-only") { o->tearOnly = true; return true; }
    if (a == "--smoke-ior") { argFloat(argc, argv, i, &o->smokeIor); return true; }
    if (a == "--spark-emit") {
        argFloat(argc, argv, i, &o->sparkR);
        argFloat(argc, argv, i, &o->sparkG);
        argFloat(argc, argv, i, &o->sparkB);
        return true;
    }
    if (a == "--stage") { o->stageAtStart = true; return true; }
    // --level: arrive in the building rather than the wood. See --stage, and
    // Options::levelAtStart for why a key alone is not enough.
    if (a == "--level") { o->levelAtStart = true; return true; }
    // --level-map <name>: arrive in one named map of the arcade -- what
    // `/locate <name>` does from the console, for a headless shot of it.
    if (a == "--level-map") {
        if (i + 1 < argc) o->levelMapAtStart = argv[++i];
        return true;
    }
    // --gizmo move | rot: open the deck with the subject already selected and
    // that handle up. See Options::gizmoAtStart for why it is a flag.
    if (a == "--gizmo") {
        o->stageAtStart = true;
        o->gizmoAtStart = 1;
        if (i + 1 < argc && argv[i + 1][0] != '-') {
            const std::string g = argv[++i];
            o->gizmoAtStart = (g == "rot" || g == "rotate" || g == "ring") ? 2 : 1;
        }
        return true;
    }
    // A gain over the stride and breath in render/helditem.h -- see kHandSway.
    if (a == "--hand-sway") { argFloat(argc, argv, i, &o->handSway); return true; }
    if (a == "--bird-dir") { if (i + 1 < argc) o->birdDir = argv[++i]; return true; }
    if (a == "--dem") { if (i + 1 < argc) o->demPath = argv[++i]; o->measuredWorld = true; return true; }
    // -----------------------------------------------------------------------
    // --acadia -- THE BIRCH WOOD ON MOUNT DESERT ISLAND.
    //
    // (user 2026-09-18: "can you import the acadia national park dataset, and
    // use our birch trees ontop of the terrain. add the mushroom and rocks of
    // course and the life, the standard things that come with the birch
    // forest.")
    //
    // FOUR SETTINGS, AND EVERY ONE OF THEM IS A CONSEQUENCE OF THE DATASET
    // rather than a taste:
    //
    //   the window   10 km on -68.2700, 44.3550 -- the park's mountain ridge,
    //                Cadillac (465.6 m) through Sargent and Penobscot, with
    //                Eagle Lake and Jordan Pond in it and only 7.8% open sea.
    //                Measured over candidates; an 8 km window is 2.9% sea and
    //                a 12 km is 20%, which is a fifth of the world flat.
    //
    //   --dem-scale 1  TRUE SCALE, and here that is the right answer where in
    //                Colorado it was not. The objection to 1:1 is that a 10 km
    //                mountain crosses a 300 m view disc as one featureless
    //                ramp; Acadia's landforms are 1-2 km wide and 400 m tall,
    //                so a disc holds real curvature. It also fixes the stand
    //                density for free -- see below -- and keeps /locate's band
    //                jump inside the data.
    //
    //   NO COVER, and this is a measurement, not an omission. naip2cov's
    //                classifier is tuned on Colorado and does not transfer:
    //                over this window it calls 41.9% of the island bare ROCK
    //                at a median elevation of 64 m, where the bare granite
    //                domes are all above 250 m. Cross-checked against the DEM
    //                it is draped on, which is the check that catches this.
    //                Trees would then be forbidden over half of a national
    //                park that is famously forested. The water class IS right
    //                (median 2 m -- the sea), so the file is kept beside the
    //                DEM for whenever the classifier learns about Maine.
    //
    //   --birch      "use our birch trees". The bands are 800 m wide and the
    //                world is 10 km, so unforced this would be stripes of
    //                pine, birch and oak across the island.
    //
    // WHY THE SCALE FIXES THE DENSITY: realStemsPerHa is an ALTITUDE table
    // built for Colorado, and everything below 1800 m gets its floor of 120
    // stems a hectare. The target is then divided by the shrink, so at 6 the
    // island would be thinned to 20 stems a world hectare against the 146 the
    // scatter lays down -- a seventh of a wood. At 1 it is 120 against 146,
    // which is the standard wood very nearly untouched.
    //
    // LAST WINS, so --acadia --dem-scale 3 is the island at a third scale and
    // --acadia --cover <file> puts the imagery back. That is why this sets
    // fields rather than being read at load.
    // -----------------------------------------------------------------------
    if (a == "--acadia") {
        o->measuredWorld = true;
        o->demPath = asset("engine/assets/dem/acadia10.vbdem");
        // -- THE IMAGERY, FOR THE WATER AND NOTHING ELSE --------------------
        //
        // The first cut of this dropped the cover entirely, and that was half
        // right in a way worth writing down: the classifier's GROUND is wrong
        // here and its WATER is not, and on a DEM world the imagery is the only
        // thing that makes water at all (waterAt returns kNoWater the moment a
        // DEM is loaded -- an invented sea over measured ground is a plane
        // cutting valleys into islands). So --no-cover bought a forest and paid
        // for it with the entire coast: no sea round an ISLAND, no Eagle Lake,
        // no Jordan Pond, and with them no fish, no ducks, no lily pads, no
        // dragonflies and no frogs -- a third of the life this wood comes with.
        //
        // MEASURED BEFORE TRUSTING IT: 13.0% of the window is water, half of it
        // under 3 m (the sea), the rest clustered at 83 m, which is where those
        // two ponds actually sit; mean grade 5%, and only 9.9% of it on ground
        // steeper than 15%. That is a real coastline, not a shadow artefact.
        o->coverPath = asset("engine/assets/dem/acadia10.vbcov");
        o->coverGround = false;
        o->demScale = 1.0f;
        o->birch = true;
        // -- AND IT HAS TO SPAWN ON THE ISLAND ------------------------------
        //
        // The default camX/camZ are a lake shore in Rocky Mountain National
        // Park quoted in REAL metres from ITS window's centre -- 14.6 km out,
        // which in a 10 km window is not merely the wrong place, it is off the
        // data, on the flat ground heightM holds at the border. That looks
        // exactly like the DEM having failed to load, and it is the trap the
        // note beside the division in app_load.inl warns about from the other
        // direction.
        //
        // 31, 154 IS SCORED, NOT PICKED: over the window at 60 m steps, the
        // spot with ~130 m of relief inside one 300 m view disc, ground between
        // 60 and 180 m asl, under a 22% grade where the player actually stands,
        // no more than a third of the disc flat (which is how a pond reads) and
        // 2 km clear of the border. It comes out on the forested west flank of
        // the Sargent-Penobscot ridge at 44.3537, -68.2697: 152 m up, 129 m of
        // hillside in view, a 17% grade underfoot.
        //
        // NOT camGiven -- the spawn picker still wanders 30-400 m off this for
        // an open, sunlit spot, which is what it is for.
        o->camX = 31.0f;
        o->camZ = 154.0f;
        // NOT camPlace: --acadia picks a WORLD, and this coordinate is a
        // starting hint inside it -- the note above already says the picker is
        // expected to wander off it. Scored for RELIEF, which is why the spawn
        // line said "water is 400 m away" until the roam landed: a starting
        // point chosen for the view is not a starting point beside a lake, and
        // an island is the one window where a shore is never far.
        return true;
    }
    // ------------------------------------------------- THE OAK WOOD'S GROUND
    //
    // (user 2026-09-18: "can you retrieve a dataset for an oak forest
    // elevation. replace the current oak forest terrain with the new
    // dataset.")
    //
    // LAKE OUACHITA, ARKANSAS -- the Ouachita National Forest, 12 km on
    // -93.3000, 34.6600. A drowned dendritic river valley in oak-hickory
    // country: 339 m of relief, 79.1% of the window forest, and the lake's
    // northern arms running up every hollow.
    //
    // WHY NOT THE OZARKS, WHICH IS THE PURER OAK. The first cut of this was
    // the upper Buffalo River in the Boston Mountains -- 12 km on -93.4000,
    // 36.1000, off tile n37w094 -- and on paper it wins: 446 m of relief
    // against 339, and the same 77.7% forest. It was built, and it has NO
    // WATER: one flat body, 1 hectare, 0.01% of the window. The Boston
    // Mountains are an upland with no lakes in them, and the Buffalo is a
    // free-flowing river too narrow for a 10.29 m posting to hold.
    //
    // On a DEM world the imagery is the only thing that makes water at all
    // (waterAt returns kNoWater the moment a DEM is loaded), so that window is
    // a wood with no fish, no ducks, no lily pads, no dragonflies and no
    // frogs -- the same third of the life the note over --acadia weighs, and
    // it loses for the same reason.
    //
    // AND THE SPECIES ARGUMENT IS MOOT, which is what settles it. The Ouachita
    // is oak-hickory-PINE where the Boston Mountains are oak-hickory, and it
    // makes no difference to anything: the cover only ever says forest, meadow
    // or rock, and the trees that go in it are the oak models this engine
    // authored. The real mix chooses nothing here. So the trade is drama
    // against the whole water half of the wood, and 339 m is still more world
    // relief than rmnp50 has after its shrink.
    //
    // MEASURED BEFORE TRUSTING IT:
    //
    //   * 14.3% of the window is water, and ALL of it is at lake level --
    //     15.8% of the 174-258 m band and 0.0% of every band above it. Water
    //     that climbed would show up here as a band that never empties.
    //   * the ridges are 98.4%, 99.4% and 99.5% forest going up, so the
    //     classifier has not smeared rock over the high ground the way it did
    //     on Mount Desert Island -- rock is 3.6% of the whole window. That is
    //     why this one keeps coverGround.
    //   * the DEM water pass found 113,255 samples of lake the photograph had
    //     called something else, which is the reservoir surface the imagery
    //     reads as dark forest. Without that pass this window is a third of a
    //     lake.
    // -- THE SWISS ALPS: Lauterbrunnen, 4 x 4 km at 0.5 m -------------------
    //
    // (user 2026-09-26: "I want data that has alot of detail. We should be
    //  able to generate cliffs, rocks, trees that are hyper detailed" -> "what
    //  about doing the swiss alps?" -> "yes".)
    //
    // swisstopo's open data: swissALTI3D 0.5 m bare ground, SWISSIMAGE 10 cm
    // photograph, swissSURFACE3D lidar (268 M points) -- LV95 tiles E 2633-2637,
    // N 1156-1160: the valley floor south of the village (786-857 m), the
    // Muerren shelf 800 m above it to the west, and the cliff walls between.
    // Built by tools/swissfetch.py -> swissimg.py -> swiss2raw.cpp; see
    // assets/dem/README.md. TRUE SCALE, TRUE HEIGHT: 0.5 m is five voxels.
    //
    // THE PINE because this is spruce country, and pinned so none of the
    // biome machinery (pieces, carve, channels) touches measured ground.
    // -- THE EARTH THROUGH ROCKY (user 2026-09-26: "restart the terrain again
    //    and use this library for mapping the earth data correctly") ------
    //
    // assets/dem/rocky.vbdem/.vbcov are written by tools/rockybridge/rocky2vb
    // from assets/maps/earth.map.json: Rocky (pelicanmapping/rocky) opens the
    // map's layers -- ReadyMap's global 90 m elevation and 15 m imagery, with
    // any finer local survey stacked over them -- and samples them on a
    // transverse Mercator centred on the chosen point, so a world metre is a
    // metre of ground. Built for the Lauterbrunnen block's centre (46.572358,
    // 7.895185), so the same camera stands under the same wall. Any other
    // place on Earth is one rocky2vb run away.
    // -- A TRUE PINE FOREST: EMERALD BAY AND THE DESOLATION EDGE, LAKE TAHOE --
    //
    // (user 2026-09-26: "give me a place in the world that is in the pine
    //  forest and has alot of water pockets and mountains/cliffs".)
    //
    // 6 x 6 km centred on 38.948 N, 120.127 W at 1 m, true scale: Jeffrey and
    // lodgepole pine on glaciated granite, the Velma Lakes, Eagle, Granite and
    // a dozen tarns, the Maggies Peaks walls and the west shore of Emerald Bay
    // (1,898 m, Lake Tahoe's own surface) up to 2,838 m on the crest. USGS
    // 3DEP 1 m lidar ground + 2022 NAIP 0.6 m photographs, mapped through
    // Rocky (assets/maps/tahoe.map.json -> tools/rockybridge/rocky2vb). The
    // lakes are found from the lidar's hydro-flattening (dead-flat and dark).
    //
    // Spawn NEAR, not AT (camPlace): a 7 ha lake at 2,127 m with 158 m of
    // granite within 300 m; the picker finds its shore and faces the water.
    if (a == "--tahoe") {
        o->measuredWorld = true;
        // THE PINE AND, TO ITS WEST, A REAL ASPEN FOREST (user 2026-09-26:
        // "can you use real birch forest terrain from the world?" -> a second
        // real place beside Tahoe; then, of the flat Boundary Waters: "the
        // aspen forest seems alot less mountainy ... is this how a aspin
        // forest looks?" -> Kebler Pass; then, 2026-09-27: "revert the birch
        // forest to the birch forest before that. it was more flat with alot
        // of water" -> the Boundary Waters again). forest.vbdem is
        // tools/vbjoin.cpp's join of bwca (the Boundary Waters near Ely MN,
        // 5 x 6 km, 15.5% water; 3DEP 1 m + NAIP 2021) west of tahoe
        // (6 x 6 km). The Minnesota block is raised 2,044 m to meet the Sierra
        // and bent onto it over 1 km; the seam is at x -500. Tahoe's own
        // coordinates are +2500 in this world. assets/dem/kebler.* (Kebler
        // Pass, Colorado, 1,050 m of relief) is kept: rejoin it with vbjoin.
        o->demPath = asset("engine/assets/dem/forest.vbdem");
        o->coverPath = asset("engine/assets/dem/forest.vbcov");
        o->birchRegion = true;
        o->birchSeamX = -500.0f;
        o->demScale = 1.0f;
        o->demExag = 1.0f;
        o->pineOnly = true;
        o->camX = 416.0f + 2500.0f;   // Tahoe's 7 ha lake, in the joined world
        o->camZ = 657.0f;
        o->camPlace = true;
        // ...BUT WHERE, IS ROLLED (user 2026-09-27: "on spawn, make the spawn
        // random, just make the spawn in the pine forest"). The lake above is
        // only the fallback now -- see chooseSpawn.
        o->randomPineSpawn = true;
        // ...AND A BIRCH WOOD, as a biome of its own, in the wet gentle
        // ground -- lake surrounds, meadow basins, drainages -- where the
        // Sierra's aspen groves are (user 2026-09-26: "inserting the birch
        // forest inside this map ... in a way that fits well and feels
        // natural ... the birch forest needs to be its own biome").
        o->birchWood = 0.0f;   // replaced by the real birch region above
        // THE UNDERSTORY (user 2026-09-27: "can you upgrade the vegetation on
        // the ground?"): greenleaf and pinemat manzanita, huckleberry oak,
        // bush chinquapin, mountain whitethorn and red heather -- the
        // Desolation's montane chaparral. See shrubgen.h and
        // ChunkMesher::chaparralWeight.
        o->sierraShrubs = true;
        // THE FULL STAND. It was halved for a while (standThin 0.5) and then
        // restored (user 2026-09-26: "restore the trees"). To thin it, set
        // o->standThin here -- NOT --density, which saturates at true scale
        // and removes nothing (see VoxelTerrain::standThin).
        return true;
    }
    if (a == "--rocky") {
        o->measuredWorld = true;
        o->demPath = asset("engine/assets/dem/rocky.vbdem");
        o->coverPath = asset("engine/assets/dem/rocky.vbcov");
        o->demScale = 1.0f;
        o->demExag = 1.0f;
        o->pineOnly = true;
        o->lushMeadows = true;
        o->camX = 1150.0f;
        o->camZ = -600.0f;
        o->camGiven = true;
        o->yaw = 250.0f;
        o->yawGiven = true;
        return true;
    }
    if (a == "--lauterbrunnen") {
        o->measuredWorld = true;
        o->demPath = asset("engine/assets/dem/lauterbrunnen.vbdem");
        o->coverPath = asset("engine/assets/dem/lauterbrunnen.vbcov");
        o->demScale = 1.0f;
        o->demExag = 1.0f;
        o->pineOnly = true;
        o->lushMeadows = true;
        // IN THE MEADOW UNDER THE WEST WALL, FACING IT -- hundreds of metres
        // of limestone, the measured spruce at its foot. Pinned (camGiven,
        // yawGiven) because the spawn picker wandered ~1 km off any hint and
        // put the walls out of the view disc; --cam-x/--cam-z/--yaw after
        // this still override it.
        o->camX = 1150.0f;
        o->camZ = -600.0f;
        o->camGiven = true;
        o->yaw = 250.0f;
        o->yawGiven = true;
        return true;
    }
    if (a == "--ouachita") {
        o->measuredWorld = true;
        o->demPath = asset("engine/assets/dem/ouachita12.vbdem");
        o->coverPath = asset("engine/assets/dem/ouachita12.vbcov");
        o->demScale = 1.0f;     // 174-513 m asl: the stand table floors at 120
                                // stems/ha below 1800 m, so a shrink would thin
                                // the wood to a seventh of itself for nothing.
        o->oakOnly = true;
        // ON THE SHORE, IN THE WOOD, WITH A HILLSIDE BEHIND IT. Scored over the
        // window at 25 m steps for forest that is not itself water, the most
        // relief inside 150 m, and the lake within 250 m so the water and
        // everything living in it is a walk away. It comes out at 76 m of
        // hillside in view with the shore 50 m off.
        o->camX = -3950.0f;
        o->camZ = -425.0f;
        // NOT camPlace either, and for the same reason -- plus this one's own
        // note asks for "the lake within 250 m so the water and everything
        // living in it is a walk away", which a 60 m water gate serves better
        // than a single scored coordinate can.
        return true;
    }
    // The two ways back to the old world, kept deliberately.
    if (a == "--no-dem") { o->demPath.clear(); return true; }
    // A NO-OP NOW, AND KEPT SO EVERY SCRIPT AND NOTE THAT USES IT STILL RUNS.
    // The three bands are the default again -- see Options::pineOnly and the
    // 2026-09-18 "fix the birch forest. its not in the world".
    if (a == "--all-woods") { o->pineOnly = false; return true; }
    if (a == "--dem-base") { argFloat(argc, argv, i, &o->demBaseM); return true; }
    if (a == "--dem-scale") { argFloat(argc, argv, i, &o->demScale); return true; }
    if (a == "--dem-exag") { argFloat(argc, argv, i, &o->demExag); return true; }
    if (a == "--dem-detail") { argFloat(argc, argv, i, &o->demDetail); return true; }
    if (a == "--dem-rough") { argFloat(argc, argv, i, &o->demRough); return true; }
    if (a == "--oak-density") { argFloat(argc, argv, i, &o->oakDensity); return true; }
    if (a == "--inset" && i + 1 < argc) { o->insetPath = argv[++i]; return true; }
    if (a == "--inset-at" && i + 2 < argc) {
        argFloat(argc, argv, i, &o->insetX);
        argFloat(argc, argv, i, &o->insetZ);
        return true;
    }
    if (a == "--spawn-pick") { o->spawnPick = true; return true; }
    if (a == "--waves") { argFloat(argc, argv, i, &o->waves); return true; }
    if (a == "--stem-div") { argFloat(argc, argv, i, &o->stemDiv); return true; }
    // The two places worth standing in this window, by name rather than by
    // coordinate. Both are REAL metres from the window centre.
    // Places worth standing, by name. REAL metres from the window centre of
    // whichever .vbdem is loaded -- so --lake/--peak only mean anything with
    // the Front Range window (--dem .../front60.vbdem).
    if (a == "--lake") { o->camX = -10717.0f; o->camZ = -19649.0f; o->camPlace = true;
                         return true; }
    if (a == "--peak") { o->camX = 10316.0f; o->camZ = 18445.0f; o->camPlace = true;
                         return true; }
    if (a == "--front") { o->demPath = asset("engine/assets/dem/front60.vbdem");
                          o->coverPath = asset("engine/assets/dem/front60.vbcov");
                          o->camX = -10717.0f; o->camZ = -19649.0f; o->camPlace = true;
                          return true; }
    if (a == "--cover") { if (i + 1 < argc) o->coverPath = argv[++i]; return true; }
    if (a == "--no-cover") { o->coverPath.clear(); return true; }
    // The imagery for the WATER only -- its lakes and its coast, none of its
    // opinions about trees or bare ground. See VoxelTerrain::coverGround.
    if (a == "--cover-water") { o->coverGround = false; return true; }
    // ...and back again, so --acadia --cover-ground is the island WITH the
    // classifier's opinion of the ground -- which is worth being able to ask
    // for, if only to look at what it got wrong.
    if (a == "--cover-ground") { o->coverGround = true; return true; }
    return false;
}

bool parseCacheOpt(const std::string &a, int argc, char **argv, int &i, Options *o) {
    // The SDK's distance-quantised hash grid, in place of v2's exact voxel face
    // key. For A/B comparison of the two -- see shaders/Sharc.slang.
    if (a == "--sharc-hash-grid") { o->sharcHashGrid = true; return true; }
    // Cache instrumentation, and the eviction window it exists to tune.
    if (a == "--sharc-stats") { o->sharcStats = true; return true; }
    if (a == "--sharc-stale") { argInt(argc, argv, i, &o->sharcStale); return true; }
    if (a == "--sharc-entries") { argInt(argc, argv, i, &o->sharcEntries); return true; }
    // ReSTIR GI, and the world-space reservoirs inside it.
    if (a == "--restir") { o->restir = true; return true; }
    if (a == "--no-restir-world") { o->noRestirWorld = true; return true; }
    if (a == "--restir-world-m") { argInt(argc, argv, i, &o->restirWorldM); return true; }
    // The neural cache: which encoding, and where its weights live.
    if (a == "--nrc-freq") { o->nrcFreqEncoding = true; return true; }
    // Load weights and DO NOT keep learning. What makes "train once, ship the
    // weights" a measurable claim rather than an assertion.
    if (a == "--nrc-frozen") { o->nrcFrozen = true; return true; }
    if (a == "--nrc-sdk") { o->nrcSdk = true; return true; }
    if (a == "--nrc-sdk-radiance") { argFloat(argc, argv, i, &o->nrcSdkRadiance); return true; }
    if (a == "--nrc-sdk-builtin") { o->nrcSdkBuiltin = true; o->nrcSdk = true; return true; }
    if (a == "--nrc-sdk-debug") { argInt(argc, argv, i, &o->nrcSdkDebug); o->nrcSdk = true; return true; }
    // The step size the cache learns at. Exposed because the default it
    // shipped with drives BOTH encodings into the weight clamp -- see the
    // note on learningRate in gpu/nrc.h.
    if (a == "--nrc-lr") { argFloat(argc, argv, i, &o->nrcLr); return true; }
    if (a == "--nrc-load") { if (i + 1 < argc) o->nrcLoad = argv[++i]; return true; }
    if (a == "--nrc-save") { if (i + 1 < argc) o->nrcSave = argv[++i]; return true; }
    return false;
}

bool parse(int argc, char **argv, Options *o, bool *vulkan, bool *debugLayer) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        // OUTSIDE THE CHAIN BELOW, DELIBERATELY. That else-if ladder is at
        // MSVC's nesting ceiling -- adding one more rung is a hard
        // "compiler limit: blocks nested too deeply" (C1061), not a warning.
        // Anything new goes here, before it, and continues.
        if (a == "--water-ui") { o->waterPanelAtStart = true; continue; }
        // BEFORE THE CHAIN (C1061). The loading screen in the game's window --
        // see Options::loadingWindow and platform/splash.h.
        if (a == "--loading-window") { o->loadingWindow = true; continue; }
        // BEFORE THE CHAIN (C1061). The far ring -- see Options::farView.
        if (a == "--far") { argInt(argc, argv, i, &o->farView); continue; }
        if (a == "--far-step") { argInt(argc, argv, i, &o->farStep); continue; }
        if (a == "--horizon") { argFloat(argc, argv, i, &o->horizonM); continue; }
        if (a == "--cmd-at") {
            argInt(argc, argv, i, &o->cmdAtFrame);
            if (i + 1 < argc) o->cmdAt = argv[++i];
            continue;
        }
        // The distance haze per metre; 0 turns it and the rim fade off, which
        // is how a hole in the far ring is told apart from haze.
        if (a == "--haze") { argFloat(argc, argv, i, &o->r.aerialSigma); continue; }
        // BEFORE THE CHAIN -- see the note above. The old terrain generator;
        // the default is the blank plane (VoxelTerrain::flatWorld).
        if (a == "--terrain-classic") { o->terrainClassic = true; continue; }
        // BEFORE THE CHAIN, like every flag added since the C1061 -- see the
        // note above. Puts the three pause buttons up as soon as the spawn has
        // settled, so --shot-ui and --out can photograph them with no
        // keystroke.
        if (a == "--room") { o->roomAtStart = true; continue; }
        // BEFORE THE CHAIN, like every flag added since the C1061 -- see the
        // note above. Surveys the /locate life table with no window at all.
        if (a == "--locate-test") { o->locateTest = true; continue; }
        if (a == "--hop-test") {
            o->hopTest = (i + 1 < argc) ? std::atoi(argv[++i]) : 15;
            continue;
        }
        // ...AND THE SAME, for the check that no animal is inside anything.
        if (a == "--clip-test") { o->clipTest = true; continue; }
        // What each of a model's authored colours became -- see addFlyerModel.
        if (a == "--pal-probe") { if (i + 1 < argc) o->palProbe = argv[++i]; continue; }
        // DOES A HUNTER COME AT YOU AND COST YOU HEALTH -- see runBiteTest.
        if (a == "--bite-test") { o->biteTest = true; continue; }
        // Which animals the crosshair can actually find -- see runAimTest.
        if (a == "--aim-test") { o->aimTest = true; continue; }
        // Where the startup seconds actually go -- see v2::loadMark.
        if (a == "--load-trace") { o->loadTrace = true; continue; }
        // BEFORE THE CHAIN, like every flag added since the C1061 -- see the
        // note above. Writes the live material table out as a MagicaVoxel
        // plate and exits; the optional path overrides where it goes.
        if (a == "--palette-vox") {
            o->paletteVox = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') o->paletteVoxOut = argv[++i];
            continue;
        }
        if (a == "--wheat-test") { o->wheatTest = true; continue; }
        if (a == "--food-test") { o->foodTest = true; continue; }
        if (a == "--float-audit") { o->floatAudit = true; continue; }
        if (a == "--float-sweep") { o->floatSweep = true; continue; }
        if (a == "--rip-test") { o->ripTest = true; continue; }
        if (a == "--chip-hold-test") { o->chipHoldTest = true; continue; }
        if (a == "--glide-test") { o->glideTest = true; continue; }
        if (a == "--level-reset-test") { o->levelResetTest = true; continue; }
        if (a == "--pole-test") { o->poleTest = true; continue; }
        if (a == "--refresh-frame") { argInt(argc, argv, i, &o->refreshFrame); continue; }
        if (a == "--hoe-test") { o->hoeTest = true; continue; }
        if (a == "--rec-test") { o->recTest = true; continue; }
        if (a == "--edit") { if (i + 1 < argc) o->editPath = argv[++i]; continue; }
        if (a == "--edit-test") {
            if (i + 1 < argc) o->editPath = argv[++i];
            o->editTest = true;
            continue;
        }
        if (a == "--shaft-test") { o->shaftTest = true; continue; }
        if (a == "--kill-test") { o->killTest = true; continue; }
        if (a == "--duck-test") { o->duckTest = true; continue; }
        // HERE, NOT IN THE else-if CHAIN BELOW -- that chain is at MSVC's
        // block nesting limit and one more arm is a C1061, not a warning.
        if (a == "--hitch") { o->hitch = true; continue; }
        if (a == "--fell-live") { o->fellLive = true; continue; }
        if (a == "--lbug-test") { o->lbugTest = true; continue; }
        if (a == "--oak") { o->oakOnly = true; continue; }
        if (a == "--cherry") { o->cherryOnly = true; continue; }
        // Out here, not in the else-if chain below: that chain is at MSVC's
        // nesting limit (C1061) and one more link breaks the build.
        if (a == "--no-sl") { o->streamline = 0; continue; }
        if (a == "--sl") { o->streamline = 1; continue; }
        if (a == "--fullscreen") { o->fullscreen = true; o->fullscreenGiven = true; continue; }
        if (a == "--windowed") { o->fullscreen = false; o->fullscreenGiven = true; continue; }
        if (a == "--player") { o->playerBuild = true; o->playerBuildGiven = true; continue; }
        if (a == "--dev") { o->playerBuild = false; o->playerBuildGiven = true; continue; }
        if (a == "--desert") { o->desertOnly = true; continue; }
        // Out here with the other pins, for the C1061 reason above.
        if (a == "--arctic") { o->arcticOnly = true; continue; }
        if (a == "--no-arctic-dem") { o->arcticDemPath.clear(); continue; }
        if (a == "--coords") { o->coords = true; continue; }
        // -- DEATH VALLEY, CALIFORNIA -------------------------------------
        //
        // (user 2026-09-19: "find a desert landscape dataset, somewhere in
        //  california maybe?")
        //
        // THE REAL GROUND UNDER THE DESERT BIOME, the way --acadia is the real
        // ground under the birch wood. A 50 km window on 36.61 N, -117.11 W --
        // the Mesquite Flat dune field, with the valley floor running south
        // east from it and the Grapevine and Panamint ranges either side.
        // Measured off the 3DEP tiles: -83.6 m at the salt pan to 2283 m on
        // the ridge, which is 2366 m of relief and the deepest ground in North
        // America inside the same window.
        //
        // IT FORCES THE BIOME, and that is not a convenience. A DEM world takes
        // its FLOOR from the aerial imagery (mat::GROUND_0..9) and there is no
        // .vbcov for this window -- so without the pin the ground would fall
        // through to a forest floor of soil and litter over Death Valley. The
        // desert biome paints sand by its own rule, which needs no imagery.
        //
        // ...AND THE COVER HAS TO BE CLEARED BY HAND, WHICH COST A LAKE.
        //
        // coverPath is not derived from demPath -- it is a separate option with
        // its own DEFAULT, and that default is Rocky Mountain's. Setting the
        // DEM alone therefore does not give a window with no imagery, it gives
        // Death Valley's ground wearing RMNP's land cover, and the first render
        // of this flag had open water on the horizon of Badwater Basin: the
        // cover raster's lakes, faithfully placed, 300 km from where they are.
        //
        // The biome pin hid half of it. A forced desert paints sand over
        // whatever the cover says the ground is, so the FLOOR looked right and
        // only the water gave it away.
        //
        // "" is the value the loader already understands -- app_load skips the
        // cover entirely when the path is empty -- so this is the flag saying
        // the true thing about its own window rather than a new switch.
        //
        // NO COVER MEANS NO MAPPED WATER, which is exactly right here: Badwater
        // is a salt pan, not a lake, and waterAt returns kNoWater through the
        // whole band anyway.
        if (a == "--deathvalley" || a == "--death-valley") {
            o->demPath = asset("engine/assets/dem/deathvalley50.vbdem");
            o->coverPath = "";
            o->desertOnly = true;
            continue;
        }
        if (a == "--soil-test") { o->soilTest = true; continue; }
        // The same NINE bits the panel sets, for a scripted A/B: 511 is all on,
        // and clearing one proves that term and only that term moved. 507 is
        // what v2 ships with -- everything but the world reflection.
        //
        // THIS IS ONLY AS GOOD AS WHERE THE NUMBER IS APPLIED. It reached the
        // interactive path and not the offline one for as long as it existed,
        // because App::onLoad seeded the tracer two hundred lines past the
        // `--out` return -- so `--out --water-flags 0` and `--water-flags 511`
        // rendered pixel-for-pixel identical images and every scripted A/B of a
        // water term silently compared a picture with itself. Fixed there, and
        // the note at the seeding site says what else belongs above that
        // return.
        if (a == "--water-flags" && i + 1 < argc) {
            o->waterFlags = uint32_t(std::atoi(argv[++i]));
            continue;
        }
        if (a == "--help" || a == "-h") { usage(); return false; }
        else if (a == "--width") argInt(argc, argv, i, &o->r.width);
        else if (a == "--height") argInt(argc, argv, i, &o->r.height);
        else if (a == "--spp") argInt(argc, argv, i, &o->r.spp);
        else if (a == "--walk") argFloat(argc, argv, i, &o->walk);
        else if (a == "--spf") argInt(argc, argv, i, &o->samplesPerFrame);
        else if (a == "--shadow-rays") argInt(argc, argv, i, &o->r.shadowRays);
        else if (a == "--shadow-ray-depth") argInt(argc, argv, i, &o->r.shadowRayDepth);
        else if (a == "--settle") o->constantGrain = false;
        else if (a == "--background") o->background = true;
        else if (a == "--depth") argInt(argc, argv, i, &o->r.maxDepth);
        else if (a == "--rr") argInt(argc, argv, i, &o->r.rrStart);
        else if (a == "--clamp") argFloat(argc, argv, i, &o->r.clampIndirect);
        else if (a == "--grass") argFloat(argc, argv, i, &o->grass);
        else if (a == "--flowers") argFloat(argc, argv, i, &o->flowers);
        else if (a == "--rocks") argFloat(argc, argv, i, &o->rocks);
        else if (a == "--density") argFloat(argc, argv, i, &o->treeDensity);
        else if (a == "--view") argInt(argc, argv, i, &o->view);
        else if (a == "--grass-rows") {
            argInt(argc, argv, i, &o->grassMin);
            argInt(argc, argv, i, &o->grassMax);
        }
        else if (a == "--pines") { if (i + 1 < argc) o->pines = argv[++i]; }
        else if (a == "--decor") { if (i + 1 < argc) o->decor = argv[++i]; }
        else if (a == "--font") { if (i + 1 < argc) o->font = argv[++i]; }
        else if (a == "--sound") { if (i + 1 < argc) o->sound = argv[++i]; }
        else if (a == "--ambience") argFloat(argc, argv, i, &o->ambience);
        else if (a == "--no-sound") o->soundOn = false;
        // THE HAND TOOLS, IN ONE ARM.
        //
        // Three flags that differ only in which string they land in, and they are
        // written as one because MSVC has a HARD LIMIT on how deep an else-if chain
        // may nest -- 128 links, C1061 -- and this parser was one link under it.
        // Adding the shovel as a fourth reached it, and the error names a line at
        // the END of the function rather than the flag that was added, so it reads
        // like the file is broken rather than like the list is full.
        //
        // Folding the family into one arm gives the chain a link back instead of
        // taking one, so this is where the NEXT tool path goes too.
        else if (a == "--axe" || a == "--pick" || a == "--shovel") {
            std::string *dst = (a == "--axe")    ? &o->axe
                               : (a == "--pick") ? &o->pick
                                                 : &o->shovel;
            if (i + 1 < argc) *dst = argv[++i];
        }
        else if (a == "--tool") argInt(argc, argv, i, &o->tool);
        else if (a == "--bow") { if (i + 1 < argc) o->bow = argv[++i]; }
        else if (a == "--arrow") { if (i + 1 < argc) o->arrow = argv[++i]; }
        else if (a == "--draw-hold") o->drawHold = true;
        else if (a == "--shot-loose") argInt(argc, argv, i, &o->shotLoose);
        else if (a == "--no-axe") o->axeOn = false;
        else if (a == "--swing-log") o->swingLog = true;
        else if (a == "--fell-test") o->fellTest = true;
        else if (a == "--float-test") o->floatTest = true;
        else if (a == "--dig-test") o->digTest = true;
        else if (a == "--swing-hold") o->swingHold = true;
        else if (a == "--time") {
            float h = 7.0f;
            argFloat(argc, argv, i, &h);
            o->timeOfDay = (h / 24.0f) - floorf(h / 24.0f);
        }
        else if (a == "--cycle") argFloat(argc, argv, i, &o->cycleSpeed);
        else if (a == "--sun-az") argFloat(argc, argv, i, &o->sunAz);
        else if (a == "--sun-el") argFloat(argc, argv, i, &o->sunEl);
        else if (a == "--turbidity") argFloat(argc, argv, i, &o->turbidity);
        else if (a == "--cam-x") { argFloat(argc, argv, i, &o->camX); o->camGiven = true; }
        else if (a == "--cam-z") { argFloat(argc, argv, i, &o->camZ); o->camGiven = true; }
        else if (a == "--spawn") argUint(argc, argv, i, &o->spawnSeed);
        else if (a == "--yaw") { argFloat(argc, argv, i, &o->yaw); o->yawGiven = true; }
        else if (a == "--pitch") argFloat(argc, argv, i, &o->pitch);
        else if (a == "--eye") argFloat(argc, argv, i, &o->eye);
        else if (a == "--fov") argFloat(argc, argv, i, &o->fov);
        else if (a == "--pinecones") argInt(argc, argv, i, &o->pineconesPerTree);
        else if (a == "--collide-probe") o->collideProbe = true;
        else if (a == "--aperture") argFloat(argc, argv, i, &o->aperture);
        else if (a == "--focus") argFloat(argc, argv, i, &o->focus);
        else if (a == "--exposure") argFloat(argc, argv, i, &o->r.exposure);
        else if (a == "--shadow-lift") argFloat(argc, argv, i, &o->r.shadowLift);
        else if (a == "--deep-lift") argFloat(argc, argv, i, &o->r.deepLift);
        else if (a == "--deep-range") argFloat(argc, argv, i, &o->r.deepRange);
        else if (a == "--fog") argFloat(argc, argv, i, &o->r.fogDensity);
        else if (a == "--fog-aniso") { argFloat(argc, argv, i, &o->fogAniso); o->fogAnisoGiven = true; }
        else if (a == "--fog-ambient") { argFloat(argc, argv, i, &o->fogAmbient); o->fogAmbientGiven = true; }
        else if (a == "--fog-sky-under") { argFloat(argc, argv, i, &o->fogSkyUnder); o->fogSkyUnderGiven = true; }
        else if (a == "--cloud-cut") { argFloat(argc, argv, i, &o->cloudCut); o->cloudCutGiven = true; }
        else if (a == "--cloud-var") { argFloat(argc, argv, i, &o->cloudVar); o->cloudVarGiven = true; }
        else if (a == "--cloud-sun") { argFloat(argc, argv, i, &o->cloudSun); o->cloudSunGiven = true; }
        else if (a == "--atmosphere") o->atmosphere = true;
        else if (a == "--no-atmosphere") o->atmosphere = false;
        else if (a == "--night-floor") {
            argFloat(argc, argv, i, &o->nightFloor);
            o->nightFloorGiven = true;
        }
        // NO GIVEN-FLAG. It is a multiplier with a neutral value, so an unset
        // one is 1.0 and changes nothing -- there is no "unspecified" for it to
        // mean, which is the only thing a given-flag is ever for.
        else if (a == "--night-brightness") argFloat(argc, argv, i, &o->nightBrightness);
        else if (a == "--blue-noise") o->blueNoise = true;
        else if (a == "--no-blue-noise") o->blueNoise = false;
        else if (a == "--auto-exposure") o->autoExposure = true;
        else if (a == "--no-auto-exposure") o->autoExposure = false;
        else if (a == "--bloom") argFloat(argc, argv, i, &o->bloom);
        else if (a == "--bloom-threshold") {
            argFloat(argc, argv, i, &o->bloomThreshold);
            o->bloomThresholdGiven = true;
        }
        else if (a == "--exposure-key") {
            argFloat(argc, argv, i, &o->expKey);
            o->expKeyGiven = true;
        }
        else if (a == "--cloud-moon-key") { argFloat(argc, argv, i, &o->cloudMoonKey); o->cloudMoonKeyGiven = true; }
        else if (a == "--moon") { argFloat(argc, argv, i, &o->moonScale); o->moonScaleGiven = true; }
        else if (a == "--moon-key") { argFloat(argc, argv, i, &o->moonKey); o->moonKeyGiven = true; }
        else if (a == "--moon-phase") { argFloat(argc, argv, i, &o->moonPhase); o->moonPhaseGiven = true; }
        else if (a == "--demodulate") o->demodulate = true;
        else if (a == "--check-demod") { o->checkDemod = true; o->outGiven = true; }
        else if (a == "--no-dlss") o->dlss = false;
        else if (a == "--rr-preset") argInt(argc, argv, i, &o->rrPreset);
        else if (a == "--dlss") {
            if (i + 1 >= argc) { std::fprintf(stderr, "v2: --dlss needs a mode\n"); return false; }
            const std::string m = argv[++i];
            if (m == "ultra-performance") o->dlssQuality = DlssQuality::UltraPerformance;
            else if (m == "performance") o->dlssQuality = DlssQuality::Performance;
            else if (m == "balanced") o->dlssQuality = DlssQuality::Balanced;
            else if (m == "quality") o->dlssQuality = DlssQuality::Quality;
            else if (m == "dlaa") o->dlssQuality = DlssQuality::Dlaa;
            else {
                std::fprintf(stderr, "v2: unknown DLSS mode %s\n", m.c_str());
                return false;
            }
        }
        else if (a == "--shot") { if (i + 1 < argc) o->shotPath = argv[++i]; }
        else if (a == "--shot-frame") argInt(argc, argv, i, &o->shotFrame);
        else if (a == "--shot-walk") o->shotWalk = true;
        else if (a == "--shot-ui") { if (i + 1 < argc) o->shotUi = argv[++i]; }
        else if (a == "--menu") o->menuAtStart = true;
        else if (a == "--ground-stats") o->groundStats = true;
        else if (a == "--fly") o->startFly = true;
        else if (a == "--birch") o->birch = true;
        else if (a == "--pine") o->pineOnly = true;
        else if (a == "--shot-dt") argFloat(argc, argv, i, &o->shotDt);
        else if (a == "--stats") o->stats = true;
        else if (a == "--profile") o->profile = true;
        else if (a == "--hdr") o->writeHdr = true;
        else if (a == "--vulkan") *vulkan = true;
        else if (a == "--nrc") o->nrc = true;
        else if (parseCacheOpt(a, argc, argv, i, o)) { }
        else if (parseLifeOpt(a, argc, argv, i, o)) { }
        // Sky-dome next event estimation, and the irradiance cache. Both are on
        // by default; these turn them off or retune them without a rebuild,
        // which is also how a "did this change the picture" comparison is made.
        else if (a == "--sky-rays") argInt(argc, argv, i, &o->r.skyRays);
        else if (a == "--sky-ray-depth") argInt(argc, argv, i, &o->r.skyRayDepth);
        else if (a == "--no-sky-nee") o->r.skyRays = 0;
        // 0 none, 1 DDGI probes, 2 SHaRC.
        else if (a == "--gi") argInt(argc, argv, i, &o->r.giMode);
        else if (a == "--no-gi") o->r.giMode = 0;
        else if (a == "--gi-depth") argInt(argc, argv, i, &o->r.giDepth);
        else if (a == "--gi-strength") argFloat(argc, argv, i, &o->r.giStrength);
        else if (a == "--cluster-test") o->clusterTest = true;

        // Debug switches: the two halves of the reuse, separately, so a bias can
        // be attributed to one of them instead of guessed at.
        else if (a == "--fg") {
            if (i + 1 < argc) {
                const std::string m = argv[++i];
                o->frameGen = (m == "2x")   ? FrameGen::On2x
                              : (m == "3x") ? FrameGen::On3x
                              : (m == "4x") ? FrameGen::On4x
                                            : FrameGen::Off;
                o->frameGenGiven = true;
            }
        }
        else if (a == "--debug") *debugLayer = true;
        else if (a == "--seed") { int s = 0; argInt(argc, argv, i, &s); o->r.seed = uint32_t(s); }
        else if (a == "--scale") argFloat(argc, argv, i, &o->scale);
        else if (a == "--flare") { argFloat(argc, argv, i, &o->flare); o->flareGiven = true; }
        else if (a == "--rec") argFloat(argc, argv, i, &o->recSeconds);
        else if (a == "--rec-fps") argInt(argc, argv, i, &o->recFps);
        else if (a == "--rec-width") argInt(argc, argv, i, &o->recMaxWidth);
        else if (a == "--speed") argFloat(argc, argv, i, &o->speed);
        else if (a == "--sensitivity") argFloat(argc, argv, i, &o->sensitivity);
        else if (a == "--out" || a == "--render") {
            if (i + 1 < argc) { o->out = argv[++i]; o->outGiven = true; }
        }
        else {
            std::fprintf(stderr, "v2: unknown option %s\n", a.c_str());
            usage();
            return false;
        }
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// RUN ON THE DISCRETE GPU OF A HYBRID LAPTOP.
//
// (user 2026-09-24: a friend's Ryzen 5 7535HS laptop -- Radeon integrated
// graphics AND an RTX 4050 -- died at start-up with "v2: string pointer is
// null".) Windows lists the integrated GPU first on these machines, Falcor
// takes adapter 0 by default, and this engine is NVIDIA-only. These two
// exported symbols are the drivers' documented opt-in: the NVIDIA and AMD
// switchable-graphics drivers both look for them in the EXE and hand it the
// high-performance GPU. main() also picks the NVIDIA adapter explicitly below,
// because the symbols steer the driver, not Falcor's own enumeration.
// ---------------------------------------------------------------------------
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// ---------------------------------------------------------------------------
// IS THIS A HYBRID LAPTOP -- an NVIDIA GPU beside another one, on a machine
// with a battery?
//
// NOT "does the NVIDIA GPU drive a display", which was the first version and
// never fired on the laptop it was written for: NvOptimusEnablement (above)
// makes Optimus hand this process a DXGI view in which the NVIDIA adapter OWNS
// the panel's output, so the one question that should have told them apart
// answers "desktop". What does tell them apart:
//   * a second HARDWARE adapter that is not NVIDIA -- the integrated GPU. A
//     laptop switched to "dGPU only" (a MUX) hides it, and there the NVIDIA GPU
//     really does drive the panel, so that laptop correctly answers no;
//   * a system battery -- which a desktop that simply has its CPU's iGPU
//     enabled in the BIOS does not have.
// Plain system DXGI, because this runs BEFORE Streamline is started. The
// Microsoft Basic Render Driver (0x1414) and software adapters do not count.
// ---------------------------------------------------------------------------
static bool isHybridLaptop() {
    SYSTEM_POWER_STATUS ps{};
    const bool battery =
        GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128u && ps.BatteryFlag != 255u;
    if (!battery) return false;
    IDXGIFactory1 *fac = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&fac))))
        return false;
    bool nvidia = false, other = false;
    IDXGIAdapter1 *ad = nullptr;
    for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        ad->GetDesc1(&d);
        if (d.VendorId == 0x10DEu)
            nvidia = true;
        else if (d.VendorId != 0x1414u && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            other = true;
        ad->Release();
    }
    fac->Release();
    return nvidia && other;
}

// -- THE FRAME THREAD ON A FAST CORE, AND NEVER THROTTLED (2026-10-04 pass) --
//
// (user: "keep optimizing the hitches ... we're looking for smooth experience")
// The dev machine's 14700K is hybrid: 8 P-cores (16 threads) and 12 E-cores at
// roughly half the speed. Windows' power throttling (EcoQoS) moves a process
// it judges to be in the background -- minimised, occluded, or simply not the
// one with focus a moment -- onto the E-cores, and the scheduler may park the
// frame thread there anyway while 26 mesh workers fill the machine. Either way
// a frame's CPU half runs at half speed, and with Reflex timing the GPU to the
// CPU that is a bubble the GPU sits in: the "life 15 ms" frames that are
// 0.7 ms on every other frame. Three settings every engine makes:
//   * the process opts OUT of execution-speed throttling (HighQoS always);
//   * the frame thread is asked to run on the most performant cores only
//     (SetThreadSelectedCpuSets -- a preference the scheduler keeps, not a
//     hard affinity, and only on a hybrid part);
//   * the frame thread runs one step above normal, so a worker never holds
//     its core for a quantum (the workers are already below normal).
// Threads made later do not inherit the core set or the priority.
// V2_CPU_OLD=1 skips all three, for A/B.
static void tuneFrameThreadCpu() {
    if (std::getenv("V2_CPU_OLD")) return;
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
    THREAD_POWER_THROTTLING_STATE tt{};
    tt.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
    tt.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    tt.StateMask = 0;
    SetThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &tt, sizeof tt);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    ULONG len = 0;
    GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
    if (!len) return;
    std::vector<uint8_t> buf(len);
    auto *first = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data());
    if (!GetSystemCpuSetInformation(first, len, &len, GetCurrentProcess(), 0)) return;
    BYTE top = 0, low = 255;
    for (ULONG o = 0; o < len;) {
        const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
        if (e->Type == CpuSetInformation) {
            top = (std::max)(top, e->CpuSet.EfficiencyClass);
            low = (std::min)(low, e->CpuSet.EfficiencyClass);
        }
        o += e->Size;
    }
    if (top == low) {   // not a hybrid part: every core is a fast one
        std::printf("v2: frame thread above normal, never throttled\n");
        return;
    }
    std::vector<ULONG> ids;
    for (ULONG o = 0; o < len;) {
        const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
        if (e->Type == CpuSetInformation && e->CpuSet.EfficiencyClass == top) ids.push_back(e->CpuSet.Id);
        o += e->Size;
    }
    if (!ids.empty() && SetThreadSelectedCpuSets(GetCurrentThread(), ids.data(), ULONG(ids.size())))
        std::printf("v2: frame thread on the %zu fastest logical cores, above normal, never throttled\n", ids.size());
}

int main(int argc, char **argv) {
    // -- BEFORE ANYTHING ELSE, INCLUDING THE STOPWATCH ------------------
    //
    // A crash that happens during startup is still a crash, and the handler
    // costs one system call to install. See platform/crashlog.h for what it
    // writes and why the WER record on its own was not enough to act on.
    v2::installCrashHandler();
    // PROVE IT WORKS, ON DEMAND. A crash reporter that has never reported a
    // crash is a guess; V2_CRASH_TEST=1 faults deliberately here and the run
    // should leave v2-crash.log and a .dmp behind and nothing else. It is an
    // env var rather than a flag so it cannot be reached by accident from the
    // launcher, and it costs one getenv.
    if (const char *ct = std::getenv("V2_CRASH_TEST"))
        if (ct[0] == '1') {
            std::printf("v2: V2_CRASH_TEST -- faulting on purpose\n");
            std::fflush(stdout);
            volatile int *p = nullptr;
            *p = 1;
        }
    v2::loadT0();   // start the stopwatch before anything else -- see loadtrace.h
    tuneFrameThreadCpu();
    Options o;
    bool vulkan = false, debugLayer = false;
    if (!parse(argc, argv, &o, &vulkan, &debugLayer)) return 0;
    if (o.r.width < 8 || o.r.height < 8 || o.r.spp < 1) {
        std::fprintf(stderr, "v2: nonsensical image parameters\n");
        return 1;
    }
    o.scale = clampf(o.scale, 0.10f, 2.0f);

    // FULLSCREEN FOR PLAYERS, A WINDOW FOR THE DEVELOPER -- see
    // Options::fullscreen. The installer names the exe voxelbit.exe; the build
    // tree's is v1.exe, so the file's own name tells the two apart.
    if (!o.fullscreenGiven) {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        const char *base = std::strrchr(self, '\\');
        base = base ? base + 1 : self;
        o.fullscreen = _stricmp(base, "voxelbit.exe") == 0;
    }
    // ...AND THE SAME NAME DECIDES WHICH TOOLS THERE ARE -- see Options::playerBuild.
    if (!o.playerBuildGiven) {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        const char *base = std::strrchr(self, '\\');
        base = base ? base + 1 : self;
        o.playerBuild = _stricmp(base, "voxelbit.exe") == 0;
    }
    if (o.playerBuild) std::printf("v2: the players' build -- no flight, console, day speed or arcade key\n");
    std::printf("v2: %s%s\n", o.fullscreen ? "fullscreen" : "windowed",
                o.fullscreenGiven ? "" : o.fullscreen ? " (installed game)" : " (dev build)");

    // -- Streamline, BEFORE Falcor exists --------------------------------
    //
    // slInit has to run before the D3D12 device is created, because what
    // Streamline does is stand underneath device and swapchain creation. Once
    // Falcor has made a real device it is too late -- there is nothing left to
    // interpose on, and Frame Generation has nowhere to put a frame.
    //
    // That is why this is in main() and not in onLoad(): SampleApp creates the
    // device in its own constructor, so onLoad is already past the point of no
    // return. See gpu/streamline.h for the whole mechanism.
    //
    // Vulkan is skipped deliberately. This integration is D3D12 -- it asks for
    // sl::RenderAPI::eD3D12 and hands Streamline an ID3D12Device -- and calling
    // it on a Vulkan run would initialise a Streamline that then refuses every
    // feature, printing failures for something nobody asked for.
    // UNCONDITIONAL, matching v6. Guarding this on the backend looked tidy --
    // the integration is D3D12 -- but preInit only loads the interposer and
    // resolves entry points; it is init() that needs a device. Skipping it on
    // Vulkan changed nothing there and was one more way for the two engines to
    // differ while chasing why frame generation was inert.
    //
    // ...EXCEPT ON A HYBRID LAPTOP (user 2026-09-24). An RTX 4050 laptop whose
    // panel is on the integrated Radeon died on its first present() with E_FAIL
    // -- and still did with --fg off and with --no-dlss, so it was not a
    // feature: it was Streamline's interposer standing in the present path at
    // all. --vulkan, which never goes near it, got past that frame, and --no-sl
    // RAN THE GAME on that laptop. So on a hybrid laptop (isHybridLaptop)
    // Streamline is not started; the game then runs as it does on a machine
    // without it (no frame generation, no Reflex, Ray Reconstruction straight
    // through NGX). --sl / --no-sl decide it by hand.
    const bool hybrid = !vulkan && isHybridLaptop();
    if (hybrid) std::printf("v2: hybrid-graphics laptop\n");
    const bool useSl = o.streamline == 1 || (o.streamline == -1 && !hybrid);
    if (useSl)
        Streamline::preInit(Falcor::getRuntimeDirectory());
    else
        std::printf("v2: Streamline off%s -- no frame generation or Reflex\n",
                    o.streamline == 0 ? " (--no-sl)" : " (--sl turns it on)");

    SampleAppConfig c;
    c.deviceDesc.type = vulkan ? Falcor::Device::Type::Vulkan : Falcor::Device::Type::D3D12;
    c.deviceDesc.enableDebugLayer = debugLayer;
    // THE NVIDIA ADAPTER, NOT ADAPTER 0 -- see NvOptimusEnablement above. On a
    // desktop with one card this picks the same GPU it always did; on a hybrid
    // laptop it is the difference between the RTX and the integrated Radeon.
    {
        const auto gpus = Falcor::Device::getGPUs(c.deviceDesc.type);
        for (size_t i = 0; i < gpus.size(); ++i) {
            std::printf("v2: GPU %zu: %s%s\n", i, gpus[i].name.c_str(),
                        gpus[i].vendorID == 0x10DEu ? "  (NVIDIA)" : "");
            if (gpus[i].vendorID == 0x10DEu && c.deviceDesc.gpu == 0 &&
                (i == 0 || gpus[0].vendorID != 0x10DEu))
                c.deviceDesc.gpu = uint32_t(i);
        }
        if (!gpus.empty())
            std::printf("v2: using GPU %u\n", unsigned(c.deviceDesc.gpu));

        // Frame generation needs Streamline, which a hybrid laptop does not get
        // (see useSl above) -- so it starts off there unless --fg asked for it.
        if (hybrid && !o.frameGenGiven) o.frameGen = FrameGen::Off;
        std::fflush(stdout);
    }
    c.windowDesc.width = o.r.width;
    c.windowDesc.height = o.r.height;
    // THE NAME THE GAME HAS, NOT THE ONE THE BRANCH HAD (user 2026-09-21).
    // "v2 -- pine forest (Falcor)" is three internal facts -- the engine
    // revision, the biome it opened on when it only had one, and the renderer
    // it links -- none of which is the product. The [background] tag stays:
    // that is a state of THIS window and the only way to tell two apart.
    c.windowDesc.title = o.background ? "voxelbit v1.5 [background]" : "voxelbit v1.5";
    c.windowDesc.resizableWindow = true;
    // Straight to the taskbar rather than shown and then minimised: the latter
    // flashes a window across whatever the person at the keyboard is looking at.
    //
    // ...AND ANY AUTOMATED CAPTURE IMPLIES IT. A --shot or --shot-ui run is a
    // script taking a picture; it needs a window because it photographs the
    // swap chain WITH the interface on it, but it has no business appearing in
    // front of whoever is at the keyboard. Forgetting --background on one of
    // those is a mistake with no upside, so it is not a mistake that can be
    // made any more.
    if (o.background || !o.shotUi.empty() || !o.shotPath.empty())
        c.windowDesc.mode = Falcor::Window::WindowMode::Minimized;

    // -----------------------------------------------------------------------
    // NO WINDOW AT ALL FOR ANYTHING THAT ONLY PRINTS.
    //
    // SampleApp then skips the message loop and simply runs, which is what a
    // one-frame render wants -- and it is equally what the three HEADLESS
    // DIAGNOSTICS want. They were not on this list, so --fell-test,
    // --float-test and --dig-test each opened a real window, took the focus and
    // sat on top of whatever the user was doing, for a run whose entire output
    // is text on stdout. Reported, twice.
    //
    // A test that has to be watched is a test with a bug in it. If one of these
    // ever needs pixels it should take a --shot like everything else, which is
    // covered by the minimise above.
    // -----------------------------------------------------------------------
    // -- ...AND --spawn-pick IS ONE OF THEM (user 2026-09-21: "stop opening
    //    up the game on my screen") -- THE FOURTH REPORT OF THIS -----------
    //
    //    It prints a position, an openness and a yaw and then exits. There was
    //    never a frame worth looking at, and it was missing from this list for
    //    no reason but that nobody had added it: the gate is a hand-written
    //    disjunction, so a flag that does not run the game is headless only if
    //    somebody remembered to say so, and the cost of forgetting lands on
    //    whoever is at the keyboard.
    c.headless = o.spawnPick || o.outGiven || o.fellTest || o.floatTest || o.digTest ||
                 o.hopTest > 0 || o.locateTest ||
                 o.clipTest || o.wheatTest || o.hoeTest || o.foodTest || o.floatAudit || o.floatSweep || o.ripTest || o.chipHoldTest || o.glideTest || o.poleTest || o.levelResetTest ||
                 o.shaftTest || o.killTest || o.soilTest || o.duckTest || o.lbugTest ||
                 o.recTest;

    // Every device failure in this engine arrives as an exception carrying the
    // call that failed and the driver's own description of why. Catching it
    // here means the exit path prints that, rather than the "terminate called
    // after throwing" an uncaught one would.
    // -- THE GPU'S OWN BLACK BOX, BEFORE THE DEVICE EXISTS --------------
    //
    // (user 2026-09-21: "when killing a peice of life my game crashes",
    //  with DXGI_ERROR_DEVICE_REMOVED.)
    //
    // A removed device is not a CPU fault, so crashlog.h cannot see it: the
    // GPU faults, the driver tears the device down, and the stack then names
    // whatever innocent call happened to be next (Gui::render, in the report
    // this was written for). DRED records what the GPU actually did.
    //
    // BEFORE ForestApp, WHICH CREATES THE DEVICE. The settings object only
    // affects devices made after it; called later, every field reads back
    // empty and that looks exactly like "DRED found nothing".
    //
    // --debug implies it, since anybody passing that is already hunting.
    {
        const char *e = std::getenv("V2_DRED");
        v2::enableDred(debugLayer || (e && e[0] == '1'));
        // ...and the slow one, only when asked by name.
        const char *g = std::getenv("V2_GBV");
        v2::enableGbv(g && g[0] == '1');
    }
    v2::loadTraceOn = o.loadTrace;
    v2::loadMark("args parsed  (this gap is the C runtime, Streamline and NGX)");
    // THE VOXELBIT LOADING SCREEN, in place of Falcor's -- see platform/splash.h.
    // Only for a launch somebody is going to look at: never headless, never
    // minimised (--background, --shot), which is every test and every tool.
    // -- ...AND NO "NOT RESPONDING" GHOST OVER IT (user 2026-09-28: "the
    //    voxelbit loading screen shows breifly then gets replaced by the white
    //    screen, then at the end the voxelbit loading screen appears again").
    // The main thread pumps no messages while it loads, so after five seconds
    // Windows swaps the game's window for a white ghost of it -- which sits
    // over the windowed splash until the load ends and the ghost goes. The
    // splash is what tells the player the game is alive; the ghost is not
    // needed.
    DisableProcessWindowsGhosting();
    if (!c.headless && c.windowDesc.mode != Falcor::Window::WindowMode::Minimized) {
        v2::Splash::get().start(v2::asset("engine/assets/loading"), o.loadingWindow, o.r.width, o.r.height);
        // -- AND THE GAME'S WINDOW STAYS HIDDEN UNTIL IT HAS A FRAME (user
        //    2026-09-28: "theres still a white screen that pops up in the
        //    beggining"). splash.log showed it: Falcor showed and focused its
        //    window two seconds in, unpainted -- white -- and on top, until
        //    the splash's next frame put itself back over it. With this
        //    Falcor makes the window hidden (external/falcor Window.cpp) and
        //    onFrameRender shows it once the first frame is presented, so the
        //    loading screen is the only window there is while the game loads.
        _putenv_s("FALCOR_WINDOW_START_HIDDEN", "1");
    }
    try {
        // ON THE HEAP, NOT THE STACK. The app holds the World by value, and
        // the World holds its debris table inline -- at 2048 slots that pushed
        // the object past the main thread's 1 MB stack and the exe died before
        // its first line of output with 0xC00000FD. The heap has no such
        // ceiling, so the table can be sized for what it holds.
        const auto appHeap = std::make_unique<ForestApp>(c, o);
        ForestApp &app = *appHeap;
        v2::loadMark("Falcor device + window");
        // Remembered for the crash path, which runs when the device is
        // already dead and cannot go looking for it.
        v2::noteDredDevice(
            app.getDevice()->getNativeHandle().as<ID3D12Device *>());
        // ...AND HANG THE REPORT ON EVERY DOOR OUT. Falcor does not always
        // throw -- see the note in dred.h -- so the catch below is the least
        // reliable of the three.
        v2::installDeviceRemovedReporter(
            (Falcor::getRuntimeDirectory() / "v2-crash.log").string());
        std::printf("v2 -- Falcor 8.0, %s, on %s\n", vulkan ? "Vulkan" : "D3D12",
                    app.getDevice()->getInfo().adapterName.c_str());
        std::fflush(stdout);
        return app.run();
    } catch (const std::exception &e) {
        std::fprintf(stderr, "\nv2: %s\n", e.what());
        // ...AND IF THE DEVICE IS GONE, WHY. Silent for every other failure
        // -- it asks GetDeviceRemovedReason first. The log is the same file
        // crashlog.h appends to, so a bug report carries both halves.
        {
            const std::string log =
                (Falcor::getRuntimeDirectory() / "v2-crash.log").string();
            v2::reportDeviceRemoved(log.c_str());
        }
        return 1;
    }
}
