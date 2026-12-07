// ---------------------------------------------------------------------------
// tracer.h -- the film, and the dispatches that fill it.
//
// The whole renderer is two compute passes. One traces a sample per pixel; one
// tone maps what comes out. There is no pipeline to link, no binding table to
// publish, no miss shader, and no third artefact on disk that has to be kept in
// step with the exe -- which under OptiX was a real failure mode, because host
// and device shared a struct and a stale pair disagreed about where every field
// of it lived.
//
// BETWEEN THOSE TWO THERE ARE NOW TWO WAYS TO GET FROM ONE SAMPLE TO A PICTURE,
// and they are genuinely different renderers wearing the same tracer:
//
//   ACCUMULATE  the film sums samples for as long as the camera holds still.
//               Unbiased, converges to the right answer, and needs nothing but
//               a buffer -- but a MOVING camera throws it away every frame, so
//               walking is a one-sample image, and one sample of a path tracer
//               is mostly noise. Every engine in this lineage has looked like
//               that while you walked.
//
//   RECONSTRUCT hand DLSS Ray Reconstruction the one-sample image plus the
//               albedo, normal, roughness, depth and motion that produced it,
//               and let it carry the history instead. It is not filtering the
//               noise away -- it is reconstructing the lighting from a guide to
//               what the surface underneath actually is, which is the one thing
//               that lets a voxel canopy keep its needles.
//
// The accumulation stays, and not only as a fallback: an offline render is
// still the honest estimator, and --out uses it. Ray Reconstruction is temporal
// and there is nothing temporal about one frame.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"
#include "Core/Pass/ComputePass.h"
#include "Core/Program/Program.h"         // (SER: the camera pass as a ray-generation program -- serProg_)
#include "Core/Program/ProgramVars.h"
#include "Core/Program/RtBindingTable.h"
#include "Utils/Image/Bitmap.h"
#include "Utils/Timing/Profiler.h"   // FALCOR_PROFILE -- see renderSample's scopes

#include <thread>
#include <functional>
#include <cstdio>
#include <string>
#include <vector>

#include "../../shaders/Shared.slang"
#include "core/bluenoise.h"
#include "core/vecmath.h"
#include "render/ddgi.h"
#include "render/sharc.h"
#include "render/dlss.h"
#include "render/fsr.h"
#include "render/nrc.h"
#include "render/restir.h"
#include "render/skystars.h"
#include "render/nrcsdk.h"
#include "render/atmosphere.h"
#include "render/post.h"
#include "render/volfog.h"
#include "render/clouds.h"
#include "render/waterwaves.h"
#include "render/watersim.h"
#include "render/oceanfft.h"
#include "render/ripplesim.h"
#include "render/watergrid.h"
#include "world/world.h"
#include "core/assetroot.h"

namespace v2 {

using Falcor::ComputePass;
using Falcor::ResourceFormat;
using Falcor::Texture;

struct RenderSettings {
    int width = 1280;
    int height = 720;
    int spp = 64;      // offline only; the viewer accumulates one at a time
    int maxDepth = 10;
    int rrStart = 1;   // see the note on Russian roulette in Trace.cs.slang
    float exposure = 1.0f;
    // The tone curve's toe. Narkowicz's published constant is 0.03, which cuts
    // a shadow to a fifth before the display transfer runs; see acesFilmic in
    // Tonemap.cs.slang for why a conifer wood cannot afford that.
    float shadowLift = 0.10f;
    // The deep-shadow lift, which is a different thing from the toe above: it
    // reaches zero at deepRange and leaves everything above it alone.
    //
    // OFF BY DEFAULT. It does exactly what it claims to the numbers -- the dark
    // quarter rises 81% and nothing above 96/255 moves -- and it still looked
    // wrong, because a canopy underside reading as near-black is not a fault in
    // the picture. It is a conifer wood at midday: foliage albedo 0.19, and an
    // underside sees almost no sky. Lifting it flattens the one thing that makes
    // the wood read as deep. The slider stays for anyone who wants it.
    float deepLift = 0.0f;
    float deepRange = 0.30f;
    float clampIndirect = 24.0f;  // firefly ceiling on non-primary contributions
    // 0.00164 per metre at y = 0. Set by eye against the slider rather than
    // derived from anything: it is the haze the wood is meant to have, and the
    // number only means what it does because the slider now resolves it -- at
    // the old 0..0.10 range this and the previous 0.0022 were the same pixel.
    float fogDensity = 0.00100f;  // user 2026-09-07; was 0.00164
    // -- HOW BRIGHT THE AIR ROUND A SPARK OR A LAMP IS --------------------
    //
    // (user 2026-09-17: "can you give me a slider to adjust the intensity of
    //  the voluemtric light coming from the spark voxel? put it on the y
    //  settings toggle.")
    //
    // It was kFogPointGain, a constant in Trace.cs.slang, and the note over it
    // said a fifth float would cost a whole new 16-byte row in V6Params to
    // hold a number nothing outside that file reads. Something outside it
    // reads it now, so the row is worth paying for.
    //
    // 1.0 is "the same irradiance the surface term sees", which is where it
    // shipped. This scales BOTH halves of pointLightGlow -- the embers and the
    // pendants -- because they are one light list and one integral; a slider
    // that moved only the sparks would need a second one.
    // 0.25 (user 2026-09-17: "turn the default spark / lamp glow to 0.25x",
    // after 0.50, after the 1.0 it shipped at). 1.0 was "the same irradiance
    // the surface term sees" and read as too much haze; a quarter of that is
    // the value now asked for, in the units the [Y] slider is labelled in.
    // That slider still spans 0 to 4, so this is the DEFAULT rather than a
    // ceiling -- anybody who wants the old look can drag it back.
    float sparkGlow = 0.25f;
    float fogHeight = 30.0f;      // e-folding height of the haze, metres
    // THE DISTANCE HAZE -- see V6Params::aerialSigma. 1.0e-4 per metre is a
    // clear mountain day: 96% of a surface's light survives 400 m, 93% 768 m.
    // (1.5e-4 first; eased 2026-09-27 -- "the far bands render differently".)
    float aerialSigma = 1.0e-4f;
    // Where the drawn world ends, metres -- app_load sets it from the rings.
    float farEdge = 0.0f;
    // The cypress swamp's seam, world x -- see V6Params::swampWaterX.
    float swampWaterX = -1.0e30f;
    // The island's seam, world x -- see V6Params::tropicsWaterX (east of it, the Gulf).
    float tropicsWaterX = 1.0e30f;
    uint32_t seed = 20260904u;
    // 0 = accumulate without limit. Set while the day/night clock is running,
    // so the film tracks the moving sun instead of being reset by it.
    uint32_t maxAccum = 0u;

    // Sun samples per vertex, and how many bounces get more than one. Costs a
    // shadow ray each rather than a whole extra sample, so it buys down the
    // direct-lighting noise far more cheaply than raising samples per frame.
    int shadowRays = 1;
    int shadowRayDepth = 1;

    // Sky-dome samples per vertex, and how many bounces get more than one.
    //
    // ON BY DEFAULT, because under a canopy the dome is the only light there
    // is and leaving it to be found by chance is what made the shadows read as
    // black -- see the long note on sampleSkySplit in Trace.cs.slang. 0 turns
    // it off and restores the previous estimator exactly.
    int skyRays = 0;   // OFF in the Kebler prototype (2026-10-10): ~3.5 ms of the gate in forest; --sky-rays 1 brings it back
    int skyRayDepth = 1;

