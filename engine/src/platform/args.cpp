// ---------------------------------------------------------------------------
// args.cpp -- every command-line flag, as one table. See args.h.
//
// HOW A ROW READS. Each row is the flag's name(s) and a body that consumes its
// value(s) from argv; the body's variables are the parser's own (argc, argv,
// i, o, vulkan, debugLayer, and `a`, the flag as typed):
//
//     {{"--spp"}, V2_FLAG { argInt(argc, argv, i, &o->r.spp); return Took; }},
//
//   return Took   the flag is handled; on to the next argument
//   return Stop   stop parsing; parseArgs returns false (--help, a bad value)
//   return Pass   not this row after all -- the scan goes on to the next one
//                 (a row whose guard is not met: `--inset` without a path)
//
// FIRST MATCH WINS, in table order -- the same rule the chain had, and the
// rows are in the order the chain tested them (moved by a script on
// 2026-10-04, bodies verbatim: `continue` became Took, `return false` Stop).
// No name appears twice; keep it that way.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "platform/args.h"

namespace v2 {

// Every flag this build knows, straight from the table -- the hand-written text
// above covers the common ones; this is the complete list.
void listFlags();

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
        "                            (the default), 6 = F (DLSS 4.5), 4 = D,\n"
        "                            0 = the driver's own pick\n"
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
    listFlags();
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

namespace {

enum Act { Took, Stop, Pass };

#define V2_FLAG \
    [](const std::string &a, int argc, char **argv, int &i, Options *o, bool *vulkan, \
       bool *debugLayer) -> Act

struct Flag {
    const char *names[3];
    Act (*take)(const std::string &a, int argc, char **argv, int &i, Options *o, bool *vulkan,
                bool *debugLayer);
};

const Flag kFlags[] = {
    {{"--water-ui"}, V2_FLAG { o->waterPanelAtStart = true; return Took; }},
    // The loading screen in the game's window --
    // see Options::loadingWindow and platform/splash.h.
    {{"--loading-window"}, V2_FLAG { o->loadingWindow = true; return Took; }},
    // The far ring -- see Options::farView.
    {{"--far"}, V2_FLAG { argInt(argc, argv, i, &o->farView); return Took; }},
    {{"--far-step"}, V2_FLAG { argInt(argc, argv, i, &o->farStep); return Took; }},
    {{"--horizon"}, V2_FLAG { argFloat(argc, argv, i, &o->horizonM); return Took; }},
    {{"--cmd-at"}, V2_FLAG {
        int at = -1;
        argInt(argc, argv, i, &at);
        if (i + 1 < argc) o->cmdsAt.push_back({at, argv[++i]});
        return Took;
    }},
    // The distance haze per metre; 0 turns it and the rim fade off, which
    // is how a hole in the far ring is told apart from haze.
    {{"--haze"}, V2_FLAG { argFloat(argc, argv, i, &o->r.aerialSigma); return Took; }},
    // The old terrain generator;
    // the default is the blank plane (VoxelTerrain::flatWorld).
    {{"--terrain-classic"}, V2_FLAG { o->terrainClassic = true; return Took; }},
    // Puts the three pause buttons up as soon as the spawn has
    // settled, so --shot-ui and --out can photograph them with no
    // keystroke.
    {{"--room"}, V2_FLAG { o->roomAtStart = true; return Took; }},
    // Surveys the /locate life table with no window at all.
    {{"--locate-test"}, V2_FLAG { o->locateTest = true; return Took; }},
    {{"--hop-test"}, V2_FLAG {
        o->hopTest = (i + 1 < argc) ? std::atoi(argv[++i]) : 15;
        return Took;
    }},
    // ...AND THE SAME, for the check that no animal is inside anything.
    {{"--clip-test"}, V2_FLAG { o->clipTest = true; return Took; }},
    // What each of a model's authored colours became -- see addFlyerModel.
    {{"--pal-probe"}, V2_FLAG { if (i + 1 < argc) o->palProbe = argv[++i]; return Took; }},
    // DOES A HUNTER COME AT YOU AND COST YOU HEALTH -- see runBiteTest.
    {{"--bite-test"}, V2_FLAG { o->biteTest = true; return Took; }},
    // Which animals the crosshair can actually find -- see runAimTest.
    {{"--aim-test"}, V2_FLAG { o->aimTest = true; return Took; }},
    // Where the startup seconds actually go -- see v2::loadMark.
    {{"--load-trace"}, V2_FLAG { o->loadTrace = true; return Took; }},
    // Writes the live material table out as a MagicaVoxel
    // plate and exits; the optional path overrides where it goes.
    {{"--palette-vox"}, V2_FLAG {
        o->paletteVox = true;
        if (i + 1 < argc && argv[i + 1][0] != '-') o->paletteVoxOut = argv[++i];
        return Took;
    }},
    {{"--wheat-test"}, V2_FLAG { o->wheatTest = true; return Took; }},
    {{"--food-test"}, V2_FLAG { o->foodTest = true; return Took; }},
    {{"--float-audit"}, V2_FLAG { o->floatAudit = true; return Took; }},
    {{"--float-sweep"}, V2_FLAG { o->floatSweep = true; return Took; }},
    {{"--rip-test"}, V2_FLAG { o->ripTest = true; return Took; }},
    {{"--chip-hold-test"}, V2_FLAG { o->chipHoldTest = true; return Took; }},
    {{"--glide-test"}, V2_FLAG { o->glideTest = true; return Took; }},
    {{"--level-reset-test"}, V2_FLAG { o->levelResetTest = true; return Took; }},
    {{"--pole-test"}, V2_FLAG { o->poleTest = true; return Took; }},
    {{"--refresh-frame"}, V2_FLAG { argInt(argc, argv, i, &o->refreshFrame); return Took; }},
    {{"--hoe-test"}, V2_FLAG { o->hoeTest = true; return Took; }},
    {{"--rec-test"}, V2_FLAG { o->recTest = true; return Took; }},
    {{"--edit"}, V2_FLAG { if (i + 1 < argc) o->editPath = argv[++i]; return Took; }},
    {{"--edit-test"}, V2_FLAG {
        if (i + 1 < argc) o->editPath = argv[++i];
        o->editTest = true;
        return Took;
    }},
    {{"--shaft-test"}, V2_FLAG { o->shaftTest = true; return Took; }},
    {{"--kill-test"}, V2_FLAG { o->killTest = true; return Took; }},
    {{"--duck-test"}, V2_FLAG { o->duckTest = true; return Took; }},
    {{"--hitch"}, V2_FLAG { o->hitch = true; return Took; }},
    {{"--fell-live"}, V2_FLAG { o->fellLive = true; return Took; }},
    {{"--lbug-test"}, V2_FLAG { o->lbugTest = true; return Took; }},
    {{"--oak"}, V2_FLAG { o->oakOnly = true; return Took; }},
    {{"--cherry"}, V2_FLAG { o->cherryOnly = true; return Took; }},
    {{"--no-sl"}, V2_FLAG { o->streamline = 0; return Took; }},
    {{"--sl"}, V2_FLAG { o->streamline = 1; return Took; }},
    {{"--fullscreen"}, V2_FLAG { o->fullscreen = true; o->fullscreenGiven = true; return Took; }},
    {{"--windowed"}, V2_FLAG { o->fullscreen = false; o->fullscreenGiven = true; return Took; }},
    {{"--player"}, V2_FLAG { o->playerBuild = true; o->playerBuildGiven = true; return Took; }},
    {{"--dev"}, V2_FLAG { o->playerBuild = false; o->playerBuildGiven = true; return Took; }},
    {{"--build-mode"}, V2_FLAG { o->buildMode = true; return Took; }},
    {{"--desert"}, V2_FLAG { o->desertOnly = true; return Took; }},
    {{"--arctic"}, V2_FLAG { o->arcticOnly = true; return Took; }},
    {{"--no-arctic-dem"}, V2_FLAG { o->arcticDemPath.clear(); return Took; }},
    {{"--coords"}, V2_FLAG { o->coords = true; return Took; }},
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
    {{"--deathvalley", "--death-valley"}, V2_FLAG {
        o->demPath = asset("engine/assets/dem/deathvalley50.vbdem");
        o->coverPath = "";
        o->desertOnly = true;
        return Took;
    }},
    {{"--soil-test"}, V2_FLAG { o->soilTest = true; return Took; }},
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
    {{"--water-flags"}, V2_FLAG {
        if (!(i + 1 < argc)) return Pass;
        o->waterFlags = uint32_t(std::atoi(argv[++i]));
        return Took;
    }},
    {{"--help", "-h"}, V2_FLAG { usage(); return Stop; }},
    {{"--width"}, V2_FLAG { argInt(argc, argv, i, &o->r.width); return Took; }},
    {{"--height"}, V2_FLAG { argInt(argc, argv, i, &o->r.height); return Took; }},
    {{"--spp"}, V2_FLAG { argInt(argc, argv, i, &o->r.spp); return Took; }},
    {{"--walk"}, V2_FLAG { argFloat(argc, argv, i, &o->walk); return Took; }},
    {{"--spf"}, V2_FLAG { argInt(argc, argv, i, &o->samplesPerFrame); return Took; }},
    {{"--shadow-rays"}, V2_FLAG { argInt(argc, argv, i, &o->r.shadowRays); return Took; }},
    {{"--shadow-ray-depth"}, V2_FLAG { argInt(argc, argv, i, &o->r.shadowRayDepth); return Took; }},
    {{"--settle"}, V2_FLAG { o->constantGrain = false; return Took; }},
    {{"--background"}, V2_FLAG { o->background = true; return Took; }},
    {{"--warm-shaders"}, V2_FLAG { o->warmShaders = true; o->background = true; return Took; }},
    {{"--depth"}, V2_FLAG { argInt(argc, argv, i, &o->r.maxDepth); return Took; }},
    {{"--rr"}, V2_FLAG { argInt(argc, argv, i, &o->r.rrStart); return Took; }},
    {{"--clamp"}, V2_FLAG { argFloat(argc, argv, i, &o->r.clampIndirect); return Took; }},
    {{"--grass"}, V2_FLAG { argFloat(argc, argv, i, &o->grass); return Took; }},
    {{"--flowers"}, V2_FLAG { argFloat(argc, argv, i, &o->flowers); return Took; }},
    {{"--rocks"}, V2_FLAG { argFloat(argc, argv, i, &o->rocks); return Took; }},
    {{"--density"}, V2_FLAG { argFloat(argc, argv, i, &o->treeDensity); return Took; }},
    {{"--view"}, V2_FLAG { argInt(argc, argv, i, &o->view); return Took; }},
    {{"--grass-rows"}, V2_FLAG {
        argInt(argc, argv, i, &o->grassMin);
        argInt(argc, argv, i, &o->grassMax);
        return Took;
    }},
    {{"--pines"}, V2_FLAG { if (i + 1 < argc) o->pines = argv[++i]; return Took; }},
    {{"--decor"}, V2_FLAG { if (i + 1 < argc) o->decor = argv[++i]; return Took; }},
    {{"--font"}, V2_FLAG { if (i + 1 < argc) o->font = argv[++i]; return Took; }},
    {{"--sound"}, V2_FLAG { if (i + 1 < argc) o->sound = argv[++i]; return Took; }},
    {{"--ambience"}, V2_FLAG { argFloat(argc, argv, i, &o->ambience); return Took; }},
    {{"--no-sound"}, V2_FLAG { o->soundOn = false; return Took; }},
    {{"--no-wind"}, V2_FLAG { o->windOn = false; return Took; }},
    {{"--no-dynres"}, V2_FLAG { o->dynRes = false; return Took; }},   // dynamic resolution off -- platform/dynres.h
    {{"--dynres"}, V2_FLAG { o->dynRes = true; return Took; }},
    // THE HAND TOOLS: three flags that differ only in which string they land in.
    {{"--axe", "--pick", "--shovel"}, V2_FLAG {
        std::string *dst = (a == "--axe")    ? &o->axe
                           : (a == "--pick") ? &o->pick
                                             : &o->shovel;
        if (i + 1 < argc) *dst = argv[++i];
        return Took;
    }},
    {{"--tool"}, V2_FLAG { argInt(argc, argv, i, &o->tool); return Took; }},
    {{"--bow"}, V2_FLAG { if (i + 1 < argc) o->bow = argv[++i]; return Took; }},
    {{"--arrow"}, V2_FLAG { if (i + 1 < argc) o->arrow = argv[++i]; return Took; }},
    {{"--draw-hold"}, V2_FLAG { o->drawHold = true; return Took; }},
    {{"--shot-loose"}, V2_FLAG { argInt(argc, argv, i, &o->shotLoose); return Took; }},
    {{"--no-axe"}, V2_FLAG { o->axeOn = false; return Took; }},
    {{"--rod-kit"}, V2_FLAG { o->rodKit = 1; return Took; }},
    {{"--no-rod-kit"}, V2_FLAG { o->rodKit = 0; return Took; }},
    {{"--swing-log"}, V2_FLAG { o->swingLog = true; return Took; }},
    {{"--fell-test"}, V2_FLAG { o->fellTest = true; return Took; }},
    {{"--float-test"}, V2_FLAG { o->floatTest = true; return Took; }},
    {{"--dig-test"}, V2_FLAG { o->digTest = true; return Took; }},
    {{"--swing-hold"}, V2_FLAG { o->swingHold = true; return Took; }},
    {{"--time"}, V2_FLAG {
        float h = 7.0f;
        argFloat(argc, argv, i, &h);
        o->timeOfDay = (h / 24.0f) - floorf(h / 24.0f);
        return Took;
    }},
    {{"--cycle"}, V2_FLAG { argFloat(argc, argv, i, &o->cycleSpeed); return Took; }},
    {{"--sun-az"}, V2_FLAG { argFloat(argc, argv, i, &o->sunAz); return Took; }},
    {{"--sun-el"}, V2_FLAG { argFloat(argc, argv, i, &o->sunEl); return Took; }},
    {{"--turbidity"}, V2_FLAG { argFloat(argc, argv, i, &o->turbidity); return Took; }},
    {{"--cam-x"}, V2_FLAG { argFloat(argc, argv, i, &o->camX); o->camGiven = true; return Took; }},
    {{"--cam-z"}, V2_FLAG { argFloat(argc, argv, i, &o->camZ); o->camGiven = true; return Took; }},
    {{"--spawn"}, V2_FLAG { argUint(argc, argv, i, &o->spawnSeed); return Took; }},
    {{"--yaw"}, V2_FLAG { argFloat(argc, argv, i, &o->yaw); o->yawGiven = true; return Took; }},
    {{"--pitch"}, V2_FLAG { argFloat(argc, argv, i, &o->pitch); return Took; }},
    {{"--eye"}, V2_FLAG { argFloat(argc, argv, i, &o->eye); return Took; }},
    {{"--fov"}, V2_FLAG { argFloat(argc, argv, i, &o->fov); return Took; }},
    {{"--pinecones"}, V2_FLAG { argInt(argc, argv, i, &o->pineconesPerTree); return Took; }},
    {{"--collide-probe"}, V2_FLAG { o->collideProbe = true; return Took; }},
    {{"--aperture"}, V2_FLAG { argFloat(argc, argv, i, &o->aperture); return Took; }},
    {{"--focus"}, V2_FLAG { argFloat(argc, argv, i, &o->focus); return Took; }},
    {{"--exposure"}, V2_FLAG { argFloat(argc, argv, i, &o->r.exposure); return Took; }},
    {{"--shadow-lift"}, V2_FLAG { argFloat(argc, argv, i, &o->r.shadowLift); return Took; }},
    {{"--deep-lift"}, V2_FLAG { argFloat(argc, argv, i, &o->r.deepLift); return Took; }},
    {{"--deep-range"}, V2_FLAG { argFloat(argc, argv, i, &o->r.deepRange); return Took; }},
    {{"--fog"}, V2_FLAG { argFloat(argc, argv, i, &o->r.fogDensity); return Took; }},
    {{"--fog-aniso"}, V2_FLAG {
        argFloat(argc, argv, i, &o->fogAniso); o->fogAnisoGiven = true;
        return Took;
    }},
    {{"--fog-ambient"}, V2_FLAG {
        argFloat(argc, argv, i, &o->fogAmbient); o->fogAmbientGiven = true;
        return Took;
    }},
    {{"--fog-sky-under"}, V2_FLAG {
        argFloat(argc, argv, i, &o->fogSkyUnder); o->fogSkyUnderGiven = true;
        return Took;
    }},
    {{"--cloud-cut"}, V2_FLAG {
        argFloat(argc, argv, i, &o->cloudCut); o->cloudCutGiven = true;
        return Took;
    }},
    {{"--cloud-var"}, V2_FLAG {
        argFloat(argc, argv, i, &o->cloudVar); o->cloudVarGiven = true;
        return Took;
    }},
    {{"--cloud-sun"}, V2_FLAG {
        argFloat(argc, argv, i, &o->cloudSun); o->cloudSunGiven = true;
        return Took;
    }},
    {{"--atmosphere"}, V2_FLAG { o->atmosphere = true; return Took; }},
    {{"--no-atmosphere"}, V2_FLAG { o->atmosphere = false; return Took; }},
    {{"--night-floor"}, V2_FLAG {
        argFloat(argc, argv, i, &o->nightFloor);
        o->nightFloorGiven = true;
        return Took;
    }},
    // NO GIVEN-FLAG. It is a multiplier with a neutral value, so an unset
    // one is 1.0 and changes nothing -- there is no "unspecified" for it to
    // mean, which is the only thing a given-flag is ever for.
    {{"--night-brightness"}, V2_FLAG {
        argFloat(argc, argv, i, &o->nightBrightness);
        return Took;
    }},
    {{"--blue-noise"}, V2_FLAG { o->blueNoise = true; return Took; }},
    {{"--no-blue-noise"}, V2_FLAG { o->blueNoise = false; return Took; }},
    {{"--auto-exposure"}, V2_FLAG { o->autoExposure = true; return Took; }},
    {{"--no-auto-exposure"}, V2_FLAG { o->autoExposure = false; return Took; }},
    {{"--bloom"}, V2_FLAG { argFloat(argc, argv, i, &o->bloom); return Took; }},
    {{"--bloom-threshold"}, V2_FLAG {
        argFloat(argc, argv, i, &o->bloomThreshold);
        o->bloomThresholdGiven = true;
        return Took;
    }},
    {{"--exposure-key"}, V2_FLAG {
        argFloat(argc, argv, i, &o->expKey);
        o->expKeyGiven = true;
        return Took;
    }},
    {{"--exposure-min"}, V2_FLAG { argFloat(argc, argv, i, &o->expMin); o->expMinGiven = true; return Took; }},
    {{"--exposure-max"}, V2_FLAG { argFloat(argc, argv, i, &o->expMax); o->expMaxGiven = true; return Took; }},
    {{"--cloud-moon-key"}, V2_FLAG {
        argFloat(argc, argv, i, &o->cloudMoonKey); o->cloudMoonKeyGiven = true;
        return Took;
    }},
    {{"--moon"}, V2_FLAG {
        argFloat(argc, argv, i, &o->moonScale); o->moonScaleGiven = true;
        return Took;
    }},
    {{"--moon-key"}, V2_FLAG {
        argFloat(argc, argv, i, &o->moonKey); o->moonKeyGiven = true;
        return Took;
    }},
    {{"--moon-phase"}, V2_FLAG {
        argFloat(argc, argv, i, &o->moonPhase); o->moonPhaseGiven = true;
        return Took;
    }},
    {{"--demodulate"}, V2_FLAG { o->demodulate = true; return Took; }},
    {{"--check-demod"}, V2_FLAG { o->checkDemod = true; o->outGiven = true; return Took; }},
    {{"--no-dlss"}, V2_FLAG { o->dlss = false; return Took; }},
    {{"--fsr"}, V2_FLAG { o->fsr = 1; return Took; }},
    {{"--no-fsr"}, V2_FLAG { o->fsr = 0; return Took; }},
    {{"--fsr-fg"}, V2_FLAG { o->fsrFg = 1; return Took; }},
    {{"--no-fsr-fg"}, V2_FLAG { o->fsrFg = 0; return Took; }},
    {{"--gpu"}, V2_FLAG {
        if (i + 1 >= argc) { std::fprintf(stderr, "v2: --gpu needs amd, nvidia, intel or an index\n"); return Stop; }
        o->gpuPick = argv[++i];
        return Took;
    }},
    {{"--rr-preset"}, V2_FLAG { argInt(argc, argv, i, &o->rrPreset); return Took; }},
    {{"--dlss"}, V2_FLAG {
        if (i + 1 >= argc) { std::fprintf(stderr, "v2: --dlss needs a mode\n"); return Stop; }
        const std::string m = argv[++i];
        if (m == "ultra-performance") o->dlssQuality = DlssQuality::UltraPerformance;
        else if (m == "performance") o->dlssQuality = DlssQuality::Performance;
        else if (m == "balanced") o->dlssQuality = DlssQuality::Balanced;
        else if (m == "quality") o->dlssQuality = DlssQuality::Quality;
        else if (m == "dlaa") o->dlssQuality = DlssQuality::Dlaa;
        else {
            std::fprintf(stderr, "v2: unknown DLSS mode %s\n", m.c_str());
            return Stop;
        }
        o->dlssQualityGiven = true;
        return Took;
    }},
    {{"--shot"}, V2_FLAG { if (i + 1 < argc) o->shotPath = argv[++i]; return Took; }},
    {{"--shot-frame"}, V2_FLAG { argInt(argc, argv, i, &o->shotFrame); return Took; }},
    {{"--shot-walk"}, V2_FLAG { o->shotWalk = true; return Took; }},
    {{"--shot-ui"}, V2_FLAG { if (i + 1 < argc) o->shotUi = argv[++i]; return Took; }},
    {{"--menu"}, V2_FLAG { o->menuAtStart = true; return Took; }},
    {{"--ground-stats"}, V2_FLAG { o->groundStats = true; return Took; }},
    {{"--fly"}, V2_FLAG { o->startFly = true; return Took; }},
    {{"--birch"}, V2_FLAG { o->birch = true; return Took; }},
    {{"--pine"}, V2_FLAG { o->pineOnly = true; return Took; }},
    {{"--shot-dt"}, V2_FLAG { argFloat(argc, argv, i, &o->shotDt); return Took; }},
    {{"--stats"}, V2_FLAG { o->stats = true; return Took; }},
    {{"--clip-dem"}, V2_FLAG { if (i + 1 < argc) o->clipDem = argv[++i]; return Took; }},
    {{"--places"}, V2_FLAG { if (i + 1 < argc) o->places = argv[++i]; return Took; }},
    {{"--map-url"}, V2_FLAG { if (i + 1 < argc) o->mapUrl = argv[++i]; return Took; }},   // (world/mapstream.h: the map streamed)
    {{"--no-clip"}, V2_FLAG { o->clipOn = false; return Took; }},
    {{"--no-dome"}, V2_FLAG { o->domeRadius = 0.0f; return Took; }},
    {{"--dome-visible"}, V2_FLAG { o->domeVisible = true; return Took; }},
    {{"--granite"}, V2_FLAG { o->graniteSoil = true; return Took; }},
    // ...or --forest-spawn: a random spot deep in the wood round the lake, at launch and every respawn
    // (pickForestSpawn, user 2026-10-13; --shore-spawn is its old name, the lake's edge) -- one entry for all three
    {{"--random-spawn", "--forest-spawn", "--shore-spawn"}, V2_FLAG {
        o->randomSpawn = std::strcmp(argv[i], "--random-spawn") == 0;
        return Took;
    }},
    {{"--dome"}, V2_FLAG { argFloat(argc, argv, i, &o->domeRadius); return Took; }},
    {{"--profile"}, V2_FLAG { o->profile = true; return Took; }},
    {{"--hdr"}, V2_FLAG { o->writeHdr = true; return Took; }},
    {{"--vulkan"}, V2_FLAG { *vulkan = true; return Took; }},
    {{"--nrc"}, V2_FLAG { o->nrc = true; return Took; }},
    // The SDK's distance-quantised hash grid, in place of v2's exact voxel face
    // key. For A/B comparison of the two -- see shaders/Sharc.slang.
    {{"--sharc-hash-grid"}, V2_FLAG { o->sharcHashGrid = true; return Took; }},
    // Cache instrumentation, and the eviction window it exists to tune.
    {{"--sharc-stats"}, V2_FLAG { o->sharcStats = true; return Took; }},
    {{"--sharc-stale"}, V2_FLAG { argInt(argc, argv, i, &o->sharcStale); return Took; }},
    {{"--sharc-entries"}, V2_FLAG { argInt(argc, argv, i, &o->sharcEntries); return Took; }},
    // ReSTIR GI, and the world-space reservoirs inside it.
    {{"--restir"}, V2_FLAG { o->restir = true; return Took; }},
    {{"--no-restir-world"}, V2_FLAG { o->noRestirWorld = true; return Took; }},
    {{"--restir-world-m"}, V2_FLAG { argInt(argc, argv, i, &o->restirWorldM); return Took; }},
    // The neural cache: which encoding, and where its weights live.
    {{"--nrc-freq"}, V2_FLAG { o->nrcFreqEncoding = true; return Took; }},
    // Load weights and DO NOT keep learning. What makes "train once, ship the
    // weights" a measurable claim rather than an assertion.
    {{"--nrc-frozen"}, V2_FLAG { o->nrcFrozen = true; return Took; }},
    {{"--nrc-sdk"}, V2_FLAG { o->nrcSdk = true; return Took; }},
    {{"--nrc-sdk-radiance"}, V2_FLAG { argFloat(argc, argv, i, &o->nrcSdkRadiance); return Took; }},
    {{"--nrc-sdk-builtin"}, V2_FLAG { o->nrcSdkBuiltin = true; o->nrcSdk = true; return Took; }},
    {{"--nrc-sdk-debug"}, V2_FLAG {
        argInt(argc, argv, i, &o->nrcSdkDebug); o->nrcSdk = true; return Took;
    }},
    // The step size the cache learns at. Exposed because the default it
    // shipped with drives BOTH encodings into the weight clamp -- see the
    // note on learningRate in gpu/nrc.h.
    {{"--nrc-lr"}, V2_FLAG { argFloat(argc, argv, i, &o->nrcLr); return Took; }},
    {{"--nrc-load"}, V2_FLAG { if (i + 1 < argc) o->nrcLoad = argv[++i]; return Took; }},
    {{"--nrc-save"}, V2_FLAG { if (i + 1 < argc) o->nrcSave = argv[++i]; return Took; }},
    {{"--butterflies"}, V2_FLAG { argInt(argc, argv, i, &o->butterflies); return Took; }},
    {{"--butterfly-dir"}, V2_FLAG { if (i + 1 < argc) o->butterflyDir = argv[++i]; return Took; }},
    {{"--sound-dir"}, V2_FLAG { if (i + 1 < argc) o->soundDir = argv[++i]; return Took; }},
    {{"--sfx"}, V2_FLAG { argFloat(argc, argv, i, &o->sfx); return Took; }},
    {{"--footsteps"}, V2_FLAG { argFloat(argc, argv, i, &o->footsteps); return Took; }},
    // Three numbers, in whole voxels -- see ArrowOffset in render/bow.h.
    {{"--arrow-pos"}, V2_FLAG {
        argInt(argc, argv, i, &o->arrowNudge.across);
        argInt(argc, argv, i, &o->arrowNudge.along);
        argInt(argc, argv, i, &o->arrowNudge.up);
        return Took;
    }},
    {{"--drop-frame"}, V2_FLAG { argInt(argc, argv, i, &o->dropFrame); return Took; }},
    {{"--spark-frame"}, V2_FLAG { argInt(argc, argv, i, &o->sparkFrame); return Took; }},
    {{"--ach-frame"}, V2_FLAG { argInt(argc, argv, i, &o->achFrame); return Took; }},
    {{"--snow"}, V2_FLAG { o->snow = true; return Took; }},
    {{"--fire-frame"}, V2_FLAG { argInt(argc, argv, i, &o->fireFrame); return Took; }},
    {{"--reload-frame"}, V2_FLAG { argInt(argc, argv, i, &o->reloadFrame); return Took; }},
    {{"--scroll"}, V2_FLAG { argInt(argc, argv, i, &o->scroll); return Took; }},
    {{"--rifle-reload"}, V2_FLAG { if (i + 1 < argc) o->rifleReload = argv[++i]; return Took; }},
    {{"--hurt-frame"}, V2_FLAG { argInt(argc, argv, i, &o->hurtFrame); return Took; }},
    {{"--die-frame"}, V2_FLAG { argInt(argc, argv, i, &o->dieFrame); return Took; }},
    {{"--hurt-dim"}, V2_FLAG { o->hurtDim = true; return Took; }},
    {{"--spark-only"}, V2_FLAG { o->sparkOnly = true; return Took; }},
    {{"--tear-only"}, V2_FLAG { o->tearOnly = true; return Took; }},
    {{"--smoke-ior"}, V2_FLAG { argFloat(argc, argv, i, &o->smokeIor); return Took; }},
    {{"--spark-emit"}, V2_FLAG {
        argFloat(argc, argv, i, &o->sparkR);
        argFloat(argc, argv, i, &o->sparkG);
        argFloat(argc, argv, i, &o->sparkB);
        return Took;
    }},
    {{"--stage"}, V2_FLAG { o->stageAtStart = true; return Took; }},
    // --deck-1cm <dir>: the deck with REAL TREES AT 1 CM on it (1cm.bat; tools/tree1cm.py's <dir>/<tree>/tree.txt +
    // blocks) instead of the world's tree models -- and straight onto it, as --stage
    {{"--deck-1cm"}, V2_FLAG {
        if (i + 1 < argc) o->deck1cm = argv[++i];
        o->stageAtStart = true;
        return Took;
    }},
    // --deck-vr: the deck with the VR HEADSET floating over it (vr.bat; ui/vrheadset.h) -- the first smooth, not-voxel
    // mesh in the engine -- and cinema mode following it, as --stage opens the deck
    {{"--deck-vr"}, V2_FLAG {
        o->deckVr = true;
        o->stageAtStart = true;
        return Took;
    }},
    // --deck-vr-trees: the showcase's room -- its cove, sky, sunlight, camera and keys -- with the ASSET EDITOR'S TREES in
    // it and nothing of the headset's (asseteditor.bat, user 2026-11-06: "load the trees in this but use the vr headsets
    // envionment instead of its own ... remove the vr headset and everything in it")
    {{"--deck-vr-trees"}, V2_FLAG {
        o->deckVr = true;
        o->deckVrTrees = true;
        o->stageAtStart = true;
        return Took;
    }},
    // --deck-cow: that room with THE COW in it and nothing else -- see Options::deckCow
    {{"--deck-cow"}, V2_FLAG {
        o->deckVr = true;
        o->deckVrTrees = true;
        o->deckCow = true;
        o->stageAtStart = true;
        return Took;
    }},
    // --deck-apple: that room with THE APPLE'S END CARD in it (apple.bat) -- see Options::deckApple
    {{"--deck-apple"}, V2_FLAG {
        o->deckVr = true;
        o->deckVrTrees = true;
        o->deckApple = true;
        o->stageAtStart = true;
        return Took;
    }},
    // --level: arrive in the building rather than the wood. See --stage, and
    // Options::levelAtStart for why a key alone is not enough.
    {{"--level"}, V2_FLAG { o->levelAtStart = true; return Took; }},
    {{"--fps-kit"}, V2_FLAG { o->fpsKit = true; return Took; }},
    {{"--level-no-guns"}, V2_FLAG { o->levelNoGuns = true; return Took; }},
    {{"--bot-fight"}, V2_FLAG { o->botFight = true; return Took; }},
    {{"--zombie"}, V2_FLAG { o->zombie = true; return Took; }},
    {{"--tdm"}, V2_FLAG { o->tdm = true; return Took; }},
    {{"--spawn-plane"}, V2_FLAG { o->spawnPlane = true; return Took; }},
    {{"--start-kit"}, V2_FLAG { o->startKit = true; return Took; }},
    {{"--kit"}, V2_FLAG {   // (--start-kit with its own tools by name -- Options::kitNames)
        if (i + 1 < argc) o->kitNames = argv[++i], o->startKit = true;
        return Took;
    }},
    {{"--player-saves"}, V2_FLAG { o->playerSaves = true; return Took; }},
    {{"--forest-sound"}, V2_FLAG { o->levelForestSound = true; return Took; }},
    // --level-map <name>: arrive in one named map of the arcade -- what
    // `/locate <name>` does from the console, for a headless shot of it.
    {{"--level-map"}, V2_FLAG { if (i + 1 < argc) o->levelMapAtStart = argv[++i]; return Took; }},
    // --gizmo move | rot: open the deck with the subject already selected and
    // that handle up. See Options::gizmoAtStart for why it is a flag.
    {{"--gizmo"}, V2_FLAG {
        o->stageAtStart = true;
        o->gizmoAtStart = 1;
        if (i + 1 < argc && argv[i + 1][0] != '-') {
            const std::string g = argv[++i];
            o->gizmoAtStart = (g == "rot" || g == "rotate" || g == "ring") ? 2 : 1;
        }
        return Took;
    }},
    // A gain over the stride and breath in render/helditem.h -- see kHandSway.
    {{"--hand-sway"}, V2_FLAG { argFloat(argc, argv, i, &o->handSway); return Took; }},
    {{"--bird-dir"}, V2_FLAG { if (i + 1 < argc) o->birdDir = argv[++i]; return Took; }},
    {{"--dem"}, V2_FLAG {
        if (i + 1 < argc) o->demPath = argv[++i]; o->measuredWorld = true; return Took;
    }},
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
    {{"--acadia"}, V2_FLAG {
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
        return Took;
    }},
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
    {{"--tahoe"}, V2_FLAG {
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
        return Took;
    }},
    {{"--rocky"}, V2_FLAG {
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
        return Took;
    }},
    {{"--lauterbrunnen"}, V2_FLAG {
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
        return Took;
    }},
    {{"--ouachita"}, V2_FLAG {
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
        return Took;
    }},
    // The two ways back to the old world, kept deliberately.
    {{"--no-dem"}, V2_FLAG { o->demPath.clear(); return Took; }},
    // A NO-OP NOW, AND KEPT SO EVERY SCRIPT AND NOTE THAT USES IT STILL RUNS.
    // The three bands are the default again -- see Options::pineOnly and the
    // 2026-09-18 "fix the birch forest. its not in the world".
    {{"--all-woods"}, V2_FLAG { o->pineOnly = false; return Took; }},
    {{"--dem-base"}, V2_FLAG { argFloat(argc, argv, i, &o->demBaseM); return Took; }},
    {{"--dem-scale"}, V2_FLAG { argFloat(argc, argv, i, &o->demScale); return Took; }},
    {{"--dem-exag"}, V2_FLAG { argFloat(argc, argv, i, &o->demExag); return Took; }},
    {{"--dem-detail"}, V2_FLAG { argFloat(argc, argv, i, &o->demDetail); return Took; }},
    {{"--dem-rough"}, V2_FLAG { argFloat(argc, argv, i, &o->demRough); return Took; }},
    {{"--oak-density"}, V2_FLAG { argFloat(argc, argv, i, &o->oakDensity); return Took; }},
    {{"--inset"}, V2_FLAG {
        if (!(i + 1 < argc)) return Pass;
        o->insetPath = argv[++i]; return Took;
    }},
    {{"--inset-at"}, V2_FLAG {
        if (!(i + 2 < argc)) return Pass;
        argFloat(argc, argv, i, &o->insetX);
        argFloat(argc, argv, i, &o->insetZ);
        return Took;
    }},
    {{"--spawn-pick"}, V2_FLAG { o->spawnPick = true; return Took; }},
    {{"--waves"}, V2_FLAG { argFloat(argc, argv, i, &o->waves); return Took; }},
    {{"--stem-div"}, V2_FLAG { argFloat(argc, argv, i, &o->stemDiv); return Took; }},
    // The two places worth standing in this window, by name rather than by
    // coordinate. Both are REAL metres from the window centre.
    // Places worth standing, by name. REAL metres from the window centre of
    // whichever .vbdem is loaded -- so --lake/--peak only mean anything with
    // the Front Range window (--dem .../front60.vbdem).
    {{"--lake"}, V2_FLAG {
        o->camX = -10717.0f; o->camZ = -19649.0f; o->camPlace = true;
        return Took; 
    }},
    {{"--peak"}, V2_FLAG {
        o->camX = 10316.0f; o->camZ = 18445.0f; o->camPlace = true;
        return Took; 
    }},
    {{"--front"}, V2_FLAG {
        o->demPath = asset("engine/assets/dem/front60.vbdem");
        o->coverPath = asset("engine/assets/dem/front60.vbcov");
        o->camX = -10717.0f; o->camZ = -19649.0f; o->camPlace = true;
        return Took; 
    }},
    {{"--cover"}, V2_FLAG { if (i + 1 < argc) o->coverPath = argv[++i]; return Took; }},
    {{"--no-cover"}, V2_FLAG { o->coverPath.clear(); return Took; }},
    // The imagery for the WATER only -- its lakes and its coast, none of its
    // opinions about trees or bare ground. See VoxelTerrain::coverGround.
    {{"--cover-water"}, V2_FLAG { o->coverGround = false; return Took; }},
    // ...and back again, so --acadia --cover-ground is the island WITH the
    // classifier's opinion of the ground -- which is worth being able to ask
    // for, if only to look at what it got wrong.
    {{"--cover-ground"}, V2_FLAG { o->coverGround = true; return Took; }},
    // Sky-dome next event estimation, and the irradiance cache. Both are on
    // by default; these turn them off or retune them without a rebuild,
    // which is also how a "did this change the picture" comparison is made.
    {{"--sky-rays"}, V2_FLAG { argInt(argc, argv, i, &o->r.skyRays); return Took; }},
    {{"--sky-ray-depth"}, V2_FLAG { argInt(argc, argv, i, &o->r.skyRayDepth); return Took; }},
    {{"--no-sky-nee"}, V2_FLAG { o->r.skyRays = 0; return Took; }},
    // 0 none, 1 DDGI probes, 2 SHaRC.
    {{"--gi"}, V2_FLAG { argInt(argc, argv, i, &o->r.giMode); return Took; }},
    {{"--no-gi"}, V2_FLAG { o->r.giMode = 0; return Took; }},
    {{"--gi-depth"}, V2_FLAG { argInt(argc, argv, i, &o->r.giDepth); return Took; }},
    {{"--gi-strength"}, V2_FLAG { argFloat(argc, argv, i, &o->r.giStrength); return Took; }},
    {{"--cluster-test"}, V2_FLAG { o->clusterTest = true; return Took; }},
    // Debug switches: the two halves of the reuse, separately, so a bias can
    // be attributed to one of them instead of guessed at.
    {{"--fg"}, V2_FLAG {
        if (i + 1 < argc) {
            const std::string m = argv[++i];
            o->frameGen = (m == "2x")   ? FrameGen::On2x
                          : (m == "3x") ? FrameGen::On3x
                          : (m == "4x") ? FrameGen::On4x
                          : (m == "5x") ? FrameGen::On5x
                          : (m == "6x") ? FrameGen::On6x
                                        : FrameGen::Off;
            o->frameGenGiven = true;
        }
        return Took;
    }},
    {{"--fps-cap"}, V2_FLAG {   // frames SHOWN a second, 0 = off -- see Options::fpsCap
        if (i + 1 < argc) o->fpsCap = std::max(0, std::atoi(argv[++i]));
        return Took;
    }},
    {{"--debug"}, V2_FLAG { *debugLayer = true; return Took; }},
    {{"--seed"}, V2_FLAG {
        int s = 0; argInt(argc, argv, i, &s); o->r.seed = uint32_t(s);
        return Took;
    }},
    {{"--scale"}, V2_FLAG { argFloat(argc, argv, i, &o->scale); return Took; }},
    {{"--flare"}, V2_FLAG {
        argFloat(argc, argv, i, &o->flare); o->flareGiven = true;
        return Took;
    }},
    {{"--rec"}, V2_FLAG { argFloat(argc, argv, i, &o->recSeconds); return Took; }},
    {{"--rec-after"}, V2_FLAG { argFloat(argc, argv, i, &o->recAfter); return Took; }},
    {{"--cam-path"}, V2_FLAG { if (i + 1 < argc) o->camPath = argv[++i]; return Took; }},
    {{"--smooth-water"}, V2_FLAG { o->smoothWater = true; return Took; }},
    {{"--v16-water"}, V2_FLAG { o->smoothWater = false; return Took; }},
    {{"--water"}, V2_FLAG {
        if (i + 1 >= argc) return Took;
        const std::string w = argv[++i];
        o->waterMode = (w == "waveworks" || w == "ww" || w == "nvidia") ? 2 : (w == "smooth" || w == "fft") ? 1 : (w == "v16" || w == "old") ? 0 : -1;
        return Took;
    }},
    {{"--rec-fps"}, V2_FLAG { argInt(argc, argv, i, &o->recFps); return Took; }},
    {{"--rec-width"}, V2_FLAG { argInt(argc, argv, i, &o->recMaxWidth); return Took; }},
    {{"--speed"}, V2_FLAG { argFloat(argc, argv, i, &o->speed); return Took; }},
    {{"--sensitivity"}, V2_FLAG { argFloat(argc, argv, i, &o->sensitivity); return Took; }},
    {{"--out", "--render"}, V2_FLAG {
        if (i + 1 < argc) { o->out = argv[++i]; o->outGiven = true; }
        return Took;
    }},
};

#undef V2_FLAG

}  // namespace

void listFlags() {
    std::printf("\nevery flag:\n ");
    int col = 1;
    for (const Flag &f : kFlags)
        for (const char *n : f.names) {
            if (!n) continue;
            const int w = int(std::strlen(n)) + 1;
            if (col + w > 79) { std::printf("\n "); col = 1; }
            std::printf(" %s", n);
            col += w;
        }
    std::printf("\n");
}

bool parseArgs(int argc, char **argv, Options *o, bool *vulkan, bool *debugLayer) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        Act act = Pass;
        for (const Flag &f : kFlags) {
            bool named = false;
            for (const char *n : f.names)
                if (n && a == n) named = true;
            if (!named) continue;
            act = f.take(a, argc, argv, i, o, vulkan, debugLayer);
            if (act != Pass) break;
        }
        if (act == Stop) return false;
        if (act == Pass) {
            std::fprintf(stderr, "v2: unknown option %s\n", a.c_str());
            usage();
            return false;
        }
    }
    return true;
}