    // -- the irradiance cache ------------------------------------------------
    //
    // 0 none, 1 DDGI probes, 2 SHaRC. app.h drops 1 to SHaRC where RTXGI
    // cannot go -- Vulkan, or a build without the SDK -- and to none if
    // neither came up.
    //
    // OFF BY DEFAULT, AND THAT IS A MEASUREMENT RATHER THAN AN OPINION.
    //
    // This defaulted to 1 for a long time, which sounds like DDGI but has not
    // been DDGI in any build without the RTXGI SDK: the fall-through in app.h
    // turns 1 into 2, so what actually ran was SHaRC. A/B on a pinned spawn,
    // and the renderer is deterministic so the control really is zero:
    //
    //   gi 0 against gi 0     0.0000/255 mean,    0 px differ, trace 3.36 ms
    //   gi 0 against SHaRC    0.0450/255 mean, 1073 px differ, trace 3.61 ms
    //
    // A quarter of a millisecond, 7.4% of the trace, to move a fifth of one
    // percent of the pixels by a level of 255. Nobody was ever going to see
    // that, and everybody was paying for it every frame.
    //
    // THE DDGI CASE BELOW IS NOT WHAT WAS MEASURED and still stands: where
    // RTXGI does build, probes at giDepth 2 land within 2% of a 32-bounce
    // reference and are worth having. --gi 1 asks for them.
    int giMode = 0;
    // TWO, AND THE NUMBER WAS MEASURED RATHER THAN CHOSEN.
    //
    // Against a 32-bounce, late-roulette reference of the same frame, the
    // darkest quarter of the image comes out:
    //
    //   path tracer alone (depth 6, rr 1)   -12.4 %   too dark, as reported
    //   + sky NEE                            -4.6 %
    //   + DDGI at giDepth 1                 +22.5 %   over-bright
    //   + DDGI at giDepth 2                  +2.2 %
    //
    // At 1 the cache replaces the FIRST bounce, and a six-metre probe grid is
    // too coarse to stand in for light that close to the camera -- it fills the
    // shadows past where they should stop. At 2 the path resolves two bounces
    // honestly and the cache only carries the tail, which is the part that was
    // being thrown away by roulette in the first place.
    int giDepth = 2;
    float giStrength = 1.0f;

    // How many samples the caller will put into the film for this frame. Only
    // the shader cares, and only to decide whether there IS a film -- see
    // keepFilm in Shared.slang.
    int samplesPerFrame = 1;
};

struct ClipGround;   // world/clipground.h

class Tracer {
  public:
    // THE GROUND (world/clipground.h): the clipmap of column grids the trace
    // walks directly, or null for none. Owned by the app; bound into every
    // program built from Trace.cs.slang (bindTrace).
    const ClipGround *ground = nullptr;
    // THE GROUND MESH's vertices (world/groundmesh.h), or null: with it, bounces and
    // the sun past its first metres trace triangles instead of the columns
    Falcor::ref<Falcor::Buffer> groundMeshVerts;
    // THE FAR FOREST: (the trees' drawn radius m, eye local x, z, fade m) -- see groundHit
    Falcor::float4 groundFar = Falcor::float4(0.0f);
    // ...ITS HAND-OFF TO THE MODELS (TreeStream::filledMap, 2026-10-30): the regions whose models are in round the eye,
    // treeFilledC = (corner region x, z, side, the radius every wanted region is in to); a new treeFilledVer re-uploads.
    // canopyFar: how far the far forest stands, in the models' radii -- grown out from 1 after a load or a jump
    std::vector<uint32_t> treeFilled;
    Falcor::float4 treeFilledC = Falcor::float4(0.0f);
    uint32_t treeFilledVer = 0;
    float canopyFar = 0.0f;
    // THE FOREST'S COVER FOR THE FAR GROUND (TreeStream::coverMap_, 2026-11-12): 0..255 a cell, treeCoverC = (its corner WORLD
    // x, z, the cell m, 1 on); TraceGround's gTreeCover tints the ground past the drawn trees by it. Uploaded once (a new Ver)
    const std::vector<uint8_t> *treeCover = nullptr;
    int treeCoverW = 0, treeCoverH = 0;
    Falcor::float4 treeCoverC = Falcor::float4(0.0f);
    uint32_t treeCoverVer = 0;
    // the old 40 km edge as a glowing line on the ground (gClip11: half side world m, half width m, nits; x 0 = off)
    Falcor::float4 oldEdge = Falcor::float4(0.0f);
    bool graniteSoil = false;   // --granite (TraceGround.slang's dirt, gClip6.y)
    // THE SWAYING GRASS'S DISC (TreeStream's grass instances): gClip8 = (centre x, z local m,
    // radius m; 0 = no sway) -- the walk leaves the disc's blades to the instances
    Falcor::float4 grassWind{0.0f, 0.0f, 0.0f, 0.0f};
    bool grassCompiled_ = false;   // V2_GRASS_SWAY as last compiled (renderSample)
    // THE SMOOTH WATER (TraceGround.slang, V2_SMOOTH_WATER): gClip9 = (on, the waves' reach
    // either side of the still line m, full height from this depth m, the camera's march steps);
    // x 0: the v1.6 sheet. The FFT ocean (render/oceanfft.h) must be updated while it is on.
    Falcor::float4 smoothWater{0.0f, 0.0f, 0.0f, 0.0f};
    // ...its three cascades' tiles (m) and w 1 when NVIDIA WaveWorks fills them (gClip34 -- render/waveworks.h)
    Falcor::float4 smoothTiles{0.0f, 0.0f, 0.0f, 0.0f};
    // THE SHORE'S SURF (TraceGround surfAt, user 2026-11-15: "finish the shore surf"): gClip37 = (on, the incoming waves'
    // height m, their period s, the beach's run-up reach m) -- set each frame by the app from the sea state
    Falcor::float4 surf{0.0f, 0.0f, 0.0f, 0.0f};
    // THE POND'S RIPPLES (render/ripplesim.h -- water.bat): the shader's gClip42 (world corner, cell, cells; w 0 = off) and
    // the sim's result texture (none: a flat one stands in)
    Falcor::float4 ripple{0.0f, 0.0f, 0.0f, 0.0f};
    Falcor::ref<Falcor::Texture> rippleTex;
    // THE BOAT'S WAKE (TraceGround wakeAt, user 2026-11-15: "a boat with a wake"): its trail, newest first, LOCAL m --
    // (x, z, age s, speed m/s); wakeN of them; wakeBoat = (bow x, z local, heading rad, length m; length 0: no boat)
    static constexpr int kWakeN = 24;
    Falcor::float4 wake[kWakeN] = {};
    int wakeN = 0;
    Falcor::float4 wakeBoat{0.0f, 0.0f, 0.0f, 0.0f};
    // ...0 a boat's Kelvin wake; 1 A PLANE'S WASH (user 2026-11-20: "when a plane flys right above water.... it creates foam and
    // ripples"): wake[i].w is then the wash's strength there (0..1), wakeBoat.w the wingspan -- TraceGround washEta
    float wakeMode = 0.0f;
    // THE DUG ROAD TUNNEL'S ROAD (TraceGround tunnelPaint, user 2026-11-17: "make sure the road goes all the way through"):
    // gClip41 = (points, floor top at its start, at its end (m over the datum), road half width); its centreline WORLD x z,
    // two points a float4. Set by ForestApp::tunnelLoad / tunnelUnload
    Falcor::float4 tunnelRoad{0.0f, 0.0f, 0.0f, 0.0f};
    // [L]'s SHADOWS box (gShadowCfg): x the long shadows' length (1 none), y the grass's shadow height (m), z its most reach (m)
    Falcor::float4 shadowCfg{4.0f, 1.0f, 12.0f, 1.0f};   // (w: the slopes' smoothing)
    // ...gShadowCfg2: x the sun's half-angle cosine for its shadows (0: the engine's), y lamps', z far trees', w your own
    Falcor::float4 shadowCfg2{0.0f, 1.0f, 1.0f, 1.0f};
    // THE FADES (gStrandFade, gPlantFade0/1 -- TraceGround.slang): the grass's strands and the short-range plant layers
    // thin out with distance instead of ending at a ring's edge or coming in a region at a time. 0: none
    Falcor::float4 strandFade{0.0f, 0.0f, 0.0f, 0.0f};
    Falcor::float4 plantFade0{0.0f, 0.0f, 0.0f, 0.0f}, plantFade1{0.0f, 0.0f, 0.0f, 0.0f};
    Falcor::float4 tunnelPts[4] = {};
    bool smoothCompiled_ = false;   // V2_SMOOTH_WATER as last compiled (renderSample)
    // V2_GROUND_STATS: the ground walk's rays / steps / levels by kind since last asked
    bool groundStats(Falcor::RenderContext *ctx, uint32_t out[9]);
    // THE DOME (from b2aeb410, the one piece kept -- user 2026-10-10) -- drawn by
    // the tone map after the denoiser; see domeCover in Tonemap.cs.slang. xyz the
    // centre (LOCAL m: the app moves it with every re-base), w the radius (0: none).
    // domeStyle: hexagon size m, brightness (exposed units), opacity, full-strength reach m.
    Falcor::float4 dome = Falcor::float4(0.0f);
    Falcor::float4 domeStyle = Falcor::float4(40.0f, 2.2f, 0.75f, 150.0f);
    // THE ORIGIN MOVED by (dx, dz) metres (a re-base): last frame's camera is
    // moved with it, so the ground's motion vectors stay exact
    void shiftOrigin(float dx, float dz) {
        prevCam_.pos.x -= dx;
        prevCam_.pos.z -= dz;
    }
    // `coopVec` says whether this device can compile cooperative vectors. It is
    // asked for BEFORE the trace program is built, not after, because the answer
    // decides what source the tracer is made of -- see the note on V2_NRC in
    // Trace.cs.slang.
    void init(const Falcor::ref<Falcor::Device> &device, World *world, bool coopVec = false,
              bool voxelKey = true, bool nrcVoxelFeatures = true);

    // How far the cache reaches, in metres. The encoding normalises world
    // position by this, so it is also the scale the frequency encoding's
    // octaves are measured against: at 128 m the finest octave is about 16 m,
    // which is a stand of trees rather than a needle. Reaching further would
    // ask one small network to hold more wood than it can.
    static constexpr float kNrcExtent = 128.0f;

    void setNrc(Nrc *nrc) { nrc_ = nrc; }
    void setDdgi(Ddgi *d) { ddgi_ = d; }
    void setSharc(Sharc *s) { sharc_ = s; }
    void setRestir(Restir *r) { restir_ = r; }
#if V2_HAS_NRCSDK
    // Told BEFORE init(), because whether the SDK is on decides which
    // programs get compiled.
    void setNrcSdk(NrcSdk *n) { nrcSdk_ = n; nrcSdkOn_ = (n != nullptr); }
    bool nrcSdkResolveDebug = false;
#endif
    void setVolFog(VolFog *f) { volfog_ = f; }
    void setClouds(Clouds *c) { clouds_ = c; }
    void setWaves(WaterWaves *w) { waves_ = w; }   // the wave spectrum -- render/waterwaves.h
    void setWaterSim(WaterSim *s) { sim_ = s; }    // the lake as real water -- render/watersim.h
    void setOcean(OceanFFT *o, WaterGrid *g) { ocean_ = o, grid_ = g; }   // water v3 -- render/watergrid.h
    void setAtmosphere(Atmosphere *a) { atmo_ = a; }


    // THE SAMPLER'S PATTERN, not its rate. Non-zero routes the shallow sample
    // dimensions -- the shadow ray, the dome ray, the primary bounce, the lens
    // -- through the void-and-cluster mask instead of the pixel's PCG stream.
    // Costs nothing measurable and changes no estimator; see BlueNoise.slang.
    bool blueNoise = false;

    // THE WORLD'S OWN CLOCK, in seconds, and not the wall clock. The meteors
    // are scheduled against it (see meteors() in Sky.slang), so tying it to the
    // day-night cycle rather than to how long the process has been running is
    // what makes a given night reproducible: the same time of day gives the
    // same sky, which is the difference between a reference shot that can be
    // taken twice and one that cannot. It also means scrubbing time scrubs the
    // meteors, which is the behaviour anybody scrubbing would expect.
    float skyTime = 0.0f;
    // THE WATER, for the wave field and for knowing what is under it. waterY is
    // metres and sits far below the world where the band has no water; waterTime
    // is a WALL clock, deliberately NOT the day clock -- scrubbing the sun with
    // the arrow keys must not run the sea at forty times speed, or backwards.
    // Beside skyTime because it is the same kind of thing: a per-frame value the
    // app pushes in, not a setting anybody tunes.
    float waterY = -1.0e4f;
    // 0 = flat water. v1 ships waves off and the mapped lakes want them off.
    float waterWaveGain = 0.0f;

    // -- THE CRT POWER-OFF, 0 TO 1, AND 0 IS OFF ----------------------------
    //
    // Driven by App::tickButtons when the red button bottoms out. It is here
    // rather than in post.h because it is a tone-map concern: the collapse
    // resamples the image, so it belongs where the image is read.
    float crt = 0.0f;

    // -- THE WEATHER, DRIVEN FROM OUTSIDE --------------------------------
    //
    // snowFall is how dense the flake lattice is, 0 to 1; snowTime is the
    // clock it falls on. Both are set by the app each frame and handed
    // straight to V6Params -- see the note on them there.
    //
    // WHY THE TRACER HOLDS THEM AT ALL, rather than the terrain: falling
    // snow is drawn and nothing else. It is not in the acceleration
    // structure, it does not collide, the walk cannot feel it, and the
    // mesher has never heard of it. The BLANKET on the ground is the
    // terrain's (VoxelTerrain::snowOn) and the two meet only in the settings
    // row that turns both on.
    float snowFall = 0.0f;
    float snowTime = 0.0f;
    // How long the last frame was -- the flakes' motion vector needs it.
    float snowStep = 1.0f / 60.0f;

    // -- THE PAUSE ROOM'S BULB -------------------------------------------
    //
    // OFF EVERYWHERE ELSE, and that is the whole cost story: with bulbOn at 0
    // the estimator returns on its first line, so the wood pays one compare per
    // shaded vertex and no shadow ray at all. See the note in Shared.slang for
    // why a point light rather than an emissive material.
    Vec3 bulbPos{0.0f, 0.0f, 0.0f};
    Vec3 bulbRadiance{0.0f, 0.0f, 0.0f};
    // A CAVE'S MOUTH, THE SKY'S WINDOW INTO IT (TraceLights' cavePortalShare -- gClip13-15): its middle (local m), half
    // width and half height, and the share of the sky's samples from the cave's air sent through it (0: none). Set each
    // frame by ForestApp::publishCaveLights.
    Vec3 cavePortalC{0.0f, 0.0f, 0.0f}, cavePortalA{0.0f, 0.0f, 0.0f}, cavePortalB{0.0f, 0.0f, 0.0f};
    float cavePortalShare = 0.0f;
    float bulbRadius = 0.3f;
    uint32_t bulbMtl = 0xFFFFFFFFu;   // kNoBulb
    // ...AND EVERY OTHER PENDANT IN THE PLACE. Empty means "use bulbPos", which
    // is what a single-lamp caller wants and what the pause room did. With
    // several, each shaded point lights from whichever is nearest IT -- see
    // kBulbSlots in Shared.slang for why that is per point and not per frame.
    std::vector<Vec3> bulbs;
    // -- ...AND HOW BRIGHT EACH OF THEM IS ------------------------------
    //
    // (user 2026-09-17: "can you make the spark voxel emit volumetric light
    //  like the lightbulbs?")
    //
    // A PARALLEL GAIN, because this list is no longer only lamps. A spark is
    // a light on exactly the same terms as a pendant -- same list, same
    // nearest-light choice, same single shadow ray -- and it is a burning
    // fleck rather than a 60 W bulb, so it cannot share the lamp's intensity.
    // bulbs[i].w carries this to the shader (see V6Params::bulbs); it was
    // already being written as a constant 1.0f, so a lamp's behaviour is
    // unchanged by construction.
    //
    // Short, and read by INDEX against bulbs: an entry with no gain is 1.0.
    std::vector<float> bulbGain;