// THE SETTINGS FILE AS THIS RUN LAST SAW IT -- read at launch, then every write (user 2026-12-08: "the footsteps slider
// keeps resetting, prevent settings from resetting" / "it should remember the players settings"). Two launchers open at
// once (earth.bat and physics.bat, say) each wrote EVERY row on the way out, so the one closed last put back its launch-
// time copy of a slider moved in the other. ForestApp::saveSettings now compares against this: a row this run never
// changed takes the file's current value. (A plain array: constant-initialised, so blink can add it to a running game)
static char gSettingsSeen[16384];
const char *settingsSeen() { return gSettingsSeen; }
void settingsSeenSet(const std::string &text) {
    const size_t n = std::min(text.size(), sizeof gSettingsSeen - 1);
    std::memcpy(gSettingsSeen, text.data(), n);
    gSettingsSeen[n] = 0;
}

std::string settingsFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return std::string();
    return std::string(base) + "\\voxelbit-settings.txt";
}

void loadSettings(int argc, char **argv, Options *o) {
    // ...except --warm-shaders, which runs hidden precisely to compile what the SAVED
    // settings compile (see Options::warmShaders)
    bool warm = false, automated = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--warm-shaders") warm = true;
        if (a == "--background" || a == "--out" || a == "--render") automated = true;
        // (THE VR SHOWCASE neither: its --fov 30 was saved over the player's own on the way out -- 2026-11-06)
        // (...NOR APPLE.BAT'S END CARD -- 2026-11-21, the user: "why was my fov at 30?": --deck-apple was missing here, so
        //  apple.bat's --fov 30 went into the player's own settings on its way out and earth.bat came up at 30)
        if (a == "--deck-vr" || a == "--deck-vr-trees" || a == "--deck-apple") automated = true;
    }
    // (V2_LOAD_SETTINGS=1: a headless BENCH run takes the player's own settings -- world layers, wind, life, DLSS mode --
    //  so it measures the game as it is played; 2026-10-14 optimisation pass)
    if (automated && !warm && !std::getenv("V2_LOAD_SETTINGS")) {
        o->settingsSkipped = true;   // ...and so not saved either -- see Options::settingsSkipped
        return;
    }
    const std::string path = settingsFile();
    if (path.empty()) return;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    {   // (kept as read -- see gSettingsSeen)
        std::string all;
        char buf[4096];
        for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0;) all.append(buf, got);
        settingsSeenSet(all);
        std::rewind(f);
    }
    // ONE "key value" PER LINE, and an unknown key is skipped rather than
    // refused -- a row added or removed later must not throw the rest away.
    char key[64];
    char val[64];
    int n = 0;
    while (std::fscanf(f, " %63s %63s", key, val) == 2) {
        const std::string k = key;
        const float v = float(std::atof(val));
        ++n;
        if (k == "sensitivity") o->sensitivity = v;
        else if (k == "fov") o->fov = v;
        else if (k == "fullscreen") { o->fullscreen = v != 0.0f; o->fullscreenGiven = true; }
        else if (k == "compass") o->compass = v != 0.0f;
        else if (k == "crosshair") o->crosshair = v != 0.0f;
        else if (k == "fps") o->showFps = v != 0.0f;
        else if (k == "extrainfo") o->extraInfo = v != 0.0f;
        else if (k == "coords") o->coords = v != 0.0f;
        // (a saved "dlss" or "fg" is ignored since 2026-10-07: both rows left the
        // menu, so Performance and frame generation on -- 4x where the card can,
        // see app_load -- are every launch's; --dlss / --fg still choose)
        // THE FRAME CAP IS NO LONGER SAVED OR READ: it left [Y] (user 2026-10-13: "remove frame cap from y") -- an old
        // file's line is ignored, so a cap set before cannot stick with no row left to undo it; --fps-cap N still sets one
        else if (k == "fpscap") {}
        // THE WIND box under [L]'s water panel (2026-10-11)
        else if (k == "wind") o->swayOn = v != 0.0f;
        else if (k == "life") o->lifeOn = v != 0.0f;
        else if (k == "blocky_clouds") {}   // (an old line, ignored: every launch starts on the blocky clouds -- 2026-12-07; the Cumulus 12-06)
        else if (k == "world_trees") o->showTrees = v != 0.0f;     // [L]'s WORLD box (2026-10-11)
        else if (k == "world_shrubs") o->showShrubs = v != 0.0f;
        else if (k == "world_boulders") o->showBoulders = v != 0.0f;
        else if (k == "world_flowers") o->showFlowers = v != 0.0f;
        else if (k == "world_grass") o->showGrass = v != 0.0f;
        else if (k == "world_water") o->showWater = v != 0.0f;
        else if (k == "new_water") o->newWater = o->newWaterFile = v != 0.0f;   // [L] -> water: the new water (Options)
        else if (k == "world_fungi") o->showMushrooms = v != 0.0f;   // (not world_mushrooms -- see Options::showMushrooms)
        else if (k == "long_shadows") o->longShadows = v != 0.0f;     // [L]'s SHADOWS box (2026-11-22)
        else if (k == "long_shadow_x") o->longShadowX = std::clamp(v, 1.0f, 6.0f);
        else if (k == "grass_shadow_m") o->grassShadeM = std::clamp(v, 0.3f, 3.2f);
        else if (k == "grass_shadow_rings") o->grassShadeRings = std::clamp(int(v + 0.5f), 1, 3);
        else if (k == "tree_distance") o->treeDist = std::clamp(int(v + 0.5f), 0, 3);   // [L] -> world (2026-11-22)
        else if (k == "sun_size") o->sunSizeDeg = std::clamp(v, 0.265f, 1.5f);
        else if (k == "lamp_shadows") o->lampShadows = v != 0.0f;
        else if (k == "far_tree_shadows") o->farTreeShadows = v != 0.0f;
        else if (k == "body_shadow") o->bodyShadow = v != 0.0f;
        else if (k == "slope_smooth") o->slopeSmooth = v != 0.0f;
        else if (k == "shadow_rays") o->r.shadowRays = std::clamp(int(v + 0.5f), 1, 4);
        else if (k == "sky_rays") o->r.skyRays = std::clamp(int(v + 0.5f), 0, 2);
        // THE DLSS MODE, on [Y] beside the cap since 2026-10-08 -- a NEW key, so an old
        // saved "dlss" from before 10-07 still means nothing; --dlss at launch still wins.
        // "dlss_mode" since 2026-10-11, written ONLY once the player has picked one: the
        // default is per card now (see Options::dlssQualityGiven), and every "dlssmode"
        // on disk was written unconditionally -- the old default, not a choice -- so it
        // would have pinned an RTX 50 to Ultra Performance forever. It is ignored.
        else if (k == "dlss_mode") {
            o->dlssQuality = DlssQuality(std::clamp(int(v), int(DlssQuality::UltraPerformance), int(DlssQuality::Dlaa)));
            o->dlssQualityGiven = o->dlssQualityPicked = true;
        }
        // THE FRAME GENERATION picked on [Y] (2026-10-20) -- written only once picked, as "dlss_mode" is
        else if (k == "frame_gen") {
            o->frameGen = FrameGen(std::clamp(int(v), int(FrameGen::Off), int(FrameGen::On6x)));   // (6x listed since 11-19 -- was clamped to 5x)
            o->frameGenGiven = o->frameGenPicked = true;
        }
        // THE LATE WARP IS GONE (user 2026-10-31: "just remove frame warp from the game. maybe this is something that
        // will be more reliable on a 5080 card" -- artifacts under frame generation): an old file's line is ignored
        else if (k == "late_warp") {}
        else if (k == "volume") o->volume = v;
        else if (k == "ambience") o->ambience = v;
        else if (k == "sfx") o->sfx = v;
        else if (k == "footsteps") o->footsteps = v;
        // THE PLAYER'S KEYS (2026-10-07) -- "bind_<name> <key>", see keybinds.h
        else if (k.rfind("bind_", 0) == 0) {
            bool known = false;
            for (int a = 0; a < kBindActs; ++a)
                if (k.compare(5, std::string::npos, bindSaveName(a)) == 0) {
                    o->binds[a] = uint32_t(int(v));
                    known = true;
                }
            if (!known) --n;
        }
        else --n;
    }
    std::fclose(f);
    if (n > 0) std::printf("v2: %d saved settings from %s\n", n, path.c_str());
}

}  // namespace v2