    // THE FIREFLY'S LAMP: a material that renders bright and lights nothing.
    // Its own pair of fields rather than a second bulb, because the bulb is an
    // ESTIMATOR as well as a test -- see V6Params::glowMtl in Shared.slang.
    uint32_t glowMtl = 0xFFFFFFFFu;
    Vec3 glowRadiance{0.0f, 0.0f, 0.0f};
    // ...AND THE SPARKS. One row per emissive particle material -- see
    // V6Params::emitters for why this is a table where the two above are
    // fields. Packed from 0; a negative `mtl` ends it.
    struct Emit {
        Vec3 radiance{0.0f, 0.0f, 0.0f};
        float mtl = -1.0f;
    };
    Emit emitters[kEmitSlots];
    // Set one, by material id. Returns false if the table is full, which is a
    // fact worth having rather than a silently dropped spark.
    // everyBounce: it lights by every bounce that meets it, not only where it is seen (Trace.cs.slang -- w 1000 + mtl)
    // screen: an ANIMATED screen (w 3000 + mtl -- Trace.cs.slang screenGlow: a level's billboards, earth.bat 2026-11-10,
    // "can you animate the bill boards"): its colour drawn per hit from where it is and the clock, `radiance` its gain
    bool addEmitter(uint8_t mtl, const Vec3 &radiance, bool everyBounce = false, bool screen = false) {
        for (int i = 0; i < kEmitSlots; ++i) {
            if (emitters[i].mtl >= 0.0f && int(emitters[i].mtl + 0.5f) % 1000 != int(mtl)) continue;
            emitters[i].mtl = float(mtl) + (screen ? 3000.0f : everyBounce ? 1000.0f : 0.0f);
            emitters[i].radiance = radiance;
            return true;
        }
        return false;
    }
    // ...and taken out again (the table stays packed from 0: the rows after it move up)
    void removeEmitter(uint8_t mtl) {
        for (int i = 0; i < kEmitSlots; ++i) {
            if (emitters[i].mtl < 0.0f || int(emitters[i].mtl + 0.5f) % 1000 != int(mtl)) continue;
            for (int k = i; k + 1 < kEmitSlots; ++k) emitters[k] = emitters[k + 1];
            emitters[kEmitSlots - 1] = Emit{};
            return;
        }
    }
    bool lit() const { return bulbMtl != 0xFFFFFFFFu; }

    // -- ...AND THAT THERE IS NO WEATHER IN HERE --------------------------
    //
    // The pause room is a sealed box, but the SKY is not something the box is
    // between you and: the cloud deck is drawn on the miss path and the fog is
    // marched along every primary ray from the camera, wherever the camera is.
    // The room stands at y 2048, which is above the deck -- so the wood's
    // atmosphere was being applied inside it, and with the shell missing (see
    // World::prewarmRoom) what the user was looking at was literally the cloud
    // layer from above: "it also looks like the room is above the clouds?"
    //
    // A FLAG OF ITS OWN RATHER THAN lit(). The bulb is deliberately a general
    // hook -- the note above says it is what a torch or a campfire should reuse
    // -- and a campfire in the wood must not switch the sky off. This says the
    // one thing it means: the camera is somewhere with a roof on it.
    bool indoors = false;
    // THE APPLE ROOM'S SUNBEAMS (2026-12-03, V2_APPLE_RAYS -- publishDeckApple): 2 marches the fog volume INDOORS all the
    // same, in fine even steps (TraceFog.slang fineRoom), with the sun's share in the air times roomFogSunGain. 0: off.
    int roomFog = 0;
    // THE FOREST SUNBEAMS (V2_FOREST_RAYS, 2026-12-04 -- water.bat): the outdoor fog marched as volFog 3 -- fine even
    // steps over the first forestRaysNearM metres (where the near cascade's fine cells are), the usual geometric ones past
    bool forestRays = false;
    // THE BLOCKY CLOUDS (shaders/BlockyClouds.slang -- user 2026-12-06: "import these clouds into our c++ voxelbit" ->
    // "test these new clouds on water.bat ... rename water.bat to test.bat. let me toggle with j keybind. only on
    // test.bat"): drawn instead of the Cumulus ones while on. Only where V2_BLOCKY_CLOUDS=1 (test.bat) -- blockyAllowed();
    // there they start on and [J] flips them (app_input.cpp). V2_BLOCKY_CELL: the cell, metres (400).
    bool blockyClouds = false;
    static bool blockyAllowed();
    float forestRaysNearM = 22.0f;
    float roomFogSunGain = 1.0f;
    // THE VR SHOWCASE'S FRONT PANEL (vr.bat; Trace.cs.slang panelGlow, gClip20/21): the atlas of the gameplay's frames
    // as LEDs (loaded once, when it is named), and per frame where the headset stands and which frame shows.
    // panelA: xyz the headset's authored origin (world m), w metres a unit (0: off); panelB: x the glass's material, y the
    // frame, z the atlas's frames a row, w the glow.
    std::string panelPath;
    // ...AND THE EAR RINGS' CHASE (Trace.cs.slang ringChase, gClip22..27): per ring its middle (+ the clock), its x axis
    // (+ its material), its y axis -- the headset's authored frame
    float ring[6][4] = {};
    // ...AND ITS TURN (gClip28: the headset spins on its podium -- its yaw's cos, sin; 1, 0 unturned, as everywhere else)
    float headCos = 1.0f, headSin = 0.0f;
    // ...AND THE COVE'S FLOOR, which fades into its sky at its edge (gClip28.z: the floor's material byte; 0 off)
    float floorMtl = 0.0f;
    float coveR = 0.0f;   // (gClip28.w: the cove's floor radius, m -- its sky and floor fade scale with it; 0 = 22)
    Vec3 panelOrigin{0.0f, 0.0f, 0.0f};
    float panelUnit = 0.0f;
    float panelMtl = 0.0f, panelFrame = 0.0f, panelCols = 1.0f, panelGain = 1.0f;

    // -- AND THE WORDS THAT HANG OVER ITS BUTTONS -------------------------
    //
    // Three planes of light at world coordinates, filled in by App::setRoomOpen
    // out of render/holotext.h. The tracer never looks inside them: it copies
    // them into the launch constants and the intersection is the shader's.
    //
    // ZERO IS OFF, PER SLOT, and the off switch is V2Holo::cell rather than a
    // count or a flag -- one field, so there is no state in which a slot has a
    // word in it and no size, which would be a divide by zero in the middle of
    // the primary ray. Everywhere but the pause room all three are zeroed, and
    // the cost in the wood is three compares on the camera ray and nothing on
    // any other.
    V2Holo holo[kHoloSlots] = {};
    // THE 3D SETTINGS SLIDERS' GLASS (2026-10-07) -- the run right of each knob,
    // written by App::tickVolume3d, drawn by the tone map. n = 0 is off. See V2Glass.
    V2Glass glass[kGlassBoxes] = {};
    // THE E MENU'S GLASS ITEMS ARE UP (user 2026-10-25) -- the camera's own MASK_GLASS pass runs (V6Params::glassOn);
    // set by App::tickCraft while the showcase is open
    bool glassItems = false;
    // THE 3D SETTINGS' KEYBIND LIST (2026-10-07) -- 32 lines of 32 characters, a byte
    // each (platform/keybinds.h's kKeyCharset codes), written by App::tickVolume3d and
    // read by the tone map as gKeyText. Only read while a pad0 = 5 slot is live.
    uint32_t keyText[32 * 32 / 4] = {};
    void clearHolos() {
        for (int i = 0; i < kHoloSlots; ++i) holo[i] = V2Holo{};
    }
    // WHICH WATER TERMS ARE ON -- one bit each, see kWF* in Shared.slang. All
    // of them by default; the [I] panel is the only thing that clears any.
    uint32_t waterFlags = 0x2BBu;  // all on but reflect, swell, foam, spectrum and ocean -- see app.h
    float waterTime = 0.0f;
    // FALLING SNOW ([\] -- see V2Params::snowInfo): set by the app every frame
    float snowInfo[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float snowOffset[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float snowVel[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    // Auto-exposure and bloom live in their own module because they share a
    // resolution and a number; this is how the command line reaches their
    // knobs. See post.h.
    Post &post() { return post_; }
    const Post &post() const { return post_; }

    // The sun glare and lens flare, drawn in the tone-map pass. 0 disables it.
    float flare = 2.0f;

    // Where the moon photograph lives. Beside the decoration set rather than in
    // it: it is not decor, it is the sky. Same hardcoded-default style the pine
    // and decor paths use.
    std::string moonPath = asset("game/assets/moon.png");

    // The vignette, 0..1.
    //
    // ON, at a quarter, because the person whose renderer it is asked for it.
    // The note this replaces said a vignette is "a look, not a correction, and
    // turning one on for someone who did not ask is how a renderer acquires a
    // signature nobody chose" -- which is right, and is exactly why the value
    // is stated here rather than buried in the tone map: it is a choice, it is
    // one line, and the slider in the menu undoes it.
    float vignette = 0.25f;

    // THE FLARE HAS ITS OWN SUN, AND IT MUST.
    //
    // kSunCosThetaMax is the real sun: a 0.53 degree disc, which at 1080p is
    // about three pixels. It is also what the sun sampling and the MIS weights
    // are built on, so widening it to make the sun VISIBLE would widen the
    // light source as well -- 23x the solid angle, and every shadow edge in
    // the wood goes soft with it.
    //
    // So the light keeps the physical cone and the LOOK gets its own. This is
    // the WebGPU game.s SUN_COS_R, a 1.27 degree half-angle -- a sun about
    // five times life size, which is what the flare radii in blit.js were
    // fitted against and what makes a sun read as a sun rather than a dot.
    float flareSunCosR = 0.999756245f;
    // The moon's, and the fraction of the sun's glare it gets.
    //
    // A TENTH, because "only slightly" is the whole of the request and a moon
    // with the sun's glare stops reading as a moon -- the ghosts down the axis
    // are what a bright source does to a lens, and a night sky with a chain of
    // coloured discs across it is a lens flare with a moon in it. At 0.1 the
    // halo is visible against a dark sky, which is where a tenth of something
    // is still plenty, and the ghosts stay under the noise.
    float moonFlare = 0.10f;
    float flareMoonCosR = 0.999756245f;

    int width() const { return w_; }      // traced (allocated)
    int height() const { return h_; }
    // -- DYNAMIC RESOLUTION (user 2026-10-07: "a solid 90") -----------------
    //
    // What this frame actually traces: a top-left subrect of the film. The
    // textures stay at width() x height(), so a change costs nothing -- no
    // reallocation, no new DLSS feature, no device wait (which is why the
    // Resolution notches of governor.h could not be used for this). Ray
    // Reconstruction and frame generation are both told the subrect.
    // Clamped to [1/4 of the film, the film]; even sizes below the film, and
    // the film's own size exactly at the top (995 must stay 995, not 994).
    void setActiveSize(int w, int h) {
        aw_ = w >= w_ ? w_ : maxi(w_ / 4, w & ~1);
        ah_ = h >= h_ ? h_ : maxi(h_ / 4, h & ~1);
    }
    int activeWidth() const { return aw_; }
    int activeHeight() const { return ah_; }
    int outWidth() const { return ow_; }  // presented
    int outHeight() const { return oh_; }

    // What the tone map last filled, which is the presented size unless a
    // reconstruction was asked for and refused: the fallback tone maps the
    // smaller traced image into the same output-sized surface, so only this
    // much of the display texture is a picture.
    int displayWidth() const { return displayW_; }
    int displayHeight() const { return displayH_; }
    uint32_t samples() const { return frame_; }
    // The sub-pixel offset the last frame was traced with. Streamline needs it
    // to undo the jitter before interpolating; the sign convention is the
    // tracer's own -- see the note in reconstruct().
    Vec2 lastJitter() const { return lastJitter_; }

    // -----------------------------------------------------------------------
    // WHERE THE TOOL IS THIS FRAME, so that next frame can be told where it
    // was. See V6Params::heldPrev0 for what it is for.
    //
    // HELD HERE AND NOT IN THE APP, for the same reason prevCam_ is: what a
    // motion vector measures against is the PREVIOUS FRAME, and this is the one
    // object in the scene whose previous frame has to be stepped in lockstep
    // with the camera's. They are stepped by the same line below, so they
    // cannot come from two different frames -- which, at more than one sample a
    // frame, is exactly the bug the note over that line describes.
    // -----------------------------------------------------------------------
    // `which` identifies WHAT is in the hand -- see heldPrevValid below for why
    // a transform on its own is not enough.
    void setHeldXform(const float *m, float tx, float ty, float tz, bool show, int which) {
        for (int i = 0; i < 9; ++i) held_[i] = m ? m[i] : ((i % 4) == 0 ? 1.0f : 0.0f);
        held_[9] = tx;
        held_[10] = ty;
        held_[11] = tz;
        heldShown_ = show;
        heldWhich_ = which;
    }
    // A PIECE OF THE HELD MODEL THAT MOVED INSIDE IT this frame (k 0 or 1) -- see V6Params::heldPartLo: its box in the
    // model's object space (voxels) and its step since the last frame; off, nothing moved
    void setHeldPart(int k, bool on, const float *lo = nullptr, const float *hi = nullptr, const float *d = nullptr) {
        if (k < 0 || k > 1) return;
        heldPartOn_[k] = on;
        for (int a = 0; a < 3 && on; ++a) heldPartLo_[k][a] = lo[a], heldPartHi_[k][a] = hi[a], heldPartD_[k][a] = d[a];
    }
    // THE WATER'S CLARITY (V6Params::waterClear): 1 the old water -- [\] (app_input). 0.75 a quarter clearer (user
    // 2026-10-26), then another quarter ("make the water another 25% clearer"): 0.75 x 0.75
    // ...AND BACK TO THE OLD (user 2026-10-26: "remove the clear water and keep it on old as default then take it off of
    // \"): 1, the key unbound -- kWaterClearNew kept for a look back
    static constexpr float kWaterClearNew = 0.5625f;
    float waterClear = 1.0f;
    // THE NEW WATER'S COLOUR (V6Params::waterGlacial): 1 -- North Cascades' glacial jade-cyan on any wave model ([L] -> water)
    float waterGlacial = 0.0f;
    bool heldPartOn_[2] = {false, false};
    float heldPartLo_[2][3] = {}, heldPartHi_[2][3] = {}, heldPartD_[2][3] = {};
    // THE LEFT HAND IS DRAWN (World::setOffHandInstance, the torch): it carries MASK_HELD too, so the camera's
    // held trace has to run for it even with the right hand empty -- see heldOn
    bool offHandOn = false;

    const Falcor::ref<Texture> &display() const { return display_; }

    // Ray Reconstruction replaces the film, so nothing accumulates while it is
    // on -- see the note at the top of the file.
    void setDenoising(bool on) {
        if (on == denoise_) return;
        denoise_ = on;
        resetAccumulation();
        resetHistory_ = true;
    }
    bool denoising() const { return denoise_; }

    // PHASE B. Whether the tracer also writes the split channels, and the
    // demodulate/remodulate pair runs around whatever denoises them.
    //
    // KEPT SEPARATE FROM denoising() ON PURPOSE -- the two answer different
    // questions. Ray Reconstruction wants the COMPOSITED colour plus its
    // guides and demodulates internally; handing it pre-demodulated radiance
    // would demodulate it twice. So the default route has this OFF while
    // denoising() is on, and it costs exactly nothing there: four stores per
    // pixel skipped in the tracer, and two full-screen passes not dispatched.
    void setDemodulate(bool on) {
        if (on == demod_) return;
        demod_ = on;
        if (demod_ != demodSized_) makeDemodTargets();   // full size only while used -- see tracer.cpp
        resetAccumulation();
        resetHistory_ = true;
    }
    bool demodulating() const { return demod_; }

    void setQuality(DlssQuality q) {
        if (q == quality_) return;
        quality_ = q;
        resetHistory_ = true;
    }
    DlssQuality quality() const { return quality_; }

    // -----------------------------------------------------------------------
    // `render` is what gets traced, `out` is what gets shown. They differ only
    // when Ray Reconstruction is upscaling.
    // -----------------------------------------------------------------------
    void resize(int renderW, int renderH, int outW, int outH);

    // Throw the film away. The next dispatch overwrites rather than adds, so
    // this is a counter and not a clear.
    void restirInvalidate() {
        if (restir_) restir_->invalidate();
        restirWarm_ = false;
    }

    void resetAccumulation() { frame_ = 0; }

    // -- THERE IS NO "RESET JUST THIS ONE THING" HERE, AND THERE WAS --------
    //
    // A `resetHistoryNextFrame()` sat here for part of a day, added to chase
    // the steak's residue and called on the frame the held MODEL changed. It
    // set the same `resetHistory_` below that a resize and a teleport set, so
    // it threw away the history for EVERY PIXEL to fix an artefact on a few
    // hundred of them -- and a held model changes on every step of a bow's
    // draw, a gun's reload strip and a food's bite frames. The result was
    // reported as "noise on the entire screen when pulling the bow back or
    // switching weapons", which is exactly what an un-denoised frame is.
    //
    // Both the method and its caller are gone. A local artefact needs a local
    // answer: V6Params::heldPrevValid for the item's own motion vector, or the
    // guide buffers per pixel. Nothing on the held item is worth this flag.
    // Tell the denoiser its history describes a world that no longer exists --
    // a resize, a quality change, a teleport. NOT for ordinary camera motion,
    // which is exactly what the motion vectors are for; resetting on that would
    // throw away the history on every frame you walked, which is the whole
    // thing Ray Reconstruction is here to keep.
    void resetHistory() {
        resetHistory_ = true;
        // The eye does not ease into a new place either. A teleport or a resize
        // makes the previous measurement a description of somewhere else, and
        // adapting away from it would be a second of the wrong exposure over
        // the exact frames a jump makes most noticeable.
        post_.reset();
    }

    // -----------------------------------------------------------------------
    // One sample per pixel.
    // -----------------------------------------------------------------------
    // THE WORLD HELD STILL (user 2026-10-31: "there so much delay in input on the web... why?"): while the web panel
    // covers the frame every pass of the world returns at once and display() keeps the last frame -- the loop then runs
    // at hundreds of frames a second, and the page's input and paint go round with it (ui/app_web.cpp)
    bool frozen = false;
    void renderSample(Falcor::RenderContext *ctx, const V6Camera &cam, const RenderSettings &cfg);

    // -----------------------------------------------------------------------
    // Ray Reconstruction: one noisy sample and its guides in, one clean frame
    // at output resolution out.
    // -----------------------------------------------------------------------
    bool reconstruct(Falcor::RenderContext *ctx, Dlss &dlss);
    // ...or AMD FSR in its place on a card without Ray Reconstruction (render/fsr.h): the same colour, depth and motion
    // into the same output, but an upscaler, not a denoiser -- frameMs is FSR's frame time (ms)
    bool reconstruct(Falcor::RenderContext *ctx, Fsr &fsr, float frameMs);

    // -----------------------------------------------------------------------
    // PHASE B -- divide the texture out.
    //
    // Runs at RENDER resolution, before anything upscales: the albedo it
    // divides by was written by the primary hit, and only exists at the
    // resolution that hit was traced at.
    // -----------------------------------------------------------------------
    void demodulate(Falcor::RenderContext *ctx) {
        if (!demod_ || !demodDiff_) return;
        auto var = demodulate_->getRootVar();
        var["gInDiff"] = diffRadiance_;
        var["gInSpec"] = specRadiance_;
        var["gAlbedo"] = demodAlbedo_;
        var["gSpecAlbedo"] = guideSpecular_;
        var["gOutDiff"] = demodDiff_;
        var["gOutSpec"] = demodSpec_;
        var["gDemodCB"]["gDim"] = uint2(uint32_t(w_), uint32_t(h_));
        var["gDemodCB"]["gEpsilon"] = kDemodEpsilon;
        var["gDemodCB"]["gPad"] = 0.0f;
        demodulate_->execute(ctx, uint32_t(w_), uint32_t(h_));
    }

    // -----------------------------------------------------------------------
    // PHASE D -- put the texture back.
    //
    // `dim` is whatever resolution the lighting arrived at: render resolution
    // if nothing upscaled it, output resolution if Super Resolution ran first.
    // The sources are passed in rather than assumed, for exactly that reason.
    // -----------------------------------------------------------------------
    void remodulate(Falcor::RenderContext *ctx, const Falcor::ref<Texture> &diff,
                    const Falcor::ref<Texture> &spec, const Falcor::ref<Texture> &albedo,
                    const Falcor::ref<Texture> &specAlbedo, uint2 dim) {
        if (!remodOut_) return;
        auto var = remodulate_->getRootVar();
        var["gInDiff"] = diff;
        var["gInSpec"] = spec;
        var["gAlbedo"] = albedo;
        var["gSpecAlbedo"] = specAlbedo;
        var["gEmissionTex"] = emission_;
        var["gOut"] = remodOut_;
        var["gRemodCB"]["gDim"] = dim;
        var["gRemodCB"]["gPad0"] = 0.0f;
        var["gRemodCB"]["gPad1"] = 0.0f;
        remodulate_->execute(ctx, dim.x, dim.y);
    }

    // The straight round trip, with nothing denoising in between. This is what
    // --check-demod measures against gColor, and it is the proof that the
    // split is lossless.
    void remodulatePassthrough(Falcor::RenderContext *ctx) {
        remodulate(ctx, demodDiff_, demodSpec_, demodAlbedo_, guideSpecular_,
                   uint2(uint32_t(w_), uint32_t(h_)));
    }

    const Falcor::ref<Texture> &color() const { return color_; }
    const Falcor::ref<Texture> &remodulated() const { return remodOut_; }
    const Falcor::ref<Texture> &demodDiff() const { return demodDiff_; }
    const Falcor::ref<Texture> &demodSpec() const { return demodSpec_; }
    const Falcor::ref<Texture> &demodAlbedo() const { return demodAlbedo_; }
    const Falcor::ref<Texture> &guideSpecular() const { return guideSpecular_; }
    const Falcor::ref<Texture> &guideNormRough() const { return guideNormRough_; }
    const Falcor::ref<Texture> &guideDepth() const { return guideDepth_; }

    // -- THE BUILD HOLOGRAM ([B], 2026-10-04) ------------------------------
    // The model to be placed, as a 3-D texture of material ids in the
    // engine's VoxAsset order (x fastest, then z, then y -- so texel (x, z, y)),
    // with its own material table. Uploaded once per model shown.
    void setBuildModel(int sx, int sy, int sz, const std::vector<uint8_t> &volume, uint32_t matBase) {
        if (sx <= 0 || sy <= 0 || sz <= 0 || volume.size() != size_t(sx) * size_t(sy) * size_t(sz)) return;
        buildVol_ = device_->createTexture3D(uint32_t(sx), uint32_t(sz), uint32_t(sy), ResourceFormat::R8Uint, 1,
                                             volume.data(), Falcor::ResourceBindFlags::ShaderResource);
        buildVol_->setName("v2::buildVol");
        buildMatBase_ = matBase;
    }
    // Where it is, as three rows from WORLD to the model's VOXEL coordinates
    // (World::structureHoloRows), and whether to draw it at all.
    void setBuildHolo(bool on, const float rows[12]) {
        buildOn_ = on;
        if (rows)
            for (int i = 0; i < 12; ++i) buildRows_[i] = rows[i];
    }
    const Falcor::ref<Texture> &guideMotion() const { return guideMotion_; }

    // -----------------------------------------------------------------------
    // The finished frame, tone mapped.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // The two resampling passes, run after a sample has been traced.
    //
    // DRIVEN FROM HERE rather than from the app because the textures they read
    // -- the normal, depth and motion guides -- are this class's, and handing
    // three of them out through accessors just to have somebody else call two
    // dispatches in a fixed order would be a wider interface for no gain.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // Light and integrate the fog grid, before the trace that samples it.
    //
    // DRIVEN FROM HERE for the same reason runRestir is: the previous camera and
    // the sky both live in this class, and handing them out through accessors
    // just so somebody else could call two dispatches in a fixed order would be
    // a wider interface for nothing.
    // -----------------------------------------------------------------------
    void renderVolFog(Falcor::RenderContext *ctx, const V6Camera &cam, float density, float height,
                      bool moving);

    // -----------------------------------------------------------------------
    // PHASE A: cast this frame's probe rays, then let RTXGI blend them in.
    //
    // THE ORDER IS THE WHOLE OF IT, and getting it wrong is silent. The SDK
    // needs its constants uploaded BEFORE the rays are cast, because the ray
    // rotation those constants carry is the rotation this dispatch reads out
    // of consts() to aim with -- upload after and every probe traces one
    // frame's rotation while the blend pass unpacks them with the next one, so
    // radiance is folded into the wrong texels. It does not look like an error,
    // it looks like probes that never quite converge.
    //
    // Called before the camera sample rather than after, so the tracer reads an
    // atlas that already includes this frame's rays.
    // -----------------------------------------------------------------------
    void traceProbes(Falcor::RenderContext *ctx);

#if V2_HAS_NRCSDK
    // The five buffers and the constant block, in one place so the query pass
    // and the update pass cannot disagree about them.
    void bindNrcSdk(const Falcor::ShaderVar &var) {
        var["gNrcQueryPathInfo"] = nrcSdk_->buffer(nrc::BufferIdx::QueryPathInfo);
        var["gNrcTrainingPathInfo"] = nrcSdk_->buffer(nrc::BufferIdx::TrainingPathInfo);
        var["gNrcTrainingPathVertices"] = nrcSdk_->buffer(nrc::BufferIdx::TrainingPathVertices);
        var["gNrcQueryRadianceParams"] = nrcSdk_->buffer(nrc::BufferIdx::QueryRadianceParams);
        var["gNrcCounters"] = nrcSdk_->buffer(nrc::BufferIdx::Counter);

        // POPULATED BY THE LIBRARY, not assembled here. It carries the scene
        // bounds, both resolutions, the termination thresholds and the mode, and
        // every one of them is derived from settings the SDK already holds.
        NrcConstants c{};
        nrcSdk_->populateConstants(c);
        var["gNrcCB"]["gNrcConstants"].setBlob(&c, sizeof(c));
    }

    // -----------------------------------------------------------------------
    // THE UPDATE PASS IS NOT WIRED YET, and this is where it goes.
    //
    // The program is compiled (nrcSdkUpdate_, V2_NRCSDK_UPDATE) and its shader
    // side is complete -- Trace.cs.slang writes training vertices in that
    // variant. What is missing is purely host-side plumbing: it needs the SAME
    // ~150 lines of scene, guide, probe and parameter bindings that
    // renderSample sets up inline for trace_, and those are currently written
    // straight into that function against one root var rather than into
    // something both programs can call.
    //
    // Sharing them is mechanical -- lift the block into a member taking a
    // ShaderVar -- but it is a refactor of the hottest function in the engine
    // and it is not worth doing carelessly. Until it is done the SDK cache has
    // no training data, so nrcsdk trains on nothing and must stay behind its
    // flag.
    //
    // The dispatch, once the bindings are shared, is:
    //     bindTrace(var, cam, cfg, trainingWidth(), trainingHeight());
    //     bindNrcSdk(var);
    //     nrcSdkUpdate_->execute(ctx, trainingWidth(), trainingHeight());
    // at the training resolution rather than the frame's -- it is a second,
    // smaller path trace whose only purpose is to be learnt from.
    // -----------------------------------------------------------------------
#endif

#if V2_HAS_NRCSDK
    // Called AFTER QueryAndTrain, which is what fills the radiance buffer this
    // reads. Everything about the ordering is in NrcSdkResolve.cs.slang.
    void runNrcSdkResolve(Falcor::RenderContext *ctx);
#endif

    void runRestir(Falcor::RenderContext *ctx, uint32_t frame) {
        if (!restir_ || !restir_->active()) return;
        restir_->resize(uint32_t(w_), uint32_t(h_));
        restir_->run(ctx, guideNormRough_, guideDepth_, guideMotion_, frame,
                     Falcor::float2(lastJitter_.x, lastJitter_.y));
        // From the next frame there is a resampled result worth shading from.
        restirWarm_ = true;
    }

    // `dt` is wall-clock seconds since the last resolve, and it is only ever
    // read by the exposure adaptation. It defaults to zero so the offline path
    // -- which has no previous frame and wants the measurement taken as the
    // answer rather than eased toward -- needs no argument at all.
    void resolve(Falcor::RenderContext *ctx, const RenderSettings &cfg, bool fromDenoiser,
                 float dt = 0.0f);

    // -----------------------------------------------------------------------
    // The tone-mapped frame, on disk.
    //
    // Read back and encoded here rather than handed to Texture::captureToFile,
    // because the display texture is linear float and a PNG is 8-bit sRGB. The
    // transfer function is the one the swapchain would have applied, done once
    // on the host, so a screenshot and the window agree.
    // -----------------------------------------------------------------------
    bool writePng(Falcor::RenderContext *ctx, const std::string &path);

    // -- THE SCREENSHOT, TAKEN WHERE THE FRAME IS PRESENTED (user 2026-09-27:
    //    "when taking a screenshot, 25% of the game is missing at the bottom
    //    and is a black rectangle box. pressing 6 also crashed the game") ----
    //
    // writePng reads display_ itself, synchronously, whenever it is asked --
    // fine for --shot at the end of a headless run, wrong in a live frame:
    // display_ is also tagged to DLSS Frame Generation (Streamline), which
    // holds it while it builds the in-between frame, so a readback there got
    // a part-written frame and could take the device down. So the frame is
    // COPIED into a texture of our own at the blit, on the same command list,
    // before anything else touches it (captureDisplay); the copy is read on a
    // LATER frame (takeCapture), and the float->sRGB conversion and the PNG
    // encode run on a thread of their own so the game does not hitch.
    void captureDisplay(Falcor::RenderContext *ctx) {
        if (!display_ || displayW_ <= 0) return;
        if (!shot_ || int(shot_->getWidth()) != ow_ || int(shot_->getHeight()) != oh_) {
            shot_ = device_->createTexture2D(ow_, oh_, ResourceFormat::RGBA16Float, 1, 1, nullptr,   // display_'s format: copyResource
                                             Falcor::ResourceBindFlags::ShaderResource);
            shot_->setName("v2::screenshot");
        }
        ctx->copyResource(shot_.get(), display_.get());
        shotW_ = displayW_, shotH_ = displayH_, shotStride_ = ow_, shotRows_ = oh_;
    }
    bool takeCapture(Falcor::RenderContext *ctx, const std::string &path);
    int shotWidth() const { return shotW_; }
    int shotHeight() const { return shotH_; }

    // The linear radiance, before any curve -- the only way to see what the
    // tracer actually produced. PFM because it is four lines to write and every
    // image tool reads it.
    bool writePfm(Falcor::RenderContext *ctx, const std::string &path) {
        const std::vector<uint8_t> raw = ctx->readTextureSubresource(color_.get(), 0);
        const size_t n = size_t(w_) * size_t(h_);
        if (raw.size() < n * 4 * sizeof(float)) return false;
        const float *src = reinterpret_cast<const float *>(raw.data());

        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        std::fprintf(f, "PF\n%d %d\n-1.0\n", w_, h_);  // -1.0 marks little-endian
        for (int y = h_ - 1; y >= 0; --y)              // PFM rows run bottom-up
            for (int x = 0; x < w_; ++x) {
                const size_t i = (size_t(y) * w_ + x) * 4;
                const float px[3] = {src[i], src[i + 1], src[i + 2]};
                std::fwrite(px, sizeof(float), 3, f);
            }
        std::fclose(f);
        return true;
    }

  private:
    // The range the guide depth is written against. Only the denoiser reads it,
    // and only to tell one surface from another between frames -- so what
    // matters is that the whole world fits, not that a metre is precise.
    static constexpr float kDepthNear = 0.05f;
    static constexpr float kDepthFar = 8000.0f;

    // The floor under the demodulation divide -- see the note in
    // Demodulate.cs.slang. Small enough that no material in the palette sits
    // near it, large enough that its reciprocal is nowhere near overflowing a
    // half float.
    static constexpr float kDemodEpsilon = 1e-3f;

    Falcor::ref<Falcor::Device> device_;
    World *world_ = nullptr;
    Falcor::ref<ComputePass> trace_, tonemap_, demodulate_, remodulate_;
    // SER (V2_SER=1, user 2026-11-22: "do both, start with ser"): the camera pass's same shader as a RAY-GENERATION
    // program (Trace.cs.slang serMain), so its threads can be re-sorted after each hit. Its defines follow trace_'s
    // every frame (serSync); dispatched in trace_'s place. Null when off or not supported (the compute pass runs)
    Falcor::ref<Falcor::Program> serProg_;
    Falcor::ref<Falcor::RtBindingTable> serTable_;
    Falcor::ref<Falcor::RtProgramVars> serVars_;
    bool serSync();
    // THE GRAIN TAKEN OUT BEFORE AMD FSR (shaders/FsrPrefilter.cs.slang) -- made the first time the FSR route runs,
    // with its two ping-pong surfaces at render size; never on the DLSS route
    Falcor::ref<ComputePass> fsrPrefilter_;
    Falcor::ref<Texture> fsrPingA_, fsrPingB_;
    void prefilterForFsr(Falcor::RenderContext *ctx);
    Falcor::ref<Texture> blueNoiseTex_;
    Post post_;
    Falcor::ref<Texture> accum_, color_, display_, dlssOut_;
    Falcor::ref<Texture> shot_;   // the screenshot's own copy -- see captureDisplay
    int shotW_ = 0, shotH_ = 0, shotStride_ = 0, shotRows_ = 0;
    Falcor::ref<Texture> guideAlbedo_, guideSpecular_, guideNormRough_, guideDepth_, guideMotion_;
    // The build hologram -- see setBuildHolo / setBuildModel.
    Falcor::ref<Texture> holo_, buildVol_;
    uint32_t glassIdle_ = 0;   // frames since the glass items were last up (renderSample frees itemGlass_ past ~10 s)
    Falcor::ref<Texture> itemGlass_;   // the E menu's glass items at DISPLAY resolution (ow_ x oh_) -- see Trace.cs.slang
    Falcor::ref<Texture> cloudRay_;          // the primary ray + its hit distance, for the Cumulus clouds' own pass
    Falcor::ref<Texture> cloudRefl_;         // the water's reflected ray + its Fresnel (V2_WATER_CLOUDS, water.bat: clouds in the lake)
    Falcor::ref<ComputePass> cuComp_;        // CumulusComposite.cs.slang (made on first use)
    bool cuCompFailed_ = false;
    Falcor::ref<Texture> blockyMap_;         // the blocky clouds' cells (makeBlockyMap; made on first use)
    Falcor::float4 cloudDeck_ = Falcor::float4(0.0f);   // gCloudCB.gCloudDeck as bindTrace set it this frame
    Falcor::ref<Texture> starVis_;   // the trace's clear sight of the sky, per pixel: the tone map draws the stars through it (Stars.slang)
    float buildRows_[12] = {};
    bool buildOn_ = false;
    uint32_t buildMatBase_ = 0;
    Falcor::ref<Texture> diffRadiance_, specRadiance_, emission_, demodAlbedo_;
    Falcor::ref<Texture> demodDiff_, demodSpec_, remodOut_;

    int w_ = 0, h_ = 0, ow_ = 0, oh_ = 0;
    // THE PART OF THE FILM THIS FRAME TRACES (dynamic resolution, 2026-10-07):
    // the top-left aw_ x ah_ of the w_ x h_ textures. Equal to w_ x h_ unless
    // setActiveSize shrank it -- nothing is reallocated, DLSS is told the subrect.
    int aw_ = 0, ah_ = 0;
    int displayW_ = 0, displayH_ = 0;
    uint32_t frame_ = 0;  // samples in the film for THIS camera
    uint32_t tick_ = 0;   // monotonic; seeds the sampler and picks the jitter
    Nrc *nrc_ = nullptr;
    Ddgi *ddgi_ = nullptr;
    Sharc *sharc_ = nullptr;
    Falcor::ref<ComputePass> sharcUpdate_;

    // A 1x1 array texture standing in for the three probe atlases whenever the
    // volume is not running, and the sampler the lookup reads them all with.
    // Created once in init(); see the note where they are bound.
    Falcor::ref<Texture> ddgiPlaceholder_;
    Falcor::ref<Falcor::Sampler> ddgiSampler_;
    Falcor::ref<Falcor::Texture> moonTex_;
    Falcor::ref<Falcor::Texture> panelTex_;   // the vr showcase's front panel (panelPath), or a 1x1 black
    std::string panelLoaded_;
    SkyStars stars_;
    bool oceanCompiled_ = false;   // V2_OCEAN in the trace programs -- see renderSample   // the real night sky -- render/skystars.h, Trace.cs.slang starLight
    bool restirCompiled_ = false;  // V2_TRACE_RESTIR / V2_TRACE_DEMOD in the camera pass -- see renderSample
    bool demodCompiled_ = false;
    int giCompiled_ = 0;           // V2_TRACE_GI -- the giMode the camera pass was compiled for
    Falcor::ref<ComputePass> probeTrace_;
    uint32_t probeFrames_ = 0;
    Restir *restir_ = nullptr;
#if V2_HAS_NRCSDK
    NrcSdk *nrcSdk_ = nullptr;
    bool nrcSdkOn_ = false;
    bool keepFilm_ = true;
    Falcor::ref<ComputePass> nrcSdkUpdate_;
    Falcor::ref<ComputePass> nrcSdkResolve_;
    Falcor::ref<Texture> nrcSdkScratch_;
#endif
    V6Camera flareCam_ = {};
    VolFog *volfog_ = nullptr;
    Clouds *clouds_ = nullptr;
    WaterWaves *waves_ = nullptr;
    WaterSim *sim_ = nullptr;
    OceanFFT *ocean_ = nullptr;
    WaterGrid *grid_ = nullptr;
    Falcor::ref<Falcor::Texture> lipNone_;   // no barrels: water v5's lip texture with no water module
    Falcor::ref<Falcor::Texture> gridNone_;   // no grid: one dry column
    Falcor::ref<Falcor::Texture> groundNone_;   // no ground: a 1x1x1 zero for gClipH
    Falcor::ref<Falcor::Texture> caveHollowTex_;   // the caves' hollow (ClipGround::hollow), uploaded once a change
    Falcor::ref<Falcor::Texture> caveAir8Tex_, caveAir64Tex_;   // the spans' coarse air map (gCaveAir8/64)
    uint32_t caveHollowAirVer_ = ~0u;   // ...the coarse air map's, the hollow version it was made for
    Falcor::ref<Falcor::Texture> canyonMaskTex_;    // the canyon's own shape (place.h canyonMask -- TraceGround's gCanyonMask)
    const float *canyonMaskSrc_ = nullptr;          // (the place's mask it was made from: a new place, a new texture)
    Falcor::ref<Falcor::Texture> floorTintTex_;     // the floor's satellite tint (place.h floorTint -- TraceGround's gFloorTint)
    const uint8_t *floorTintSrc_ = nullptr;
    Falcor::ref<Falcor::Texture> treeFilledTex_;   // the far forest's hand-off map (treeFilled), uploaded once a change
    // THE ROADS (ClipGround::roads -- TraceGround's gRoadSeg / gRoadCell / gRoadIdx, gClip29/30), uploaded once a change
    Falcor::ref<Falcor::Texture> roadSegTex_, roadCellTex_, roadIdxTex_, roadNoneF4_, roadNoneU2_;
    uint32_t roadVer_ = 0;
    // THE RIVERS (ClipGround::rivers -- TraceGround's gRiverSeg / gRiverCell / gRiverIdx, gClip35/36), uploaded once a change
    Falcor::ref<Falcor::Texture> riverSegTex_, riverCellTex_, riverIdxTex_;
    uint32_t riverVer_ = 0;
    uint32_t treeFilledTexVer_ = ~0u;
    Falcor::ref<Falcor::Texture> treeCoverTex_, treeCoverNone_;   // gTreeCover
    uint32_t treeCoverTexVer_ = ~0u;
    uint32_t caveHollowVer_ = 0;
    Falcor::ref<Falcor::Buffer> groundStats_;   // V2_GROUND_STATS: see groundStats
    void bindGround(const Falcor::ShaderVar &var, float pixelCone);
    Falcor::ref<Falcor::Texture> simNone_;   // no square: one dry column
    Falcor::ref<Falcor::Texture> waveNone_, waveGustNone_;   // flat water when there is no module
    Atmosphere *atmo_ = nullptr;
    bool restirWarm_ = false;
    bool coopVec_ = false;
    bool voxelKey_ = true;
    bool nrcVoxelFeatures_ = true;
    bool denoise_ = false;
    bool demod_ = false;
    bool demodSized_ = false;   // the split targets are at full size -- see makeDemodTargets
    void makeDemodTargets();
    bool resetHistory_ = true;
    bool havePrev_ = false;
    V6Camera prevCam_{};
    // The tool's object-to-world, this frame and last: nine of rotation and
    // three of translation. Stepped with prevCam_ above.
    float held_[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    float heldPrev_[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    bool heldShown_ = false, heldPrevShown_ = false;
    // Which tool the transform above describes, and which one the previous
    // frame's described. -1 for an empty hand.
    int heldWhich_ = -1, heldPrevWhich_ = -1;
    // How many samples of the current frame have gone in. See the note where
    // it is stepped: it is what keeps prevCam_ a per-FRAME quantity.
    int sampleInFrame_ = 0;
    Vec2 lastJitter_{0.0f, 0.0f};
    DlssQuality quality_ = DlssQuality::Quality;

    static uint8_t encodeSrgb(float c) {
        c = clampf(c, 0.0f, 1.0f);
        const float s = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
        return uint8_t(clampf(s * 255.0f + 0.5f, 0.0f, 255.0f));
    }
};

}  // namespace v2
