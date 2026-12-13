// THE SELF-TEST'S SWITCHES (voxelbit.exe --diagnose, 2026-11-26 -- the AMD friend's camera-pass hang): V2_DIAG_OFF, from
// the env var of that name (render/tracer.cpp), a mask of parts of the trace taken away -- 1 the ground, 2 the water,
// 4 the objects (trees, rocks, houses, life, tools), 8 the shadow rays, 16 the lamps. 0, the game, unless a test sets it.
#ifndef V2_DIAG_OFF
#define V2_DIAG_OFF 0
#endif
// ---------------------------------------------------------------------------
// TraceGround.slang -- part of Trace.cs.slang: THE GROUND AS A CLIPMAP OF 10 cm
// COLUMN GRIDS, TRACED DIRECTLY (the streaming test, 2026-10-09; the one-tile
// prototype it grew from is in commit b2aeb410).
//
// NOT A MODULE. Trace.cs.slang #includes this once, before TraceRadiance.slang,
// which asks it first on every ray that can see the world.
//
// NINE LEVELS, each a slice of gClipH: 2048 x 2048 columns of 0.1 * 2^k m,
// centred near the eye (world/clipground.h). A ray walks the FINEST level that
// holds its origin with the prototype's max-mip walk; leaving that level's
// square it goes on in the next one out, coarser, from where it left. It never
// goes back in: a shadow or bounce ray born far out stays on the coarse ground,
// which at that distance is the right level of detail anyway.
//
// A TEXEL: bits 0..15 the ground's top (10 cm voxels above gClip0.x), 16..18 a
// grass strand's length (level 0), 19..21 the family, 22..31 A LAKE's depth
// over the column's top (which is then its bed). Mips: the tallest
// ground+strand+water in the block, bits 0..15.
// ---------------------------------------------------------------------------

Texture2DArray<uint> gClipH;
// THE CAVES' HOLLOW (world/cavegen.h, ClipGround::setHollow -- user 2026-10-26: "we need caves to our terrain"): a column
// a cave lies under keeps its own top, and [lo, hi) voxels above the datum inside it are AIR (lo | hi << 16; 0 none) --
// the cave's own model is the rock round that air. Over gClip12's box of level 0's columns.
Texture2D<uint> gCaveVoid;
// CAVES 2 STEP 3'S COARSE AIR MAP (V2_CAVE_SPANS -- ForestApp::caveSpanRuns): over 8 x 8 and 64 x 64 blocks of the hollow's
// columns, the one height band (lo | hi << 16 voxels over the datum, 0 none) that is air in EVERY column of the block --
// a ray in it crosses the whole block in one step (caveAirSkip)
Texture2D<uint> gCaveAir8;
Texture2D<uint> gCaveAir64;
Texture2D<float> gCanyonMask;   // THE CANYON'S OWN SHAPE (warp 3, gClip18.w): place.h canyonMask, 1x1 zero without one
Texture2D<uint> gTreeFilled;   // THE FAR FOREST'S HAND-OFF: 1 where a region's tree models are in (gClip16 -- gTexCanopyUp)
Texture2D<float> gTreeCover;   // THE FOREST'S COVER: how much of a cell the map's crowns cover (gClip31/32 -- groundHit's far tint)
Texture2D<float4> gFloorTint;  // THE FLOOR'S SATELLITE TINT (gClip40 -- floorTint): place.h floorTint, sRGB RGBA8, 1x1 without one
// THE ROADS (ClipGround::loadRoads, gClip29/30 -- roadPaint): segments 2 texels each (x0 z0 x1 z1 WORLD m; half width,
// flags 1 yellow middle 2 white edges, the dash's phase at x0 z0) in rows of 2048; a gClip29.z m grid of (first, count)
// into the index list (rows of 4096). 1 x 1 zeros without a map's roads
Texture2D<float4> gRoadSeg;
Texture2D<uint2> gRoadCell;
Texture2D<uint> gRoadIdx;
// V2_GROUND_STATS=1 (gClip3.y): rays, steps and levels walked, by kind -- camera,
// bounce, sun -- 3 uints each, read back once a second (Tracer::groundStats)
RWByteAddressBuffer gGroundStats;
// THE GROUND MESH'S VERTICES (world/groundmesh.h): float3, slot-major, kGMVerts^2 a
// slot -- read to give a hit on a tile its triangle's normal
ByteAddressBuffer gGroundVerts;
static const int kGMCells = 64;
static const int kGMVerts = kGMCells + 1;

cbuffer gClipCB
{
    float4 gClipLevel[9];   // x, z: the level's corner (local m); y: its column (m); w: built
    float4 gClipOff[9];     // xy: the corner's offset into an aligned 2048-block of the world grid (toroidal)
    float4 gClip0;          // x: world y of height 0; y: the tallest column (voxels); z: on; w: levels
    float4 gClip1;          // the cones (metres of footprint a metre out): x camera, y bounce, z shadow; w V2_GROUND_DEBUG
    float4 gClip2;          // secondary rays by distance: x bounce jump, y shadow jump, z a bounce's ground reach (m)
    float4 gClip3;          // x: a secondary ray's step cap per level (MEASURING, V2_GROUND_STEPS; 384 = none);
                            // y: V2_GROUND_STATS; z: THE GROUND MESH IS UP (groundmesh.h) -- bounces and the
                            // sun past its first metres trace it instead of the columns; w: that sun reach (m)
    float4 gClip4;          // THE FAR FOREST: x the trees' drawn radius (m, 0: off), yz the eye (local x, z), w the fade (m)
    float4 gClip5;          // x: THE CAMERA'S BANDS -- its jump is this times its pixel cone (0: none; V2_GROUND_JUMP_C);
                            // y: the coarse-start search on (V2_GROUND_STARTMIP, a MEASURING switch);
                            // z: THE CAMERA'S COLUMNS END here (m, 0: never) -- past it the camera ray
                            // asks the ground MESH (V2_CAM_SOFT_M; a 10 cm column is a third of a pixel at ~250 m);
                            // w: the SKY's shadow rays' column reach (m, V2_GROUND_SKYSOFT; 0 = the mesh only)
    float4 gClip6;          // x: the deepest vertex that samples the sky as a light (V2_SKY_NEE_DEPTH; 99 = all)
                            // y: --granite's dirt; z: the cliff faces' rock (the .vbplace's rock: 0 granite, 1 red beds, 2 rhyolite,
                            // 3 the Grand Canyon's strata); w: the ground's datum, m ASL (asl = y - gClip0.x + w)
    float4 gPhoto[8];       // THE PHOTOGRAPH'S 8 COLOURS (linear; w 1 when there are) -- texel bits 29..31
    float4 gClip7;          // THE DATA'S RECTANGLE, local metres (x0, z0, x1, z1; x1 <= x0: none) -- see aerialTerms
    float4 gClip8;          // THE SWAYING GRASS'S DISC (TreeStream's grass): xy its centre (local m), z its radius
                            // (m; 0: none) -- the blades in it are instances, not the walk's -- see V2_GRASS_SWAY
    float4 gClip9;          // THE SMOOTH WATER (see V2_SMOOTH_WATER): x on, y the waves' reach either side of the
                            // still line (m), z the depth a wave comes to full height at (m), w the camera's march steps
    float4 gClip10;         // ...xy the local frame's WORLD origin (x, z) -- the waves stay put when the frame re-bases
    float4 gClip11;         // THE OLD 40 km EDGE, GLOWING ON THE GROUND (the minimap's blue square, in the world): x the
                            // square's half side (world m, 0: off), y the line's half width (m), z its brightness (nits),
                            // w the old 60 km map's half side, a second line (0: none)
    float4 gClip12;         // THE CAVES' HOLLOW (gCaveVoid): xy its corner in level 0's walk frame (the column `c` of
                            // walkClipLevel), zw its columns across (z 0: no cave)
    float4 gClip13;         // THE CAVE'S MOUTH, THE SKY'S WINDOW INTO IT (TraceLights' cavePortal*): xyz its middle (local
                            // m), w the share of the sky's samples sent through it from the cave's air (0: none)
    float4 gClip14;         // ...xyz its half width (a vector across the way in)
    float4 gClip15;         // ...xyz its half height
    float4 gClip16;         // THE FAR FOREST'S HAND-OFF (gTreeFilled, TreeStream::filledMap): xy its corner region (world,
                            // 256 m), z its side (0: none -- by distance, as before), w the radius every drawn region is in to
    float4 gClip17;         // THE GRAND CANYON INSIDE A BIGGER MAP (place.h `canyon`, user 2026-10-31): its square, WORLD m
                            // (x0, z0, x1, z1; x1 <= x0: none) -- canyonHere
    float4 gClip19;         // CAVES 2, STEP 3 -- THE GROUND DRAWS THE CAVE (V2_CAVE_SPANS, user 2026-11-02): x the air runs a
                            // column holds in gCaveVoid (0 or 1: the one hollow of old -- the model the rock round it; up to 8:
                            // the cave's own air, exactly), y 1 = the ground IS the cave's rock (no model inside: the walk
                            // here meets it -- gCaveEndIn's skip is off)
    float4 gClip20;         // THE VR SHOWCASE'S FRONT PANEL (vr.bat, user 2026-11-06: "show the gameplay in the headset like
                            // on the webgpu version"): xyz the headset's authored origin (world m), w metres a unit (0: off)
    float4 gClip21;         // ...x the glass's material, y the frame in gPanelTex, z the atlas's frames a row, w the glow
    float4 gClip22;         // THE EAR RINGS' CHASE (ringChase): the left ring's middle (authored) + the clock (s)
    float4 gClip23;         // ...its x axis + its material
    float4 gClip24;         // ...its y axis
    float4 gClip25;         // ...the right ring's middle
    float4 gClip26;         // ...its x axis + its material
    float4 gClip27;         // ...its y axis
    float4 gClip28;         // THE HEADSET'S TURN on its podium (vr.bat): x cos, y sin of its yaw (1, 0: unturned); z the cove floor's material (Trace.cs.slang floorFade)
    float4 gClip29;         // THE ROADS' GRID: xy its corner (WORLD m), z its cell (m), w 1 when the map has roads
    float4 gClip30;         // ...x its cells across, y down; z 1 = the mountain rock's detail off (V2_NO_ROCK_DETAIL, measuring)
    float4 gClip18;         // ...x how far it was lowered (m: its colours stay those of its own heights), y the seam's
                            // feather (m, tools/tahoe_paste_canyon.py's), z its seam sides (1 west, 2 north, 4 east, 8 south), w its wave on
    float4 gClip31;         // THE FOREST'S COVER MAP (gTreeCover): xy its corner (WORLD m), z its cell (m), w 1 when the map has one
    float4 gClip32;         // ...x its cells across, y down
    float4 gClip33;         // THE FAR TREES' HOLE (TraceRadiance's farSpans): xy its middle (x, z, LOCAL m), z its radius squared, w 1 when on
    float4 gClip34;         // THE SMOOTH WATER'S THREE TILES (m) and w 1 = NVIDIA WaveWorks 2 fills the cascades (render/waveworks.h,
                            // user 2026-11-14: "implement nvidia wave works 2 and replace our current water") -- w 0: our own
                            // FFT's 233 / 47.3 / 10.7 m (Shared.slang kOceanTile*)
    float4 gClip35;         // THE RIVERS' GRID (gRiverSeg/Cell/Idx -- riverFlow): xy its corner (WORLD m), z its cell (m), w 1 on
    float4 gClip36;         // ...x its cells across, y down
    float4 gClip37;         // THE SHORE'S SURF (surfWave): x on, y the waves' height off the shore (m), z their period (s),
                            // w the beach's run-up reach (m)
    float4 gClip38;         // THE BOAT'S WAKE: x the trail's points in gWake
    float4 gClip39;         // ...the bow (local x, z), heading (rad), the hull's length (m; 0: no boat)
    float4 gWake[24];       // ...the trail, newest first: local x, z, metres behind the bow, speed (m/s)
    float4 gClip40;         // THE FLOOR'S SATELLITE TINT (gFloorTint): xy its corner (WORLD m), z its cell (m), w its strength (0: none)
    float4 gClip41;         // THE DUG ROAD TUNNEL'S ROAD (tunnelPaint): x its points (0: none dug), y / z its floor's top at its two
                            // ends (m over the datum), w the road's half width (m)
    float4 gTunnelPts[4];   // ...its centreline, WORLD x z, two points a float4 (up to 8)
    // THE SHADOWS' SETTINGS ([L]'s SHADOWS box -- user 2026-11-22: "can you put shadow settings on the world settings"):
    // x the long shadows' length (1: off, the true sun; 4 the default), y how high over the ground the grass's shadow is
    // looked for along the sun's ray (m, 1), z the most metres that look may run (12), w the slopes' smoothing (1 on: a
    // slope's sun ray starts lifted clear of its own 10 cm stair -- groundHit's stepLift; 0: every step shades the next)
    float4 gShadowCfg;
    // ...AND THE REST OF THEM ([L]'s SHADOWS page, user 2026-11-22: "your not giving me all the shadow settings"): x the
    // sun's size for its shadows (the cosine of its half-angle: their edges' softness; 0 the engine's own 0.318 deg),
    // y the lamps' shadows (1 on), z the far trees' shadows (gSceneFar, 1 on), w your own shadow (the body, 1 on)
    float4 gShadowCfg2;
    // THINGS COME AND GO ONE AT A TIME, NOT IN SQUARES OR AT A LINE (user 2026-11-22: "theres still some bugginess
    // happening at a distance where shadows will appear instantly or dissapear instantly"):
    // the GRASS'S strands thin out with distance -- xy the eye (local m), z the distance they are all there to, w where
    // the last is gone (0: no fade) -- strandGone
    float4 gStrandFade;
    // ...and the short-range PLANTS (treeFarSkipM): where each layer's are all there, and where the last is gone -- 0: no
    // fade. 0.xy the flowers' layer (bushes, ferns, flowers, the floor's cones and sticks), 0.zw the mushrooms', 1.xy the
    // shrubs', 1.zw the boulders'
    float4 gPlantFade0;
    float4 gPlantFade1;
    // THE POND'S OWN RIPPLES (render/ripplesim.h, gRipple -- Crest's dynamic waves; user 2026-11-28, water.bat: "simulate a
    // pond"): xy the window's WORLD corner (m), z its cell (m), w its cells a side (0: off)
    float4 gClip42;
};

static const int kClipN = 2048;

// A ROAD'S PAINT AT WORLD w (gRoadSeg, gClip29/30): 0 none, 1 asphalt, 2 the yellow middle line, 3 a white edge line. The
// nearest segment within its half width decides; the dashes run 3 m on, 9 m off along it (its phase carried from the
// way's start, so they do not restart at every bend)
// THE ROAD THROUGH A TUNNEL (user 2026-11-17, a photo from inside SR 20's short tunnel: "the road doesnt go through the
// caves: make sure the road goes all the way through"): osm_roads.py leaves tunnel ways out of the road paint -- the hill
// over them would wear the asphalt -- so the dug bore's floor was the hill's own grass and rock. The dug tunnel's line
// (gClip41, gTunnelPts -- ForestApp::tunnelLoad) paints the same asphalt and lines, but only on a surface at its floor's
// height there (+- 0.35 m): the floor and the open cuts at its portals, never the hillside over it
uint tunnelPaint(float2 w, float y)
{
    const int n = int(gClip41.x + 0.5f);
    if (n < 2)
        return 0u;
    float best = 1e9f, bestS = 0.0f, s = 0.0f;
    for (int k = 0; k + 1 < n; ++k)
    {
        const float4 pa = gTunnelPts[k >> 1];
        const float4 pb = gTunnelPts[(k + 1) >> 1];
        const float2 a = (k & 1) != 0 ? pa.zw : pa.xy;
        const float2 b = ((k + 1) & 1) != 0 ? pb.zw : pb.xy;
        const float2 d = b - a;
        const float L = length(d);
        const float t = saturate(dot(w - a, d) / max(L * L, 1e-6f));
        const float dist = length(w - (a + d * t));
        if (dist < best)
        {
            best = dist;
            bestS = s + t * L;
        }
        s += L;
    }
    const float half = gClip41.w;
    if (best > half)
        return 0u;
    const float floorY = lerp(gClip41.y, gClip41.z, s > 1e-3f ? saturate(bestS / s) : 0.0f);
    // (DOWN TO 1.2 m UNDER IT, up to 0.35 m over -- user 2026-11-18: "theres still a checkboard pattern on the cave floor
    //  where there should be a road": the ground in front of a mouth that already lay under the floor is left as it was
    //  -- ForestApp::tunnelLoad's "under the road" columns -- and failed a +-0.35 m test, the bare ground's grey checker
    //  between the asphalt's patches. The hillside over the bore is metres above, still never painted)
    if (y - floorY > 0.35f || floorY - y > 1.2f)
        return 0u;
    if (best < 0.11f && frac(bestS / 12.0f) < 0.25f)
        return 2u;
    if (abs(best - (half - 0.45f)) < 0.06f)
        return 3u;
    return 1u;
}

uint roadPaint(float2 w)
{
    if (gClip29.w < 0.5f) return 0u;
    const int2 c = int2(floor((w - gClip29.xy) / gClip29.z));
    if (c.x < 0 || c.y < 0 || c.x >= int(gClip30.x) || c.y >= int(gClip30.y)) return 0u;
    const uint2 sc = gRoadCell.Load(int3(c, 0));
    const uint n = min(sc.y, 64u);
    // THE NEAREST SEGMENT within its half width
    float bestD = 1e9f, bestT = 0.0f, bestAlong = 0.0f, bestHalf = 0.0f, bestRoad = -1.0f;
    uint bestFl = 0u;
    for (uint k = 0u; k < n; ++k)
    {
        const uint ii = sc.x + k;
        const uint s = gRoadIdx.Load(int3(int(ii % 4096u), int(ii / 4096u), 0));
        const float4 a = gRoadSeg.Load(int3(int((2u * s) % 2048u), int((2u * s) / 2048u), 0));
        const float4 b = gRoadSeg.Load(int3(int((2u * s + 1u) % 2048u), int((2u * s + 1u) / 2048u), 0));
        const float2 d = a.zw - a.xy;
        const float l2 = max(dot(d, d), 1e-6f);
        const float t = saturate(dot(w - a.xy, d) / l2);
        const float dist = length(w - (a.xy + d * t));
        if (dist > b.x || dist >= bestD) continue;
        bestD = dist; bestT = t; bestAlong = b.z + t * sqrt(l2); bestHalf = b.x; bestRoad = b.w;
        bestFl = uint(b.y + 0.5f);
    }
    if (bestRoad < 0.0f) return 0u;
    // NO LINE ROUND AN END THAT GOES NOWHERE (the user's shot, 11-12: a white half circle at every way's end): flags 4 / 8
    // say the segment's start / end meets more of the same road (tools/osm_roads.py); past an end that does not -- a dead
    // end, a side road's mouth on the highway -- the asphalt only
    if ((bestT <= 0.0f && (bestFl & 4u) == 0u) || (bestT >= 1.0f && (bestFl & 8u) == 0u)) return 1u;
    if ((bestFl & 1u) != 0u && bestD < 0.11f && frac(bestAlong / 12.0f) < 0.25f) return 2u;   // (~2 voxels: 0.075 m read as nothing at 10 cm)
    if ((bestFl & 2u) != 0u && abs(bestD - (bestHalf - 0.45f)) < 0.06f)
    {
        // ...AND THE EDGE LINE BROKEN WHERE ANOTHER ROAD'S ASPHALT IS (the same shot: WA 20's edge ran across a side road's
        // mouth): any segment of another road (its id, the last float) reaching here
        for (uint k = 0u; k < n; ++k)
        {
            const uint ii = sc.x + k;
            const uint s = gRoadIdx.Load(int3(int(ii % 4096u), int(ii / 4096u), 0));
            const float4 b = gRoadSeg.Load(int3(int((2u * s + 1u) % 2048u), int((2u * s + 1u) / 2048u), 0));
            if (abs(b.w - bestRoad) < 0.5f) continue;
            const float4 a = gRoadSeg.Load(int3(int((2u * s) % 2048u), int((2u * s) / 2048u), 0));
            const float2 d = a.zw - a.xy;
            const float t = saturate(dot(w - a.xy, d) / max(dot(d, d), 1e-6f));
            if (length(w - (a.xy + d * t)) <= b.x + 0.3f) return 1u;
        }
        return 3u;
    }
    return 1u;
}
// SECONDARY RAYS' COARSENESS BY DISTANCE (traceGround's `jump`, 2026-10-10): the
// column a bounce walks is ~t/32 wide, a sun ray's ~t/64; and a bounce stops
// looking for the ground kBounceGroundM out (past it, it is sky)
#define kBounceJump (gClip2.x)
#define kShadowJump (gClip2.y)
#define kBounceGroundM (gClip2.z)
static const int kClipTopMip = 11;

float groundConeCamera() { return gClip1.x; }
float groundConeBounce() { return gClip1.y; }
float groundConeShadow() { return gClip1.z; }
bool groundOn() { return (V2_DIAG_OFF & 1) == 0 && gClip0.z > 0.5f; }   // (bit 1: the self-test's ground-off run -- V2_DIAG_OFF above)
bool groundMeshOn() { return gClip3.z > 0.5f; }

// -- THE GRASS IN THE WIND, v1.6's WAY (2026-10-11, user: "implement the v1.6 grass sway
//    approach") ---------------------------------------------------------------------------
// The software sway leaned every blade inside the walk -- four blade boxes a step and a forced
// descent over 40 m of grass -- and cost ~15 ms at eye level. v1.6 cut its blades into
// separate swaying instances instead. So does this: inside the disc gClip8 (TreeStream's
// grass, rebuilt as the eye moves) every blade is a hardware instance that the wind leans, and
// the walk here simply leaves the disc's blades out -- the ground under them is its own top.
// V2_GRASS_SWAY: compiled in only while the sway is on (the ocean's rule, V2_OCEAN): the
// sway's code in the walk cost 2.1 ms with the sway OFF. Tracer::renderSample recompiles.
#ifndef V2_GRASS_SWAY
#define V2_GRASS_SWAY 0
#endif
// WHERE A WALK GAVE UP (metres; 0: it did not) -- see the step cap's note in walkClipLevel
static float gWalkStopM = 0.0f;
// A RAY IN A CAVE'S AIR, ITS END IN THE CAVE (traceGroundWalk sets gCaveEndIn; walkClipLevel sets gCaveDone): a ray that
// comes into the hollow's air -- from the mouth, say -- having met no ground on the way, and whose end (the cave's own
// rock, the structure's hit) is inside the cave's box, meets no ground first: the walk stops there. (Walked a column a
// step instead, a look from the mouth to the back was ~1,000 steps -- user 2026-10-26: "have the far back of the cave
// be visible from the entrance")
static bool gCaveEndIn = false;
static bool gCaveDone = false;
// IS THIS WALK THE CAMERA'S OWN RAY (TraceRadiance sets it per walk, 2026-10-14): a ray refracted into a lake is walked
// with the camera's CONE (the bed seen sharp), so the cone could not tell them apart -- and the refracted ray took the
// camera's smooth-wave branch, met the waves again from inside and was taken for a ray leaving the water: the bare bed,
// bright speckles over the wave disc. Only the camera's ray meets the waves; every other ignores the sheet near its start.
static bool gWalkCamRay = false;
// THE EYE AGAINST THE WAVES, NOT THE STILL LINE (user 2026-11-29, earth.bat, a shot from the waterline: "when my camera passes
// from air to underwater, it glitches out"): "is the eye under water" asked the lake's STILL line, the surface drawn is
// that line with the waves, the surf, the wake and the ripples on it -- an eye between the two was taken for the wrong side:
// in air under a crest (the near water a flat sheet, the weeds standing in it as if dry) or under water over a trough (the
// waves round it drawn as the surface's underside). groundEyeUnderWater asks the same height the camera's ray meets
// (smoothF), at the eye; the walk takes the eye's answer for the camera's own ray (gEyeSet: set for this path)
static bool gEyeSet = false;
static float3 gEyeP = float3(0.0f, -1.0e9f, 0.0f);
static bool gEyeUnder = false;     // under the waves' surface there
static bool gEyeInWaves = false;   // inside the waves' slab over a wet column
bool eyeRayFrom(float3 o) { return gEyeSet && all(o == gEyeP); }
// THE WATER'S SMOOTH NORMAL, for the clouds in it (water.bat, V2_WATER_CLOUDS -- user 2026-11-28: "remove the pixelated
// reflection from the clouds"): the camera's water normal read at the hit point itself, not at its 10 cm cell's middle (the
// glare's voxel facets -- "make the sun glare on the water pixelated" -- stay on h.ns). Trace.cs reflects the clouds by it
static float3 gWaterSmoothN = float3(0.0f, 1.0f, 0.0f);
// A DIFFUSE BOUNCE'S HIT (Trace.cs.slang sets it with gSharpUnderwater): groundHit takes the ground's plain colour there --
// see `lite`
static bool gGroundLite = false;
// THE LAST HIT WAS ON A FAR-FOREST BLOCK (a mip block flagged by ClipGround::mipOfTexel, taken
// whole at a distance) -- groundHit shades it as the wood
static bool gWalkCanopy = false;
static int gWalkHitMip = 0;   // (V2_GROUND_DEBUG=5: the mip of the block the hit was taken on)

// -- THE SMOOTH WATER (2026-10-11, user: "find us a really good water library ... we don't have
//    to voxelize it" -> "start") ------------------------------------------------------------
// No maintained engine-free water library exists, so this is water v3's FFT ocean
// (render/oceanfft.h, the fftWater method, MIT) drawn as a CONTINUOUS surface instead of 10 cm
// columns: the still line stays the lake's sheet in the walk, and where a camera ray crosses it
// the ray is marched through the slab the waves can reach (gClip9.y either side) against the
// cascades' height -- the point whose choppy lean lands here, one fixed-point step -- and the
// crossing refined by secant. Shorter waves fade out as a pixel's footprint outgrows them, and
// the waves die down over the last gClip9.z metres of depth so a shore is calm (the surf comes
// later). Bounce rays keep the flat sheet but take the same normal. V2_SMOOTH_WATER: compiled in
// only while it is on ([\] toggles it against the v1.6 water) -- Tracer::renderSample recompiles.
#ifndef V2_SMOOTH_WATER
#define V2_SMOOTH_WATER 0
#endif
Texture2D<float4> gRipple;        // render/ripplesim.h's result: the ripples' height, dh/dx, dh/dz (gClip42) -- see rippleEta
Texture2D<float4> gOceanSlope0;   // render/oceanfft.h's out1: dh/dx, dh/dz, the Jacobian
Texture2D<float4> gOceanSlope1;
Texture2D<float4> gOceanSlope2;

// one cascade at world point p: the lean-inverted height, slopes and foam, weighted by w
// (foam by wf: whitecaps are the big waves breaking, not the chop folding). `invert`: undo the
// choppy lean (one fixed-point step) -- under a footprint of half a metre the lean is not seen
void smoothCascade(Texture2D<float4> disp, Texture2D<float4> slope, float tile, float2 p, float w, float wf,
                   bool invert, inout float eta, inout float2 sl, inout float foam)
{
    if (w <= 0.0f) return;
    float2 q = p;
    if (invert) q -= disp.SampleLevel(gOceanSamp, p / tile, 0.0f).xz;   // the surface point that leans over p
    const float4 b = disp.SampleLevel(gOceanSamp, q / tile, 0.0f);
    const float4 s = slope.SampleLevel(gOceanSamp, q / tile, 0.0f);
    eta += w * b.y;
    sl += w * s.xy;
    foam += wf * b.w;
}

// a wave much shorter than the footprint is gone: the chop (0.2..1.5 m) by ~0.3 m, the
// body (1.5..8 m) by ~2.5 m; the swell is always there
float smoothW1(float fp) { return 1.0f - smoothstep(0.6f, 2.5f, fp); }
float smoothW2(float fp) { return 1.0f - smoothstep(0.08f, 0.35f, fp); }

// the cascades' tiles: WaveWorks' own (gClip34) when it fills them, else our FFT's
float smoothTile(int c)
{
    if (gClip34.w > 0.5f) return c == 0 ? gClip34.x : c == 1 ? gClip34.y : gClip34.z;
    return c == 0 ? kOceanTile0 : c == 1 ? kOceanTile1 : kOceanTile2;
}

// THE WATER'S HEIGHT over its still line at local point pl (m), seen with a footprint of fp metres
float smoothEta(float2 pl, float fp, out float2 sl, out float foam)
{
    const float2 p = pl + gClip10.xy;
    float eta = 0.0f;
    sl = float2(0.0f);
    foam = 0.0f;
    const float w1 = smoothW1(fp), w2 = smoothW2(fp);
    const bool inv = fp < 0.5f;
    smoothCascade(gOceanDisp0, gOceanSlope0, smoothTile(0), p, 1.0f, 1.0f, inv, eta, sl, foam);
    smoothCascade(gOceanDisp1, gOceanSlope1, smoothTile(1), p, w1, w1, inv, eta, sl, foam);
    smoothCascade(gOceanDisp2, gOceanSlope2, smoothTile(2), p, w2, 0.0f, inv, eta, sl, foam);
    return eta;
}

// ...AND THE HEIGHT ALONE, for the march (2026-10-11 perf pass, "runs terrible"): no slope
// texture, no foam -- a step is 3..6 fetches, not 9
float smoothCascadeH(Texture2D<float4> disp, float tile, float2 p, float w, bool invert)
{
    if (w <= 0.0f) return 0.0f;
    float2 q = p;
    if (invert) q -= disp.SampleLevel(gOceanSamp, p / tile, 0.0f).xz;
    return w * disp.SampleLevel(gOceanSamp, q / tile, 0.0f).y;
}
float smoothHeight(float2 pl, float fp)
{
    const float2 p = pl + gClip10.xy;
    const bool inv = fp < 0.5f;
    return smoothCascadeH(gOceanDisp0, smoothTile(0), p, 1.0f, inv) + smoothCascadeH(gOceanDisp1, smoothTile(1), p, smoothW1(fp), inv) +
           smoothCascadeH(gOceanDisp2, smoothTile(2), p, smoothW2(fp), inv);
}

// how much of the waves' height a column `depthM` deep carries
float smoothShoal(float depthM) { return saturate(depthM / max(gClip9.z, 0.01f)); }

// ---------------------------------------------------------------------------------------------------------------------
// THE SHORE'S SURF, THE RIVERS' FLOW AND THE BOAT'S WAKE (user 2026-11-15, after naturallevel.dev's water: "finish the
// shore surf... then floating and a boat with a wake.... bring rivers"). All three ride on the smooth water above: the
// lake's cascades stay what they were in open water, and these are added where they belong --
//  * SURF: the waves that come in from the open water to every shore, read off the BED (the water's depth here, level 3's
//    0.8 m columns, bilinear): their phase is the integral of the local wavenumber up the depth (shallow water's
//    k = w / sqrt(g d), deep water's w^2 / g), so the crests lie along the depth contours -- refraction for free -- and
//    bunch up as they come in; their height grows by Green's law (d^-1/4) until it is 0.78 of the depth, where they
//    BREAK: the crest sharpens into a plunging lip and then runs on as a bore (a sawtooth, its face toward the shore)
//    with foam on its face and a trail of it behind. Over the last metres of dry beach the swash runs up and back
//    (groundHit, surfSwash). gClip37 = (on, the waves' height off the shore m, their period s, the run-up reach m).
//  * RIVERS: tools/osm_rivers.py's segments (ClipGround::loadRivers, gClip35/36 -- the roads' layout): the nearest one
//    under a point says which way and how fast the water runs. A river carries no lake waves; its ripples and foam are
//    the chop's own slopes ADVECTED along the flow (the flow-map method: two copies half a period apart, cross-faded),
//    white where it runs fast or steep (flags 2: rapids).
//  * THE WAKE: the boat's trail (gWake, newest first: local x, z, metres behind the bow, speed m/s; gClip38.x of them;
//    gClip39 the bow, heading, length): a Kelvin wake -- the two arms at 19.47 degrees either side of the track with
//    their divergent crests, the transverse waves between them (k = g / U^2), and the churned white strip behind.
// ---------------------------------------------------------------------------------------------------------------------
Texture2D<float4> gRiverSeg;
Texture2D<uint2> gRiverCell;
Texture2D<uint> gRiverIdx;

// a column's water in metres (gTexWater's bits -- it is declared further down this file)
float surfWaterM(uint v)
{
    if (((v >> 19) & 7u) != 7u) return 0.0f;
    return float(((v >> 22) & 1023u) | (((v >> 16) & 7u) << 10)) * gClipLevel[0].y;
}

// THE WATER'S DEPTH (m) at local pl, bilinear over level k's columns; -1 off the level
float surfDepthL(int k, float2 pl)
{
    const float4 L = gClipLevel[k];
    if (L.w < 0.5f) return -1.0f;
    const float2 g = (pl - L.xz) / L.y - 0.5f;
    if (any(g < 1.0f) || any(g > float(kClipN) - 2.0f)) return -1.0f;
    const int2 c0 = int2(floor(g));
    const float2 f = g - float2(c0);
    const int2 o = int2(gClipOff[k].xy);
    const float d00 = surfWaterM(gClipH.Load(int4((c0 + o) & (kClipN - 1), k, 0)));
    const float d10 = surfWaterM(gClipH.Load(int4((c0 + int2(1, 0) + o) & (kClipN - 1), k, 0)));
    const float d01 = surfWaterM(gClipH.Load(int4((c0 + int2(0, 1) + o) & (kClipN - 1), k, 0)));
    const float d11 = surfWaterM(gClipH.Load(int4((c0 + int2(1, 1) + o) & (kClipN - 1), k, 0)));
    return lerp(lerp(d00, d10, f.x), lerp(d01, d11, f.x), f.y);
}
static const int kSurfLevel = 3;

// the depth and its gradient (offshore: the way it deepens) at local pl; false: no surf data here
bool surfField(float2 pl, out float d, out float2 grad)
{
    grad = float2(0.0f);
    d = surfDepthL(kSurfLevel, pl);
    if (d < 0.0f) return false;
    const float e = 2.4f;   // (two of level 3's columns: the 10 cm steps of the depth do not turn the gradient)
    const float dx0 = surfDepthL(kSurfLevel, pl - float2(e, 0.0f)), dx1 = surfDepthL(kSurfLevel, pl + float2(e, 0.0f));
    const float dz0 = surfDepthL(kSurfLevel, pl - float2(0.0f, e)), dz1 = surfDepthL(kSurfLevel, pl + float2(0.0f, e));
    if (min(min(dx0, dx1), min(dz0, dz1)) < 0.0f) return false;
    grad = float2(dx1 - dx0, dz1 - dz0) / (2.0f * e);
    return true;
}

float surfOmega() { return 6.2831853f / max(gClip37.z, 0.5f); }
float surfReachM() { const float T = max(gClip37.z, 0.5f); return 0.5f * 9.81f * T * T / 6.2831853f; }   // half the deep wavelength

// THE SURF'S PHASE a column `d` deep on a bed sloping `beta`: (radians from the shore -- the integral of k up the depth)
// and the local wavenumber
float surfPhase(float d, float beta, out float kLoc)
{
    const float w = surfOmega(), g = 9.81f;
    const float dc = g / (w * w);   // where shallow water's k meets deep water's
    const float dd = max(d, 0.0f);
    kLoc = dd < dc ? w / sqrt(g * max(dd, 0.02f)) : w * w / g;
    const float F = dd < dc ? 2.0f * w * sqrt(dd / g) : 2.0f * w * sqrt(dc / g) + (w * w / g) * (dd - dc);
    return F / beta;
}

// ONE SURF WAVE's height over the still line at world point pw, d deep, the bed's gradient grad -- and (out) its slope
// and foam. 0 with no surf.
float surfWave(float2 pw, float d, float2 grad, out float2 sl, out float foam)
{
    sl = float2(0.0f);
    foam = 0.0f;
    if (gClip37.x < 0.5f || d <= 0.01f) return 0.0f;
    const float reach = surfReachM();
    const float fadeIn = 1.0f - smoothstep(0.55f * reach, reach, d);
    if (fadeIn <= 0.0f) return 0.0f;
    const float gl = length(grad);
    // ONLY WHERE THE BED SLOPES UP TO A SHORE (the first shot, 11-15: a flat delta's shallows were all breaking, all foam,
    // their crests scrambled by a gradient that was only noise): waves that cross a wide flat shallow broke at its edge
    // and are spent -- a bed flatter than ~3% takes no surf
    const float onSlope = smoothstep(0.03f, 0.08f, gl);
    if (onSlope <= 0.0f) return 0.0f;
    const float beta = clamp(gl, 0.03f, 0.6f);
    const float2 off = gl > 1e-4f ? grad / gl : float2(1.0f, 0.0f);   // the way out to the open water
    float kLoc;
    const float psi = surfPhase(d, beta, kLoc);
    // SHORT CRESTS: the phase wanders along the shore (no two waves the same) and the sets come and go
    const float jit = 2.4f * wNoise2(pw * 0.021f) + 1.1f * wNoise2(pw * 0.063f + float2(3.1f, 7.7f));
    const float t = gParams.waterTime;
    const float th = psi + surfOmega() * t + jit;
    const float set = 0.55f + 0.45f * sin(surfOmega() * t / 7.3f + 1.7f * wNoise2(pw * 0.011f + 5.0f));
    // ITS HEIGHT: Green's law in from where it first feels the bed (the reach), to the breaking limit
    const float H0 = gClip37.y * set * fadeIn * onSlope;
    const float H1 = H0 * clamp(pow(0.5f * reach / max(d, 0.03f), 0.25f), 1.0f, 2.2f);
    const float lim = 0.78f * d;
    const float r = H1 / max(lim, 1e-3f);
    const float H = min(H1, lim);
    const float broken = smoothstep(0.85f, 1.05f, r);
    // the unbroken wave: a crest that sharpens as it nears breaking (its trough flat and long)
    const float p = lerp(1.2f, 6.0f, saturate(r));
    const float mean = 0.5f * rsqrt(p);
    const float c = 0.5f + 0.5f * cos(th);
    const float cE = 0.5f + 0.5f * cos(th + 0.05f);
    const float etaU = pow(c, p) - mean;
    const float dU = (pow(cE, p) - pow(c, p)) / 0.05f;
    // the broken one: a bore -- a sudden rise at its face (toward the shore), then a long fall behind it
    const float fr = frac(th / 6.2831853f);
    const float saw = (1.0f - fr) * smoothstep(0.0f, 0.04f, fr);
    const float etaB = pow(saw, 1.4f) - 0.42f;
    const float dB = -1.4f * pow(max(saw, 1e-3f), 0.4f) / 6.2831853f;
    const float eta = H * lerp(etaU, etaB, broken);
    const float dEta = H * lerp(dU, dB, broken);   // d eta / d theta
    sl = dEta * kLoc * off;   // theta grows offshore at kLoc a metre
    // FOAM: the plunging lip as it breaks, the bore's white face and the trail it leaves, the lace that stays
    const float lip = smoothstep(0.8f, 1.0f, r) * (1.0f - broken) * pow(c, 10.0f);
    const float face = broken * pow(saw, 7.0f);   // (the white of a bore is its face and a band behind it, not the whole bore)
    const float lace = broken * smoothstep(0.6f, 0.2f, d) * 0.35f * smoothstep(0.45f, 0.75f, wNoise2(pw * 0.9f + float2(0.0f, t * 0.3f)));
    foam = saturate((lip + face + lace) * smoothstep(0.02f, 0.12f, H));
    return eta;
}

// THE SWASH on a DRY beach column at local pl, its top ytop (local m): how wet (0..1: the film and the wet sand) and the
// white edge of the run-up, from the water within ~2.4 m (level 3's columns round it). false: not by any surf
bool surfSwash(float2 pl, float ytop, out float wet, out float edge)
{
    wet = 0.0f;
    edge = 0.0f;
    if (gClip37.x < 0.5f) return false;
    const float4 L = gClipLevel[kSurfLevel];
    if (L.w < 0.5f) return false;
    // ...ORGANIC, NOT IN SQUARES (user 2026-11-18, the white run-up on the sand in 0.8 m blocks: "the foam in the water
    // touching the sand are square shaped instead of more organic"): the water was found by five lookups of level 3's
    // 0.8 m columns, so the swash came on and off along that grid's lines. Now each lookup is pushed about by a noise field
    // (the grid's edges no longer line up), nine of them (the middle and a ring at 1.2 and 2.4 m), and the swash fades
    // with how near the nearest wet one is -- frayed by noise -- instead of stopping at a cell's edge
    const float2 pw = pl + gClip10.xy;
    const float2 warp = 1.3f * (float2(wNoise2(pw * 0.85f), wNoise2(pw * 0.85f + float2(17.3f, 4.1f))) - 0.5f);
    float line = -1.0e9f, nearW = 0.0f;
    [unroll]
    for (int s = 0; s < 9; ++s)
    {
        const float ang = 0.7853982f * float(s - 1);
        const float rad = s == 0 ? 0.0f : (s & 1) ? 2.4f : 1.2f;
        const float2 off = s == 0 ? float2(0.0f) : rad * float2(cos(ang), sin(ang));
        const float2 q = pl + off + warp;
        const int2 col = (int2(floor((q - L.xz) / L.y)) + int2(gClipOff[kSurfLevel].xy)) & (kClipN - 1);
        const uint hv = gClipH.Load(int4(col, kSurfLevel, 0));
        const float wm = surfWaterM(hv);
        if (wm > 0.0f)
        {
            line = max(line, gClip0.x + float(hv & 0xFFFFu) * gClipLevel[0].y + wm);
            nearW = max(nearW, 1.0f - rad / 3.2f);
        }
    }
    const float h = ytop - line;   // how far over the still line
    const float R = gClip37.w;
    if (line < -1.0e8f || h < -0.05f || h > R) return false;
    const float fade = smoothstep(0.08f, 0.5f, nearW + 0.3f * (wNoise2(pw * 1.7f + float2(2.3f, 9.1f)) - 0.5f));
    const float jit = 2.4f * wNoise2(pw * 0.021f) + 1.1f * wNoise2(pw * 0.063f + float2(3.1f, 7.7f));
    const float t = gParams.waterTime;
    const float set = 0.55f + 0.45f * sin(surfOmega() * t / 7.3f + 1.7f * wNoise2(pw * 0.011f + 5.0f));
    // the run-up's front: up the beach after each wave breaks at the shore (phase 0), back down slower
    const float ph = frac((surfOmega() * t + jit) / 6.2831853f);
    const float up = ph < 0.35f ? sin(ph / 0.35f * 1.5707963f) : cos((ph - 0.35f) / 0.65f * 1.5707963f);
    const float front = R * set * saturate(up);
    wet = h < front ? 1.0f : saturate(1.0f - (h - front) / max(0.6f * R, 0.05f)) * 0.6f;   // the film, the darkened sand
    edge = ph < 0.4f ? saturate(1.0f - abs(h - front) / 0.06f) * saturate(up * 1.5f) : 0.0f;
    wet *= fade;
    edge *= fade;
    return true;
}

// THE RIVER at world point w: (velocity x, z m/s, 1 at its middle .. 0 at its bank, flags); 0 none
float4 riverFlow(float2 w)
{
    if (gClip35.w < 0.5f) return float4(0.0f);
    const int2 c = int2(floor((w - gClip35.xy) / gClip35.z));
    if (c.x < 0 || c.y < 0 || c.x >= int(gClip36.x) || c.y >= int(gClip36.y)) return float4(0.0f);
    const uint2 sc = gRiverCell.Load(int3(c, 0));
    const uint n = min(sc.y, 48u);
    float bestD = 1e9f;
    float4 bestA = float4(0.0f), bestB = float4(0.0f);
    for (uint k = 0u; k < n; ++k)
    {
        const uint ii = sc.x + k;
        const uint s = gRiverIdx.Load(int3(int(ii % 4096u), int(ii / 4096u), 0));
        const float4 a = gRiverSeg.Load(int3(int((2u * s) % 2048u), int((2u * s) / 2048u), 0));
        const float4 b = gRiverSeg.Load(int3(int((2u * s + 1u) % 2048u), int((2u * s + 1u) / 2048u), 0));
        const float2 dd = a.zw - a.xy;
        const float l2 = max(dot(dd, dd), 1e-6f);
        const float tt = saturate(dot(w - a.xy, dd) / l2);
        const float dist = length(w - (a.xy + dd * tt));
        if (dist > b.x + 1.0f || dist >= bestD) continue;
        bestD = dist;
        bestA = a;
        bestB = b;
    }
    if (bestD > 1e8f || bestB.y <= 0.0f) return float4(0.0f);
    const float2 dir = normalize(bestA.zw - bestA.xy);
    const float mid = 1.0f - saturate(bestD / max(bestB.x, 0.5f));
    return float4(dir * bestB.y * (0.33f + 0.67f * sqrt(mid)), mid, bestB.z);
}

// THE WAKE's height at local pl (and its slope, its foam); 0 away from the boat
// A PLANE'S WASH (user 2026-11-20: "when a plane flys right above water.... it creates foam and ripples in the water"):
// gClip38.y 1 -- the trail is a jet's (or a helicopter's) ground track, gWake[i].w the wash's strength there (0..1, faded by
// the host with height, speed and age), gClip39.w the wingspan. Under it: a white band of spray that widens and frays
// behind, the water pressed down beneath the plane, and ripples running out sideways from the track
float washEta(float2 pl, out float foam)
{
    foam = 0.0f;
    const int n = int(gClip38.x);
    if (n < 2) return 0.0f;
    float best = 1e9f, sb = 0.0f, I = 0.0f;
    for (int i = 0; i < n - 1; ++i)
    {
        const float4 a = gWake[i], b = gWake[i + 1];
        const float2 dd = b.xy - a.xy;
        const float l2 = dot(dd, dd);
        if (l2 < 1e-6f) continue;
        const float tt = saturate(dot(pl - a.xy, dd) / l2);
        const float dist = length(pl - (a.xy + dd * tt));
        if (dist < best)
        {
            best = dist;
            sb = lerp(a.z, b.z, tt);
            I = lerp(a.w, b.w, tt);
        }
    }
    if (I < 0.01f) return 0.0f;
    const float2 pw = pl + gClip10.xy;
    const float tW = gParams.waterTime;
    const float halfW = 0.5f * gClip39.w * (1.0f + sb / 70.0f);   // (the blast spreading as it falls behind)
    const float jag = halfW * 0.35f * (2.0f * wNoise2(pw * 0.25f + float2(tW * 0.2f, 1.3f)) - 1.0f);
    const float band = smoothstep(halfW + jag, 0.35f * (halfW + jag), best);
    const float spray = smoothstep(0.30f, 0.70f, wNoise2(pw * 1.1f + float2(tW * 0.6f, -tW * 0.4f)));
    const float lace = smoothstep(0.35f, 0.80f, wNoise2(pw * 0.6f + float2(-tW * 0.3f, tW * 0.5f)));
    foam = saturate(1.3f * I * band * exp(-sb / 120.0f) * (0.35f + 0.65f * max(spray, lace)));
    // the ripples: rings running out from the track, fading with distance off it and behind the plane
    const float rip = cos(1.4f * best - 5.0f * tW) * exp(-best / (3.0f * halfW + 4.0f)) * exp(-sb / 90.0f);
    const float dip = -0.25f * band * exp(-sb / 10.0f);   // (pressed down right under it)
    return I * (0.10f * rip + dip);
}

float wakeEta(float2 pl, out float foam)
{
    foam = 0.0f;
    if (gClip38.y > 0.5f) return washEta(pl, foam);   // (a plane's wash, not a boat's wake -- washEta)
    const int n = int(gClip38.x);
    if (n < 2) return 0.0f;
    // THE BOW WAVE (user 2026-11-20: "theres no foam in front of the boat... I want you to improve the foam look in front
    // and sides of the boat"): everything below is measured BEHIND the bow (sb), so ahead of the stem nothing was ever white,
    // and the bow's white water rode the wake's arms -- which start inside the hull, so it showed only metres back. Here, in
    // the bow's own frame (gClip39: the stem, the heading, the hull's length; the speed the trail's first point's): a
    // crescent of white water heaped just ahead of the stem, wider and further out the faster it goes, and running back
    // from it along both shoulders, hugging the hull as it widens to its beam over the first third -- ragged and tufted
    // with the water's own noise, so no edge of it is a line
    float bowFoam = 0.0f, bowEta = 0.0f;
    {
        const float U0 = gWake[0].w;
        const float hullL0 = max(gClip39.w, 2.0f);
        const float2 fw = float2(sin(gClip39.z), cos(gClip39.z));
        const float2 dv = pl - gClip39.xy;
        const float along = dot(dv, fw), across = abs(dv.x * fw.y - dv.y * fw.x);
        if (U0 > 0.6f && along > -0.55f * hullL0 && along < 4.0f && across < 0.6f * hullL0)
        {
            const float2 pwB = pl + gClip10.xy;
            const float tB = gParams.waterTime;
            const float rag = 2.0f * wNoise2(pwB * 1.9f + float2(tB * 0.45f, -tB * 0.2f)) - 1.0f;
            const float tuftB = smoothstep(0.28f, 0.7f, wNoise2(pwB * 3.3f + float2(-tB * 0.5f, tB * 0.3f)));
            const float sp = smoothstep(0.6f, 3.0f, U0);
            const float halfB = max(hullL0 * 0.2f, 0.8f);                  // (the hull's half beam, as below)
            // the hull's half width at `along` behind the stem: nothing at the stem, its beam a third of the way back
            const float hw = halfB * sqrt(saturate(-along / (0.33f * hullL0)));
            // 1. ahead of the stem: a heap of white a little in front, as wide as the bow is blunt, further out with speed
            const float reach = 0.45f + 0.09f * min(U0, 10.0f);
            const float aheadBand = smoothstep(-0.1f, 0.15f, along) * smoothstep(reach * (1.0f + 0.35f * rag), 0.1f, along);
            const float aheadW = smoothstep(0.55f * halfB + 0.25f * reach, 0.05f, across);
            // 2. the shoulders: a band just off the hull's side, from the stem back over the first half, thinning as it goes
            const float band = 0.35f + 0.06f * min(U0, 10.0f);
            const float off = across - hw;
            const float shoulder = smoothstep(-0.12f, 0.08f, off) * smoothstep(band * (1.0f + 0.4f * rag), 0.05f, off) *
                                   smoothstep(-0.55f * hullL0, -0.2f * hullL0, along) * step(along, 0.05f);
            bowFoam = saturate(1.4f * aheadBand * aheadW + 1.1f * shoulder) * (0.45f + 0.55f * tuftB) * sp;
            bowEta = 0.05f * min(U0, 6.0f) / 6.0f * aheadBand * aheadW;   // (the water heaped at the stem)
        }
    }
    // the nearest stretch of the trail
    float best = 1e9f, sb = 0.0f, y = 0.0f, U = 0.0f;
    for (int i = 0; i < n - 1; ++i)
    {
        const float4 a = gWake[i], b = gWake[i + 1];
        const float2 dd = b.xy - a.xy;
        const float l2 = dot(dd, dd);
        if (l2 < 1e-6f) continue;
        const float tt = saturate(dot(pl - a.xy, dd) / l2);
        const float2 q = a.xy + dd * tt;
        const float dist = length(pl - q);
        if (dist < best)
        {
            best = dist;
            sb = lerp(a.z, b.z, tt);
            U = lerp(a.w, b.w, tt);
            y = dist;
        }
    }
    if (sb <= 0.0f || U < 0.5f) { foam = bowFoam; return bowEta; }   // (ahead of the stem: the bow wave alone)
    const float g = 9.81f;
    const float arm = 0.354f * sb;   // tan(19.47 degrees)
    // (the waves' length off a speed of at most 6 m/s: a planing runabout's wake is the short, steep waves its hull
    //  throws, not the 100 m swells k = g / U^2 gives at 15 m/s)
    const float Uk = min(U, 6.0f);
    const float k0 = g / (Uk * Uk);
    const float kd = k0 * 1.5f;      // the cusp's divergent waves (1 / cos^2 35 degrees)
    const float fall = exp(-sb / (12.0f + 1.8f * U)) * rsqrt(1.0f + sb / 6.0f);
    // ...GROWN FROM THE STEM, not switched on at it (user 2026-11-16, a shot: "the boat foam is still cut off at the front
    // causing a straight line"): sb is measured from the BOW (publishWake's first point) and everything ahead of it reads
    // sb = 0 and returns, so whatever the wake was at sb just past 0 stood as a ruled line square across the bow -- the
    // transverse waves (cos 0 = full height) and the churn. Now the heights rise over the first half hull
    const float hullL = max(gClip39.w, 2.0f);
    const float A = min(0.06f * U * U / g * 9.0f, 0.3f) * fall * smoothstep(0.0f, 0.5f * hullL, sb);
    // the arms: a packet of crests along each, swept back
    const float w = 0.6f + 0.12f * sb;
    const float onArm = exp(-pow((y - arm) / w, 2.0f));
    const float eta1 = onArm * cos(kd * (0.816f * sb + 0.577f * y));
    // the transverse waves between the arms, weaker
    const float inside = smoothstep(arm + w, arm - w, y);
    const float eta2 = 0.45f * inside * cos(k0 * sb);
    // the churned strip behind the hull, and the bow's white water down the first few metres of each arm
    // ...NOT A RULED LINE (user 2026-11-16: "the wakes in the front of the boat theres a straight line. make it look more
    // organic. the foam I mean is a straight line"): the bow's white water was the arm's own Gaussian -- a band of even
    // width laid exactly along the 19.47 degree line, a crisp V. Now the line it follows wanders (two octaves of noise in
    // the world, drifting with the water's clock), its width breathes, it is brightest on the divergent crests (so it
    // feathers into chevrons along the arm) and breaks into tufts between them, and its reach down the arm and the churn's
    // edge are ragged too. The heights above are untouched: only where the foam lies
    const float2 pw = pl + gClip10.xy;
    const float tW = gParams.waterTime;
    const float wob = 2.0f * wNoise2(pw * 0.45f + float2(tW * 0.12f, -tW * 0.07f)) - 1.0f;
    const float wob2 = 2.0f * wNoise2(pw * 1.7f - float2(tW * 0.3f, tW * 0.05f)) - 1.0f;
    const float yA = y + w * (0.6f * wob + 0.3f * wob2);
    const float wF = w * (0.5f + 0.6f * wNoise2(pw * 0.8f + float2(3.1f, 7.7f)));
    const float armF = exp(-pow((yA - arm) / wF, 2.0f));
    const float crest = smoothstep(0.15f, 0.85f, 0.5f + 0.5f * cos(kd * (0.816f * sb + 0.577f * y)));
    const float tuft = smoothstep(0.32f, 0.75f, wNoise2(pw * 2.4f + float2(tW * 0.25f, tW * 0.1f)));
    // (MORE OF IT -- user 2026-11-18: "can you add more foam to the front of the boat and to the sides": the bow's white
    //  water runs ~10-18 m down each arm (was 6-12), fuller between the crests, and see THE HULL'S SIDES below)
    const float bowLen = 10.0f + 8.0f * wNoise2(pw * 0.3f + float2(11.0f, 5.0f));
    const float beam0 = max(gClip39.w * 0.2f, 0.8f) * (1.0f + sb / 25.0f);
    // (only out on the arm, never the middle of the trail: near the bow the arm is so close to the line that its band
    //  covered the trail too, and the first 10 m of the strip were white from side to side)
    const float bow = armF * smoothstep(0.4f * beam0, 1.2f * beam0, y) * smoothstep(bowLen, 0.0f, sb) *
                      (0.5f + 0.5f * max(crest * (0.5f + 0.5f * tuft), tuft)) * smoothstep(1.5f, 4.0f, U);
    // THE HULL'S SIDES (same ask): the water the hull shoulders aside, white along both flanks from just behind the stem to
    // past the transom -- a band hugging the hull (0.35..1.5 of its half beam out), in tufts that drift with the water,
    // more the faster it goes; its ends ragged so it never starts or stops on a line
    const float sideBand = smoothstep(0.3f * beam0, 0.55f * beam0, y) * smoothstep(1.6f * beam0, 0.95f * beam0, y);
    const float sideJag = 0.1f * hullL * (2.0f * wNoise2(pw * 1.6f + float2(tW * 0.3f, 1.7f)) - 1.0f);
    const float alongHull = smoothstep(0.0f, 0.1f * hullL, sb + sideJag) * smoothstep(1.35f * hullL, 0.85f * hullL, sb + sideJag);
    const float sideTuft = smoothstep(0.25f, 0.65f, wNoise2(pw * 3.1f + float2(-tW * 0.4f, tW * 0.15f)));
    const float side = sideBand * alongHull * (0.4f + 0.6f * sideTuft) * smoothstep(1.0f, 3.5f, U);
    // THE CHURNED STRIP BEHIND THE HULL, the same way (the straight line was this too: a band of one width centred on the
    // trail, solid white across -- seen from the helm, a ruled stripe down the middle of the lake). Its middle wanders a
    // third of its width either side, its edges fray, and inside it the white comes and goes in boils that drift with the
    // water -- solid only under the transom, opening into patches of white over green as it spreads behind
    // ...FROM THE STERN, NOT THE BOW (2026-11-16, the shot above: this strip and its solid white were measured from the
    // bow, so a solid sheet stood out either side of the stem and stopped dead on the line across it). sbS is metres behind
    // the TRANSOM; the strip fades in under the hull's last quarter, its start ragged, so no edge of it is ever a line
    const float sbS = sb - hullL;
    const float wander = 2.0f * wNoise2(pw * 0.16f + float2(tW * 0.05f, -tW * 0.04f)) - 1.0f;
    const float yC = abs(y + 0.35f * beam0 * wander * smoothstep(0.0f, 6.0f, max(sbS, 0.0f)));
    const float beam = beam0 * (0.7f + 0.6f * wNoise2(pw * 0.9f + float2(tW * 0.15f, 0.0f)));
    const float startJag = 0.15f * hullL * (2.0f * wNoise2(pw * 1.1f + float2(tW * 0.2f, 3.3f)) - 1.0f);
    const float churnIn = smoothstep(-0.25f * hullL, 0.05f * hullL, sbS + startJag);
    const float churnMask = smoothstep(beam, 0.3f * beam, yC) * exp(-max(sbS, 0.0f) / (10.0f + 2.5f * U)) * churnIn;
    const float boil = 0.6f * wNoise2(pw * 0.85f + float2(tW * 0.35f, tW * 0.12f)) + 0.4f * wNoise2(pw * 2.3f - float2(tW * 0.2f, tW * 0.45f));
    const float solid = smoothstep(2.5f, 0.3f, max(sbS, 0.0f));   // (under the transom: all white)
    // (the boils' edges SHARP -- a soft ramp of the noise, through the foam's own cell threshold, filled the strip solid
    //  again: a measured 2026-11-16 shot from the helm still showed the ruled band. About half the strip is a boil)
    const float churn = churnMask * lerp(0.12f + 0.88f * smoothstep(0.47f, 0.58f, boil), 1.0f, solid);
    const float lace = smoothstep(0.35f, 0.7f, wNoise2(pw * 1.3f + float2(tW * 0.2f, 0.0f)));
    // (the lace along the arms faded in from the stem too, raggedly -- at sb = 0 the arm lies on the trail's own line and its
    //  lace stopped square across the bow like the rest did)
    const float stemIn = smoothstep(0.0f, 0.15f * hullL + 1.5f * wNoise2(pw * 1.4f + float2(5.0f, tW * 0.3f)), sb);
    foam = saturate(churn * (0.5f + 0.5f * lace) + 1.25f * bow + 0.85f * side +
                    armF * 0.35f * lace * fall * smoothstep(3.0f, 6.0f, U) * stemIn + bowFoam);
    return A * (eta1 + eta2) - 0.08f * churnMask * min(U, 6.0f) / 6.0f + bowEta;
}

// THE POND'S RIPPLES at WORLD point pw (render/ripplesim.h -- Crest's dynamic waves): their height (m) and slope, faded to
// nothing over the window's last 2 m. The texture is toroidal: texel = world cell mod N, so the wrap sampler reads it
// straight from the world position
float rippleEta(float2 pw, out float2 sl)
{
    sl = float2(0.0f, 0.0f);
    if (gClip42.w < 1.0f)
        return 0.0f;
    const float side = gClip42.z * gClip42.w;
    const float2 e = pw - gClip42.xy;
    const float edge = min(min(e.x, e.y), min(side - e.x, side - e.y));
    if (edge <= 0.0f)
        return 0.0f;
    const float k = saturate(edge / 2.0f);
    const float4 r = gRipple.SampleLevel(gOceanSamp, pw / side, 0.0f);
    sl = k * r.yz;
    return k * r.x;
}

// A WATER COLUMN'S EXTRA HEIGHT (surf + wake) at local pl, for the camera's march -- the surf off the entry's depth and
// gradient carried in a straight line (gSurfLin), so a step costs no texel reads
struct SurfLin { float on; float d0; float2 p0; float2 grad; };
static SurfLin gSurfLin;
float surfExtraHeight(float2 pl)
{
    float h = 0.0f, f;
    float2 sl;
    if (gSurfLin.on > 0.5f)
    {
        const float d = max(gSurfLin.d0 + dot(gSurfLin.grad, pl - gSurfLin.p0), 0.0f);
        h += surfWave(pl + gClip10.xy, d, gSurfLin.grad, sl, f);
    }
    if (gClip39.w > 0.0f && dot(pl - gClip39.xy, pl - gClip39.xy) < 200.0f * 200.0f) h += wakeEta(pl, f);
    if (gClip42.w > 0.5f) h += rippleEta(pl + gClip10.xy, sl);   // (the pond's ripples -- rippleEta)
    return h;
}
// ...and how far either side of the still line it can reach (the march's slab)
float surfExtraReach(float d0)
{
    float a = 0.0f;
    if (gSurfLin.on > 0.5f) a += min(2.2f * gClip37.y, 0.78f * max(d0, 0.0f) + 0.05f) + 0.05f;
    if (gClip39.w > 0.0f) a += 0.5f;
    if (gClip42.w > 0.5f) a += 0.12f;   // (the ripples -- rippleEta)
    return a;
}

// THE CAMERA RAY AGAINST THE WAVES over a still line at world y Sw, the water depthM deep
// there: the first crossing of y(t) = Sw + shoal * eta(t) inside the slab, from no nearer than
// tLo (m). A TROUGH NEVER GOES UNDER THE BED (2026-10-11, user: "there is a dark artifact in the
// water while flying over it"): over shallows seen from high up -- where the walk answers at a
// coarse mip and the depth is the block's -- a full-height trough dipped below the sand, and
// that point was shaded as buried ground in its own shadow: dark blots by the shore. false:
// it never crosses there (a ray leaving a crest down into the water) -- the walk goes on.
float smoothF(float3 o, float3 d, float t, float Sw, float shoal, float floorM, float cone)
{
    const float2 q = o.xz + d.xz * t;
    return (o.y + d.y * t) - (Sw + max(shoal * smoothHeight(q, t * cone) + surfExtraHeight(q), floorM));
}
bool smoothWaterHit(float3 o, float3 d, float Sw, float shoal, float depthM, float tLo, float cone, out float tw)
{
    tw = 0.0f;
    // TWICE THE SIGNIFICANT HEIGHT EITHER SIDE (user 2026-10-14: "theres still square artifacts in the water", "remove
    // this torqious artifact"): gClip9.y is the sea's significant height, a statistic -- the cascades' troughs and
    // crests go past it, and a ray that met no crossing inside the old slab fell through into the water with no surface:
    // the sunlit sand under it, turquoise blots shaped like the troughs, wherever this march runs
    const float A = 2.0f * gClip9.y * shoal + 0.01f + surfExtraReach(depthM);
    const float floorM = 0.05f - depthM;   // the surface stays 5 cm over the bed
    const float dy = abs(d.y) < 1e-5f ? -1e-5f : d.y;
    float t0 = (Sw + A - o.y) / dy, t1 = (Sw - A - o.y) / dy;
    if (t0 > t1) { const float x = t0; t0 = t1; t1 = x; }
    const bool fromTop = tLo <= t0;   // the ray came in over the slab (not from inside it)
    t0 = max(t0, tLo);
    if (t1 <= t0) return false;
    const int n = clamp(int(ceil((t1 - t0) / max(0.15f, 0.5f * t0 * cone))), 2, int(gClip9.w));
    const float dt = (t1 - t0) / float(n);
    // ONE CALL OF smoothF, NOT THREE (user 2026-11-17: "investiage why the trace shader got 5x slower to compile"): the
    // first sample, the march and the two refining steps each called it, and DXIL inlines every call -- smoothF carries
    // the waves' height, the surf and the boat's wake (a 24-segment loop), and this whole function is itself inlined into
    // every traceGround (camera, bounce, shadow): nine copies of the wake. Now one loop asks it once a turn, and a phase
    // says what the answer was for -- the same samples, in the same order, as before.
    float ta = t0, fa = 0.0f;
    float a = 0.0f, b = 0.0f, va = 0.0f, vb = 0.0f;
    int phase = 0, i = 0, j = 0;   // phase 0: the first sample, 1: marching, 2: refining a crossing
    float tq = t0;
    [loop]
    for (int it = 0; it < n + 4; ++it)
    {
        const float f = smoothF(o, d, tq, Sw, shoal, floorM, cone);
        if (phase == 0)
        {
            fa = f;
            phase = 1;
            i = 1;
            tq = t0 + dt;
            continue;
        }
        if (phase == 1)
        {
            if ((f >= 0.0f) != (fa >= 0.0f))
            {
                a = ta; b = tq; va = fa; vb = f;
                phase = 2;
                j = 0;
                tq = a + (b - a) * va / (va - vb);
                continue;
            }
            ta = tq;
            fa = f;
            if (++i > n) break;
            tq = t0 + dt * float(i);
            continue;
        }
        if ((f >= 0.0f) == (va >= 0.0f)) { a = tq; va = f; }
        else { b = tq; vb = f; }
        if (++j >= 2)
        {
            tw = a + (b - a) * va / (va - vb);
            return true;
        }
        tq = a + (b - a) * va / (va - vb);
    }
    // ...AND STILL NONE, COMING DOWN FROM OVER IT: the waves passed even that -- the surface is put at the slab's far side
    // (above the waves all the way) or its near side (under a crest from the start), never a hole into the water. A ray
    // that began INSIDE the slab under a crest is leaving it down into the water: nothing, as before.
    if (d.y < 0.0f)
    {
        if (fa >= 0.0f) { tw = t1; return true; }
        if (fromTop) { tw = t0; return true; }
        // (THE EYE ITSELF UNDER A CREST, over the still line -- see gEyeUnder: its ray down is in the water from the start)
        if (eyeRayFrom(o) && gEyeUnder) return false;
        // ...AND A RAY FROM ABOVE THE WATER THAT A LEVEL'S EDGE HANDED OVER INSIDE THE WAVES (user 2026-10-14: "square
        // artifacts in the water ... look for the square white edge"): the walk went on to the next, coarser level from
        // the old one's edge, and this level's march began under a crest (fa < 0, not fromTop) -- it found no crossing
        // and the ray went on through no water at all to the bare bed: a white line along every level's square edge,
        // as wide as the waves' slab is long at that slant. A ray that came from above the still line meets the
        // surface where this level takes it up.
        if (o.y > Sw) { tw = t0; return true; }
    }
    return false;
}

// THE WALK IN ONE LEVEL, the prototype's: over [tA, tB) metres, both already
// inside the level's square. true with the hit; `last` false.
// `sheets`: a LAKE'S SURFACE is a hit (the camera's and bounce rays: it is
// glass); a shadow ray goes through it to the bed, as the meshed lakes did.
bool walkClipLevel(int k, float3 o, float3 d, float tA, float tB, float cone, bool sheets, out float tHit,
                   out float3 nHit, out int2 cHit, inout uint steps)
{
    tHit = 0.0f;
    nHit = float3(0.0f, 1.0f, 0.0f);
    cHit = int2(0, 0);
    gWalkStopM = 0.0f;
    const float4 L = gClipLevel[k];
    const float inv = 1.0f / L.y;   // columns a metre
    // HEIGHTS ARE 10 cm VOXELS AT EVERY LEVEL; the walk is in this level's
    // columns, so a height is scaled into them
    const float vscale = gClipLevel[0].y * inv;
    // IN THE ALIGNED FRAME: the corner sits at gClipOff in a 2048-block of the
    // world grid, so a mip block here is a world block, wherever the slice wrapped
    const float2 off = gClipOff[k].xy;
    const float3 O = float3((o.x - L.x) * inv + off.x, (o.y - gClip0.x) * inv, (o.z - L.z) * inv + off.y);   // (y in columns too)
    const float3 D = float3(abs(d.x) < 1e-7f ? 1e-7f : d.x, abs(d.y) < 1e-7f ? -1e-7f : d.y,
                            abs(d.z) < 1e-7f ? 1e-7f : d.z);
    const float3 invD = 1.0f / D;
    float t = tA * inv;
    const float t1 = tB * inv;
    const float2 sgn = float2(D.x > 0.0f ? 1.0f : -1.0f, D.z > 0.0f ? 1.0f : -1.0f);
    // which face it came in by, for a side hit on the first column: the level's
    // own box faces, else (started inside) none -- the top
    int axis = 2;
    {
        const float2 lo = off, hi = off + float2(kClipN, kClipN);
        const float2 ta = (lo - O.xz) * invD.xz, tb = (hi - O.xz) * invD.xz;
        const float2 tn = min(ta, tb);
        if (abs(max(tn.x, tn.y) - t) < 1e-3f) axis = tn.x >= tn.y ? 0 : 1;
    }
    int level = 0;
    const float coneCells = max(cone, 1e-6f);
    // START AT THE COARSEST MIP THE RAY IS ALREADY ABOVE (2026-10-10, the Kebler
    // prototype's step 2). The walk used to begin on the columns themselves and
    // climb one mip a step: every shadow and bounce ray leaving the ground paid
    // ~11 fine steps at EVERY level it crossed -- the bulk of a 44 ms trace.
    // From the top down, the first block whose tallest column is under the ray
    // where it enters is a safe place to start; the walk descends from there.
    if (gClip5.y > 0.5f)
    {
        const float2 p0 = O.xz + D.xz * t;
        const float y0 = O.y + D.y * t;
        [loop]
        for (int m = kClipTopMip; m > 0; --m)
        {
            ++steps;
            const int2 c0 = int2(floor(p0 / float(1 << m)));
            const uint hv0 = gClipH.Load(int4(c0 & ((kClipN >> m) - 1), k, m));
            // ABOVE THE BLOCK'S TALLEST SOLID, not its tallest top (2026-10-11, the smooth water's
            // perf pass): a ray under a lake's surface was never above any block -- the water
            // counted -- so every refracted ray started on the 10 cm columns and climbed a mip a
            // step. Water does not stop a ray; the loop below still meets the sheet (crossS).
            const uint reach = gMipCanopyCls(hv0) * 210u;   // (any far forest's reach)
            const float pile = k == 0 && gWalkCamRay ? snowPileReach(vscale) : 0.0f;   // (the snow's piles stand over it -- snowPileRows)
            if (y0 > float(((hv0 >> 16) & 0x7FFFu) + reach) * vscale + 1.0f + pile)   // (the block's tallest SOLID top: bits 16..30)
            {
                // ...and a ray RISING above the whole level -- water and all -- never comes down into it
                if (m == kClipTopMip && D.y >= 0.0f && y0 > float((hv0 & 0x7FFFu) + reach) * vscale + 1.0f + pile) return false;
                level = m;
                break;
            }
        }
    }
    // (a ray in a cave's hollow walks it a column a step at the finest level -- a diagonal down a 30 m passage is ~420)
    // (every ray's, near a cave: a bounce that ran out handed on to the next level out, where the hollow is rock -- and
    //  2048, not 768, since 2026-10-26: "have the far back of the cave be visible from the entrance ... it changes
    //  instantly": a look from the mouth to the back crosses the hollow a column a step, ~1,000 of them on a diagonal;
    //  out of steps it went on at the next level out, where the hollow is rock -- the far back black until you walked
    //  close enough, then there at once)
    const int maxSteps = gClip12.z > 0.0f && k == 0 ? max(2048, int(gClip3.x)) : cone == groundConeCamera() ? 384 : int(gClip3.x);
    [loop]
    for (int i = 0; i < maxSteps; ++i)
    {
        ++steps;
        const float s = float(1 << level);
        const float2 pxz = O.xz + D.xz * t;
        const int2 c = int2(floor((pxz + sgn * 1e-3f) / s));
        const int dim = kClipN >> level;
        const float2 b0 = float2(c) * s;
        const float2 tx = (b0 + (sgn * 0.5f + 0.5f) * s - O.xz) * invD.xz;
        float tOut = min(tx.x, tx.y);
        const int ax = tx.x < tx.y ? 0 : 1;
        const bool last = tOut >= t1;
        tOut = min(tOut, t1);
        const uint hv = gClipH.Load(int4(c & (dim - 1), k, level));   // toroidal: world block -> texel
        // the solid top (a lake's BED) and the water's surface over it; a mip
        // block holds the tallest of either, both at once
        // A MIP BLOCK (ClipGround::mipOfTexel): its tallest SOLID top in bits 16..31 and its
        // tallest top, water's surface included, in 0..15 -- so a ray under a lake and over
        // its bed skips a whole block, not a column at a time (2026-10-10: 57 ms under water)
        float H = float(level == 0 ? (hv & 0xFFFFu) + gTexStrand(hv) : ((hv >> 16) & 0x7FFFu)) * vscale;
        // THE SNOW'S PILES on the finest columns (snowPileRows): the column stands to its ground plus the taller of its
        // blade and its snow -- the blade pokes out of a shallow pile, a deep one buries it
        uint pileRows = 0u;
        if (level == 0 && k == 0 && gWalkCamRay && gParams.snowOffset.w > 0.0f)
        {
            pileRows = snowPileRows(hv, (float2(c) - off + 0.5f) * L.y + float2(L.x, L.z));
            if (pileRows > 0u) H = float((hv & 0xFFFFu) + max(gTexStrand(hv), pileRows)) * vscale;
        }
        // THE FAR FOREST'S COLUMN stands only where the tree models are not drawn (gTexCanopyUp)
        if (level == 0 && gTexCanopyCol(hv))
            H += float(gTexCanopyUp(hv, (float2(c) - off + 0.5f) * L.y + float2(L.x, L.z))) * vscale;
        float S = level == 0 ? H + float(gTexWater(hv)) * vscale : float(hv & 0x7FFFu) * vscale;
        // A BLOCK WITH THE FAR FOREST IN IT (ClipGround::mipOfTexel): its tops are the ground's,
        // and its canopy's class (to 21 / 42 / 63 m) rides in bits 15 and 31. Wholly inside the
        // drawn trees' disc it IS bare ground -- no ray over the near wood pays for a canopy that
        // is not drawn there; anywhere else the class's reach is added to what it must clear.
        const uint cls = level > 0 ? gMipCanopyCls(hv) : 0u;
        bool canopyBlk = false, canopyRim = false;
        if (cls != 0u)
        {
            float R = gClip4.x > 0.0f ? gClip4.x + gClip4.w : 0.0f;
            if (gClip16.z > 0.0f && R > 0.0f) R = min(R, gClip16.w);   // (only as far as every region's models are in)
            const float2 bm = (b0 + 0.5f * s - off) * L.y + float2(L.x, L.z) - gClip4.yz;
            const float dist = length(bm), halfD = 0.7072f * s * L.y;   // the block's middle from the eye; its half-diagonal
            // (a region is drawn when its middle is within R, so every point within R - 181 m is in a drawn one)
            canopyBlk = !(R > 0.0f && dist + halfD <= R - 181.1f);
            canopyRim = canopyBlk && R > 0.0f && dist - halfD <= R + 181.1f;
            // ...AND NOT PAST THE BAND'S OWN END (user 2026-10-31: "the tree lod rings ... not loading correctly. mainly issues
            // with the outer ring"): a block TAKEN WHOLE (below) stood as a box wherever its class said canopy -- out to the
            // horizon, with none of gTexCanopyUp's far limit or fade: 15 m boxes a block across on every far slope, coming in
            // as the coarse levels built. Past gClip10.w x the models' radius a block is bare ground; one reaching into the
            // fade goes down to its columns, which fade a crown at a time
            const float R0 = gClip4.x > 0.0f ? gClip4.x + gClip4.w : 0.0f;
            if (canopyBlk && R0 > 0.0f && gClip10.w > 0.0f)
            {
                const float far = R0 * gClip10.w;
                if (dist - halfD > far)
                {
                    canopyBlk = false;
                    canopyRim = false;
                }
                else if (dist + halfD > far - 600.0f) canopyRim = true;
            }
        }
        // THE SWAYING GRASS'S BLADES ARE INSTANCES (see V2_GRASS_SWAY): inside the disc a finest
        // column is its ground alone. (The disc's centre is a column's middle away from any
        // instanced column the host chose -- its radius is 2 cm short, so a rim blade is at worst
        // drawn twice, never missing.)
        if (V2_GRASS_SWAY && level == 0 && k == 0 && gClip8.z > 0.0f)
        {
            const float2 wc = (float2(c) - off + 0.5f) * L.y + float2(L.x, L.z) - gClip8.xy;
            if (dot(wc, wc) < (gClip8.z - 0.02f) * (gClip8.z - 0.02f))
            {
                // (two statements, not a comma: Slang warns E41024 on the comma operator -- seen on a player's PC, 2026-10-18)
                H = float((hv & 0xFFFFu) + pileRows);
                S = H + float(gTexWater(hv));
            }
        }
        // ...AND A STRAND PAST THE FADE (strandGone): its ground alone, as inside the disc
        if (level == 0 && k < 3 && gStrandFade.w > 0.0f && gTexStrand(hv) != 0u)
        {
            const float2 plS = (float2(c) - off + 0.5f) * L.y + float2(L.x, L.z);
            if (strandGone(int2(floor((plS + gClip10.xy) * inv)), L.y))
            {
                H = float((hv & 0xFFFFu) + pileRows) * vscale;
                S = H + float(gTexWater(hv)) * vscale;
            }
        }
        // A BLOCK WHOLLY OUTSIDE THE LEVEL'S SQUARE IS EMPTY: its texels wrap to the
        // OPPOSITE edge, the ground a whole level away. A ray rounded one column
        // past the edge read that -- uphill ground, a fence of tall columns along
        // every level's edge that the jitter half hit: the translucent striped
        // curtain (2026-10-09). The next level out holds that ground.
        {
            const int2 lo = int2(off), b0c = c * int(s);
            if (any(b0c + int(s) <= lo) || any(b0c >= lo + kClipN)) H = S = -1.0e9f;
        }
        const float yIn = O.y + D.y * t, yOut = O.y + D.y * tOut;
        // IN A LAKE, over its bed: the ray goes on through the water unless it
        // crosses the surface here and this ray takes the sheet (one starting ON
        // the surface leaves it -- no crossing)
        const bool wet = S > H;
        bool crossS = wet && sheets && ((yIn > S && yOut <= S) || (yIn < S && yOut >= S));
        // (...AND THE EYE'S OWN BLOCK WHEN THE EYE IS IN THE WAVES -- see gEyeUnder: an eye in air over a trough, under the
        //  still line, looking down never crossed that line and saw the bed through no water; the waves' march answers it)
        if (!crossS && wet && sheets && gWalkCamRay && gEyeInWaves && eyeRayFrom(o) && t * L.y < 2.0f) crossS = true;
        bool yInSurf = false;
        // A LEVEL'S EDGE HANDS OVER A RAY A HAIR UNDER THE SURFACE (user 2026-10-17: "finding these straight line
        // artifacts in the water" -- long white lines with square corners across a lake, far out): each level keeps the
        // lake's top at its own column, and the next level out can stand it a voxel or so higher than the one inside it.
        // A grazing camera ray that was just over the water there begins this level just UNDER it, so it never crosses
        // the surface (yIn < S on the way down) and goes on through no water to the bed -- shaded dry: a thin bright line
        // along the level's square. A ray coming down from above the water (its origin over this surface) that is within
        // a voxel and a half under it where it comes in is meeting the surface there.
        // ...AND A RIVER'S STEP, WITH THE NEW WATER (user 2026-11-28, a shot of a creek with a band of dry stepped sand across
        // it where its level drops: "its still broken"): the upper stretch ends in a face of water a voxel or several over the
        // lower; a ray coming down the river meets that face UNDER the upper surface -- past 1.5 voxels it was taken for no
        // water at all and the shallow terraced bed behind the face drawn dry. With the new water (V6Params::waterGlacial) a
        // ray from above entering a wet column through its side within 10 voxels (1 m) under its top meets the water there
        if (wet && sheets && !crossS && D.y < 0.0f && yIn < S &&
            yIn > S - (gParams.waterGlacial > 0.5f ? 10.0f : 1.5f) * vscale && yOut < yIn &&
            o.y > gClip0.x + S * L.y)
        {
            crossS = true;
            yInSurf = true;
        }
#if V2_SMOOTH_WATER
        // THE SMOOTH WATER: a camera ray crossing the sheet meets the waves round it instead
        // (see smoothWaterHit) -- or, leaving a crest down into the water, nothing here
        // THE WATER'S DEPTH HERE, at any mip (2026-10-11: a coarse block used to count as deep
        // whatever its water -- full waves over the shallows, troughs through the bed): the
        // block's tallest water over its tallest solid, metres
        const float depthM = max(S - H, 0.0f) * L.y;
        const float shoalW = smoothShoal(depthM);
        // ...AND ONLY WHERE A WAVE'S HEIGHT CAN BE SEEN (the perf pass): a footprint wider than
        // the waves' reach keeps the flat sheet -- the normal still carries every wave -- which is
        // all of the water seen from the air
        // A RAY THAT LEAVES THE WAVES (a refraction down from a crest, a reflection up from a trough) is not met by the
        // flat sheet under them (user 2026-10-14, the debug video: "the water artifacting"): only the camera's ray takes
        // the smooth branch below, so a refracted ray from a crest crossed the still sheet a few centimetres down, took it
        // for a second surface and LEFT the water there -- the bed under it seen through no water at all: bright
        // turquoise blots shaped like the crests, moving with the waves, wherever the camera's march met them
        // (...the surf's and the wake's crests too -- 2026-11-15)
        if (crossS && gClip9.x > 0.5f && !gWalkCamRay &&
            abs(o.y - (gClip0.x + S * L.y)) < 4.0f * gClip9.y * shoalW + 0.15f + 2.2f * gClip37.y * gClip37.x +
                                                   (gClip39.w > 0.0f ? 0.5f : 0.0f) + (gClip42.w > 0.5f ? 0.12f : 0.0f))
            crossS = false;
        // THE SURF, THE RIVERS AND THE WAKE (2026-11-15): where the camera's ray crosses the still line -- a river there
        // carries no lake waves and no surf; a shore's shallows take the surf off the bed's depth and slope there
        float shoalM = shoalW, extraM = 0.0f;
        gSurfLin.on = 0.0f;
        if (crossS && gClip9.x > 0.5f && gWalkCamRay)
        {
            const float Sw0 = gClip0.x + S * L.y;
            const float tS = max((Sw0 - o.y) / (abs(d.y) < 1e-5f ? -1e-5f : d.y), 0.0f);
            const float2 p0 = o.xz + d.xz * tS;
            const float4 rv = riverFlow(p0 + gClip10.xy);
            const float river = dot(rv.xy, rv.xy) > 0.0025f ? saturate(0.35f + 3.0f * rv.z) : 0.0f;
            shoalM *= 1.0f - river;
            if (river < 0.01f && gClip37.x > 0.5f && depthM < surfReachM())
            {
                float dd;
                float2 gr;
                if (surfField(p0, dd, gr))
                {
                    gSurfLin.on = 1.0f;
                    gSurfLin.d0 = dd;
                    gSurfLin.p0 = p0;
                    gSurfLin.grad = gr;
                }
            }
            extraM = 0.5f * surfExtraReach(depthM);
        }
        // ...ONLY ON A BLOCK THE WALK WILL NOT SPLIT (user 2026-11-18, Diablo Dam: "theres also still the flat png bug at the
        // dam. fix it"): a coarse block's S is the TALLEST water in it, so one holding the reservoir's edge and the gorge
        // below the dam is "wet" at the lake's height all across -- and this took the waves there before the walk went
        // down to the columns: the lake's surface a hundred metres over the gorge, shaded as the dry columns under it (a
        // flat picture of the river in the air, its edges the block's). A block the ray will go down through is asked
        // again at its columns, where only the lake's own are wet.
        const int lodW = clamp(int(floor(log2(max(t * coneCells, 1.0f)))), 0, 6);
        if (crossS && gClip9.x > 0.5f && gWalkCamRay && level <= lodW && t * L.y * cone < max(gClip9.y * shoalM, extraM))
        {
            float tw;
            if (smoothWaterHit(o, d, gClip0.x + S * L.y, shoalM, depthM, tA, cone, tw))
            {
                tHit = tw;
                nHit = float3(0.0f, D.y < 0.0f ? 1.0f : -1.0f, 0.0f);
                // the column under the point it found, which may be a few columns from this one
                cHit = int2(floor((o.xz + d.xz * tw - float2(L.x, L.z)) * inv + off)) & (kClipN - 1);
                return true;
            }
            crossS = false;
        }
#endif
        if (i == maxSteps - 1)
        {
            // OUT OF STEPS (2026-10-10, user: "when flying really fast over the terrain, chunks
            // seem to go missing briefly"): the caller used to go on from the END of this level's
            // square, so the ground between here and there was never asked -- a hole, showing
            // whatever lay beyond, on long grazing rays from high up. Now it goes on from HERE,
            // on the next level out (coarser, so a few steps cover what was left).
            gWalkStopM = t * L.y;
            return false;
        }
        // (a coarse block near the eye -- one this ray will go down through to the finest columns -- may hold snow piled
        //  over its tallest ground: it is skipped only above that too. Far off, where the hit is taken on the block
        //  itself, nothing piles, so nothing is added)
        const float pad = (k == 0 && level > 0 && gWalkCamRay && clamp(int(floor(log2(max(t * coneCells, 1.0f)))), 0, 6) == 0)
                              ? snowPileReach(vscale) : 0.0f;
        bool skip = min(yIn, yOut) > (canopyBlk ? max(S, H + float(cls * 210u) * vscale) : S) + pad ||
                    (wet && !canopyBlk && min(yIn, yOut) > H + pad && !crossS);
        const int lodB = clamp(int(floor(log2(max(t * coneCells, 1.0f)))), 0, 6);
        if (!skip && canopyBlk && level <= lodB + int(gClip10.z))
        {
            // TAKEN WHOLE at a distance: a wood at about its crowns' height -- but a block reaching
            // into the drawn trees goes down to finer blocks, which can tell the two apart
            if (canopyRim)
            {
                --level;
                continue;
            }
            H += float(cls) * 150.0f * vscale;
            skip = min(yIn, yOut) > max(H, wet ? S : H) && !crossS;
        }
        if (skip)
        {
            if (last) return false;
            t = tOut;
            axis = ax;
            const int2 cn = c + (ax == 0 ? int2(int(sgn.x), 0) : int2(0, int(sgn.y)));
            if (any((cn >> 1) != (c >> 1))) level = min(level + 1, kClipTopMip);
            level = max(level, min(clamp(int(floor(log2(max(t * coneCells, 1.0f)))), 0, 6), kClipTopMip));
            continue;
        }
        const int lod = clamp(int(floor(log2(max(t * coneCells, 1.0f)))), 0, 6);
        if (level > lod)
        {
            --level;
            continue;
        }
        // ...AND A BLOCK OVER A CAVE'S HOLLOW IS ASKED ON THE COLUMNS THEMSELVES (user 2026-10-26: "theres a dark cut off
        // in the cave"): only level 0 knows the hollow, so a coarse block there was solid ground -- unlit rock where the
        // chamber went on, a black wall a few metres out
        if (k == 0 && level > 0 && gClip12.z > 0.0f && yIn <= H)
        {
            const int2 bc = c * int(s) - int2(gClip12.xy);
            if (all(bc + int(s) > int2(0, 0)) && all(bc < int2(gClip12.zw)))
            {
                --level;
                continue;
            }
        }
        // IN A CAVE'S HOLLOW (gCaveVoid): the ground is air from lo to hi in this column. A ray that comes in inside it
        // meets the ground only where it leaves the hollow within the column -- its roof going up, its floor going down
        // (both behind the cave's own rock, which the model draws) -- or else goes on to the next column, at this level
        if (k == 0 && level == 0 && gClip12.z > 0.0f && yIn <= H)
        {
            const int2 cc = c - int2(gClip12.xy);
            if (all(cc >= int2(0, 0)) && cc.x < int(gClip12.z) && cc.y < int(gClip12.w))
            {
                // (the run the ray comes in by -- one of up to gClip19.x; outside every run the column is rock: with the
                //  spans on, the cave's own wall, met at the column's side below)
                const uint hv2 = caveRunAt(cc, yIn);
                const float lo = float(hv2 & 0xFFFFu), hi = float(hv2 >> 16);
                if (hv2 != 0u)
                {
                    if (gCaveEndIn)
                    {   // (in the cave's air, its end in the cave: nothing of the ground comes first -- see gCaveEndIn)
                        gCaveDone = true;
                        return false;
                    }
                    if (D.y > 0.0f && yOut >= hi)
                    {
                        tHit = (hi - O.y) * invD.y * L.y;
                        nHit = float3(0.0f, -1.0f, 0.0f);
                        cHit = c & (kClipN - 1);
                        gWalkCanopy = false;
                        return true;
                    }
                    if (D.y < 0.0f && yOut < lo)
                    {
                        tHit = (lo - O.y) * invD.y * L.y;
                        nHit = float3(0.0f, 1.0f, 0.0f);
                        cHit = c & (kClipN - 1);
                        gWalkCanopy = false;
                        return true;
                    }
                    if (last) return false;
                    // (with the spans on, through every block of open air at once -- caveAirSkip)
                    t = caveSpansOn() ? caveAirSkip(cc, O, D, invD, sgn, t, tOut) : tOut;
                    if (t >= t1) return false;
                    axis = ax;
                    continue;
                }
            }
        }
        if (yIn <= H)
        {
            tHit = t;
            nHit = axis == 0 ? float3(-sgn.x, 0.0f, 0.0f) : axis == 1 ? float3(0.0f, 0.0f, -sgn.y) : float3(0.0f, 1.0f, 0.0f);
        }
        else if (crossS)
        {   // the lake's surface, from above or from under it
            // (handed over a hair under it -- see yInSurf: met where this level takes the ray up, not behind it)
            tHit = yInSurf ? t : (S - O.y) * invD.y;
            nHit = float3(0.0f, D.y < 0.0f ? 1.0f : -1.0f, 0.0f);
        }
        else
        {
            tHit = (H - O.y) * invD.y;
            nHit = float3(0.0f, 1.0f, 0.0f);
        }
        tHit *= L.y;
        cHit = (c * (1 << level) + ((1 << level) >> 1)) & (kClipN - 1);   // the block's middle column, as a texel
        gWalkCanopy = canopyBlk;
        gWalkHitMip = level;
        return true;
    }
    return false;
}

// The nearest ground hit on o + d * t, t in [tMin, tMax) metres: n the face's
// outward normal, c the column and lvl the level it is a column of.
// `jump` (0: off -- the camera): a SECONDARY ray's coarseness by distance -- the
// column it walks is about t * jump wide (bounce 1/32, sun 1/64). See below.
// A TEXEL'S PARTS (ClipGround::texelWet / texelWater / texelStrand -- the same
// arithmetic): a WATER column (family 7, Lake Tahoe 2026-10-10) carries a 13-bit
// depth in bits 22..31 + 16..18 and no strand; any other carries its strand
bool gTexWet(uint v) { return ((v >> 19) & 7u) == 7u; }
uint gTexWater(uint v) { return gTexWet(v) ? (((v >> 22) & 1023u) | (((v >> 16) & 7u) << 10)) : 0u; }
uint gTexStrand(uint v) { return gTexWet(v) || gTexCanopyCol(v) ? 0u : ((v >> 16) & 7u); }
// THE FAR FOREST (ClipGround::kCanopyFam / canopyOf, 2026-10-11): family 6 is a column of the
// lidar canopy -- its ground's own family in bits 16..18, the canopy's metres over the ground
// in 22..27, an aspen stand in 28. It stands (its metres, as voxels) only OUTSIDE the drawn
// trees: TreeStream draws a 256 m region whose middle is within its radius of the eye
// (gClip4.x + gClip4.w; gClip4.yz the eye, local) -- the same rule, so the models and the
// columns meet at the regions' edges and never stand in each other. The local frame re-bases
// by whole 4096 m, so a region's edges are whole 256 m in it too (gClip10.xy keeps it exact).
bool gTexCanopyCol(uint v) { return ((v >> 19) & 7u) == 6u; }
// THE PEAKS' SNOW (ClipGround::texelSnow, 2026-10-11 -- v1.6's peakSnowDepth): bit 24 of a dry ground column
bool gTexSnow(uint v) { return !gTexWet(v) && !gTexCanopyCol(v) && ((v >> 24) & 1u) != 0u; }
// DUG (ClipGround::texelDug, 2026-10-18): a dry column cut below its own ground -- see the subsoil in groundHit
bool gTexDug(uint v) { return !gTexWet(v) && !gTexCanopyCol(v) && ((v >> 28) & 1u) != 0u; }
// the desert's shrub land: no snow lies there (ClipGround::texelAt, bit 27 -- a seed's on turned earth, bit 25)
bool gTexNoSnow(uint v) { return !gTexWet(v) && !gTexCanopyCol(v) && ((v >> 25) & 1u) == 0u && ((v >> 27) & 1u) != 0u; }
// a MIP block's far-forest class: 0 none, 1 / 2 / 3 a canopy to 21 / 42 / 63 m (ClipGround::mipOfTexel)
uint gMipCanopyCls(uint v) { return ((v >> 30) & 2u) | ((v >> 15) & 1u); }
// THE MODELS' EDGE, A FADE NOT A LINE (user 2026-10-30: "the outter most tree ring is still loading in instantly. keep
// trying to make it smoother"): over the last kTreeFadeM of the trees' radius each tree stands only while a hash of its
// own place is under how far in it is (treeFarHidden, TraceRadiance), and the far forest's columns over a region whose
// models ARE in stand where the trees thin -- the other side of the same ramp. A 256 m region filling or letting go at the
// edge is then never seen: its trees there are hidden anyway, and they come in one at a time as you near them
static const float kTreeFadeM = 600.0f;
float treeEdgeIn(float d)   // 1 well inside, 0 at the radius (0 when there is no radius)
{
    const float R = gClip4.x > 0.0f ? gClip4.x + gClip4.w : 0.0f;
    return R > 0.0f ? saturate((R - d) / kTreeFadeM) : 1.0f;
}
float hash01(int2 c, uint salt)
{
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u + salt;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return float(h & 1023u) * (1.0f / 1023.0f);
}
// HOW MUCH THE FAR GROUND WEARS THE WOOD'S CANOPY at `dist` from the eye (groundHit's far tints). It came in only past
// gClip4.x -- eight times the radius the trees are whole to, ~21 km on North Cascades -- so from where the trees start to
// thin (~2.7 km) out to there every slope was every 4th, 16th, 64th tree standing on bare tan duff (user 2026-11-22, a shot
// from a jet: "can you increase the detail of the outter tree ring? it reads as sparse"). The far structure's trees are
// what the card's memory holds, so the gaps between them take the canopy's colour instead: from the whole-tree radius,
// rising to 0.7 by three times it (every 10th tree there), and all of it past gClip4.x as before
float farWoodK(float dist)
{
    const float full = saturate((dist - gClip4.x) / max(gClip4.w, 1.0f));
    const float r0 = gClip4.x * 0.125f;
    return max(full, 0.7f * smoothstep(r0, 3.0f * r0, dist));
}
// A GRASS STRAND PAST THE FADE (gStrandFade): the grass's blades stood on whole rings of the ground's levels and ended at
// the last ring's edge -- a square line ~400 m out that jumped as the level re-centred, the sward's shadows (four times
// their length since 2026-11-22) appearing and going with it. Each column's strand now stands only while a hash of its own
// world column is under how far inside the fade it is: the grass thins to nothing well inside the last ring, a blade at a
// time. cellW: the column's world index at its level's size cellM
bool strandGone(int2 cellW, float cellM)
{
    if (gStrandFade.w <= 0.0f) return false;
    const float2 pl = (float2(cellW) + 0.5f) * cellM - gClip10.xy;
    const float d = length(pl - gStrandFade.xy);
    if (d <= gStrandFade.z) return false;
    const float f = saturate((gStrandFade.w - d) / max(1.0f, gStrandFade.w - gStrandFade.z));
    return hash01(cellW, 0x6A55u) >= f;
}
uint gTexCanopyUp(uint v, float2 pl)
{
    const float R = gClip4.x > 0.0f ? gClip4.x + gClip4.w : 0.0f;
    if (R > 0.0f)
    {
        const float2 wr = floor((pl + gClip10.xy) / 256.0f);   // the world region
        const float2 mid = (wr + 0.5f) * 256.0f - gClip10.xy - gClip4.yz;
        // ...NOT WHERE THE REGION'S TREE MODELS ARE IN (user 2026-10-30: "sometimes it loads and then unloads itself and
        // then loads again"): by the hand-off map, not by distance -- a region inside the radius whose trees are not filled
        // yet keeps its columns until they are
        if (gClip16.z > 0.0f)
        {
            const int2 q = int2(wr - gClip16.xy);
            if (all(q >= 0) && all(q < int2(int(gClip16.z))) && gTreeFilled.Load(int3(q, 0)) != 0u)
            {
                // (the models are in: no column -- but at the models' edge, where the trees thin (treeEdgeIn), the
                //  columns stand by the same ramp's other side)
                const float f = treeEdgeIn(length(pl - gClip4.yz));
                if (f >= 1.0f || hash01(int2(floor((pl + gClip10.xy) / 1.6f)), 0x51EDu) < f) return 0u;
            }
        }
        else if (dot(mid, mid) <= R * R) return 0u;
        // ...AND NO FARTHER THAN gClip10.w TIMES THAT (user 2026-10-30: "double the tree render distance again. but
        // create LODs for the trees": the far forest IS the trees' far level of detail -- a column a crown, from the
        // lidar's own crowns -- out to twice the models' radius; 0 = to the horizon, as it was)
        // ...ITS OUTER EDGE FADED IN, NOT A LINE (user 2026-10-30: "the most outter ring still loads in instantly. it needs
        // to load in smoothly like everything else"): it was cut by REGION (whole 256 m squares came in a frame); now by
        // the COLUMN's own distance, and over the last kCanopyFadeM each column stands only once its hash is under how
        // far in it is -- the far forest comes in a crown at a time as you near it, the way the trees do
        if (gClip10.w > 0.0f)
        {
            const float kCanopyFadeM = 600.0f;
            const float far = R * gClip10.w, d = length(pl - gClip4.yz);
            if (d > far) return 0u;
            const float f = saturate((far - d) / kCanopyFadeM);
            if (f < 1.0f)
            {
                const int2 wc = int2(floor((pl + gClip10.xy) / 1.6f));   // (a crown's column, world -- holds on re-base)
                uint h = uint(wc.x) * 374761393u + uint(wc.y) * 668265263u + 0x9E37u;
                h = (h ^ (h >> 13)) * 1274126177u;
                h ^= h >> 16;
                if (float(h & 1023u) * (1.0f / 1023.0f) > f) return 0u;
            }
        }
    }
    return ((v >> 22) & 63u) * 10u;
}

// -- SNOW THAT PILES (user 2026-10-19: "the snow only seems to paint the ground white. I want to see white voxels to start
//    to pile up on the terrain like it does naturally") ---------------------------------------------------------------------
// WHOLE VOXELS OF SNOW STACKED ON THE GROUND, in the march itself: a finest column (clip level 0's own 10 cm columns -- the
// ground round the eye) stands snowPileRows voxels taller while snow has lain (gParams.snowOffset.w), so the piles occlude,
// cast shadows and bury the grass's feet like any ground -- no mesh, no upload. How many: the cover times kSnowPileRows,
// times a ~6 m DRIFT (deeper here, shallower there), times the floor's SHELTER -- the forest's litter and moss lie under
// crowns and get a quarter, bare rock 70% -- plus each column's own fraction of a voxel, so the first rows come one column
// at a time and the surface stays a voxel-rough blanket, never a slab. Nothing on water or the far forest's columns. The
// coarser levels (farther off) have none -- nothing is ever recoloured white (user 2026-10-19).
// THE CAMERA'S RAYS ONLY (gWalkCamRay): a pile is 10-30 cm, and every shadow and bounce ray starts at the ground, inside
// the piles' reach, where the march skips least -- they are spared it. (The cost measured was the skip margin, not this:
// see snowPileReach.) A pile casts no shadow of its own and a bounce sees the ground under it (painted white).
static const float kSnowPileRows = 3.0f;
uint snowPileHash(int2 c)
{
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
float snowPileNoise(float2 x)   // value noise, 0..1
{
    const float2 i = floor(x), f = x - i, u = f * f * (3.0f - 2.0f * f);
    const int2 ii = int2(i);
    const float a = float(snowPileHash(ii + int2(7001, 0)) & 0xFFFFu), b = float(snowPileHash(ii + int2(7002, 0)) & 0xFFFFu);
    const float c = float(snowPileHash(ii + int2(7001, 1)) & 0xFFFFu), e = float(snowPileHash(ii + int2(7002, 1)) & 0xFFFFu);
    return lerp(lerp(a, b, u.x), lerp(c, e, u.x), u.y) / 65535.0f;
}
// the voxels of snow on the finest column at local metres pl (any point inside it), texel v
uint snowPileRows(uint v, float2 pl)
{
    const float cover = gParams.snowOffset.w;
    if (cover <= 0.0f || gTexWet(v) || gTexCanopyCol(v) || gTexNoSnow(v)) return 0u;
    const uint fam = (v >> 19) & 7u;   // (kGroundLitter 1, kGroundRock 3, kGroundMoss 5 -- see groundHit)
    const float shelter = (fam == 1u || fam == 5u) ? 0.25f : fam == 3u ? 0.7f : 1.0f;
    const int2 col = int2(floor((pl + gClip10.xy) / gClipLevel[0].y));   // (the world's column: gClip10 re-bases the local frame)
    // (the DRIFT off the texel itself -- which of the photograph's colours its metre wears, bits 29..31, patches that
    //  already follow the ground -- not a noise: four hashes a step of every camera ray cost ~1.7 ms)
    const float drift = 0.35f + 0.65f * float((v >> 29) & 7u) / 7.0f;
    const float own = float(snowPileHash(col) & 0xFFFFu) / 65536.0f;
    return uint(floor(cover * kSnowPileRows * shelter * drift + own));
}
// THE MARGIN A COARSE BLOCK NEAR THE EYE IS SKIPPED BY, over its tallest ground, in a level's height units: ONE voxel.
// Measured at full cover (2026-10-19, scale 0.5): the whole pile's reach (4) cost 1.4 ms -- a ray near the ground could no
// longer skip anything -- 2 cost 0.8, 1 costs 0.45, none 0.2. A grass block's tallest is its blades (3-7 voxels), over any
// pile; the forest floor's piles are a voxel at most. So one covers all but a 2-3 voxel drift on the very highest column of
// a bare block, seen at a graze.
float snowPileReach(float vscale) { return gParams.snowOffset.w > 0.0f ? 1.0f * vscale : 0.0f; }

// IS p UNDER A LAKE (the streamed ground's own water column there)? top: that lake's surface y.
// (2026-10-11, "make it transparent, make it have caustics": the ground MESH is the
// hydro-flattened DEM, so under a lake it lies ON the water's surface -- a bounce or a sun ray
// leaving the bed met it there, and the bed was neither seen through the water nor lit. A ray
// that starts under a lake walks the columns instead until it is out of the water.)
bool groundUnderWater(float3 p, out float top, bool waves = false)
{
    top = -1.0e9f;
    if (!groundOn()) return false;
    const int levels = int(gClip0.w);
    int k = 0;
    for (; k < levels - 1; ++k)
    {
        const float4 L = gClipLevel[k];
        const float span = L.y * float(kClipN);
        if (L.w > 0.5f && p.x >= L.x && p.z >= L.z && p.x < L.x + span && p.z < L.z + span) break;
    }
    const float4 L = gClipLevel[k];
    const int2 col = (int2(floor((p.xz - L.xz) / L.y)) + int2(gClipOff[k].xy)) & (kClipN - 1);
    const uint hv = gClipH.Load(int4(col, k, 0));
    if (!gTexWet(hv)) return false;
    top = gClip0.x + float((hv & 0xFFFFu) + gTexWater(hv)) * gClipLevel[0].y;
    // ...AND A CREST IS THE WATER TOO (user 2026-10-14: "the water artifact is still there. investigate further"): the
    // smooth water's waves stand up to ~2 Hs over the still line, and a ray refracted down from a crest started ABOVE
    // it -- not "under water", so it met the ground mesh's lid and never the bed, while one from a trough reached the
    // bed: turquoise blots shaped like the troughs, over the camera's wave disc. Up to the waves' reach counts (`waves`:
    // the refracted rays' question -- the camera's own "is the eye under water" keeps the still line).
#if V2_SMOOTH_WATER
    if (waves && gClip9.x > 0.5f) return p.y < top + 2.0f * gClip9.y + 0.05f;
#endif
    return p.y < top + 0.02f;
}

// THE EYE UNDER THE WATER'S SURFACE AS DRAWN -- see gEyeUnder. Sets the eye's statics for this path; top: the still line
bool groundEyeUnderWater(float3 p, out float top)
{
    const bool still = groundUnderWater(p, top);
    gEyeSet = true;
    gEyeP = p;
    gEyeUnder = still;
    gEyeInWaves = false;
#if V2_SMOOTH_WATER
    if (top < -1.0e8f || gClip9.x <= 0.5f) return still;
    // (the column's water depth, as groundUnderWater reads it)
    const int levels = int(gClip0.w);
    int k = 0;
    for (; k < levels - 1; ++k)
    {
        const float4 Lk = gClipLevel[k];
        const float span = Lk.y * float(kClipN);
        if (Lk.w > 0.5f && p.x >= Lk.x && p.z >= Lk.z && p.x < Lk.x + span && p.z < Lk.z + span) break;
    }
    const float4 L = gClipLevel[k];
    const int2 col = (int2(floor((p.xz - L.xz) / L.y)) + int2(gClipOff[k].xy)) & (kClipN - 1);
    const uint hv = gClipH.Load(int4(col, k, 0));
    const float depthM = float(gTexWater(hv)) * gClipLevel[0].y;
    // the walk's smooth branch, at the eye (smoothF at t = 0): the lake's waves (none on a river), the surf, wake, ripples
    float shoal = smoothShoal(depthM);
    const float4 rv = riverFlow(p.xz + gClip10.xy);
    const float river = dot(rv.xy, rv.xy) > 0.0025f ? saturate(0.35f + 3.0f * rv.z) : 0.0f;
    shoal *= 1.0f - river;
    gSurfLin.on = 0.0f;
    if (river < 0.01f && gClip37.x > 0.5f && depthM < surfReachM())
    {
        float dd;
        float2 gr;
        if (surfField(p.xz, dd, gr))
        {
            gSurfLin.on = 1.0f;
            gSurfLin.d0 = dd;
            gSurfLin.p0 = p.xz;
            gSurfLin.grad = gr;
        }
    }
    const float A = 2.0f * gClip9.y * shoal + 0.01f + surfExtraReach(depthM);
    const float h = max(shoal * smoothHeight(p.xz, 0.0f) + surfExtraHeight(p.xz), 0.05f - depthM);
    gSurfLin.on = 0.0f;
    gEyeInWaves = abs(p.y - top) < A + 0.05f;
    gEyeUnder = gEyeInWaves ? p.y < top + h : still;
    return gEyeUnder;
#else
    return still;
#endif
}

// A COLUMN'S AIR RUNS (gCaveVoid, gClip19.x of them a column, each lo | hi << 16 voxels over the datum, 0 the end): the
// run holding height yv (voxels over the datum), or 0
int caveRunsPerColumn() { return max(1, int(gClip19.x)); }
uint caveRunAt(int2 cc, float yv)
{
    const int n = caveRunsPerColumn();
    [loop]
    for (int k = 0; k < n; ++k)
    {
        const uint r = gCaveVoid.Load(int3(cc.x * n + k, cc.y, 0));
        if (r == 0u) break;
        if (yv >= float(r & 0xFFFFu) && yv < float(r >> 16)) return r;
    }
    return 0u;
}
bool caveSpansOn() { return gClip19.y > 0.5f; }

// HOW FAR A RAY IN A CAVE'S AIR GOES AT ONCE (the spans' cost -- user 2026-11-02, "yes" to the coarse air map: the ground
// drawing the cave was 60 fps against the model's 165, every ray stepping 10 cm columns of open air): the biggest block
// round its column (64 x 64, then 8 x 8) whose shared air band holds the ray from here to the block's far side takes it
// there in one step; else the next column (tOut). cc the column in the hollow's box; O, D the walk frame's ray
float caveAirSkip(int2 cc, float3 O, float3 D, float3 invD, float2 sgn, float t, float tOut)
{
    [unroll]
    for (int lv = 0; lv < 2; ++lv)
    {
        const int bs = lv == 0 ? 64 : 8;
        const int2 bc = cc / bs;
        const uint a = lv == 0 ? gCaveAir64.Load(int3(bc, 0)) : gCaveAir8.Load(int3(bc, 0));
        if (a == 0u) continue;
        const float lo = float(a & 0xFFFFu), hi = float(a >> 16);
        const float2 e = (gClip12.xy + float2(bc * bs) + (sgn * 0.5f + 0.5f) * float(bs) - O.xz) * invD.xz;
        const float tB = min(e.x, e.y);
        const float y0 = O.y + D.y * t, y1 = O.y + D.y * tB;
        if (tB > tOut && min(y0, y1) >= lo && max(y0, y1) < hi) return tB;
    }
    return tOut;
}

// IN A CAVE'S AIR (gClip12, gCaveVoid): o is over the cave's box and within one of its column's air runs -- the ground
// there is air; the rock round it the cave's model (or, with the spans on, the ground's own)
bool inCaveHollow(float3 o)
{
    if (!(gClip12.z > 0.0f) || gClipLevel[0].w < 0.5f) return false;
    const float4 L0 = gClipLevel[0];
    const int2 cc = int2(floor((o.xz - L0.xz) / L0.y + gClipOff[0].xy)) - int2(gClip12.xy);
    if (any(cc < int2(0, 0)) || cc.x >= int(gClip12.z) || cc.y >= int(gClip12.w)) return false;
    return caveRunAt(cc, (o.y - gClip0.x) / L0.y) != 0u;
}
// ...and whether a point is over a column of the cave's box at all (the spans' rock colours -- groundHit)
bool inCaveBox(float3 p)
{
    if (!(gClip12.z > 0.0f) || gClipLevel[0].w < 0.5f) return false;
    const float4 L0 = gClipLevel[0];
    const int2 cc = int2(floor((p.xz - L0.xz) / L0.y + gClipOff[0].xy)) - int2(gClip12.xy);
    return all(cc >= int2(0, 0)) && cc.x < int(gClip12.z) && cc.y < int(gClip12.w) &&
           gCaveVoid.Load(int3(cc.x * caveRunsPerColumn(), cc.y, 0)) != 0u;
}

bool traceGroundWalk(float3 o, float3 d, float tMin, float tMax, float cone, bool sheets, out float tHit,
                     out float3 nHit, out int2 cHit, out int lvl, float jump, inout uint steps, inout uint walked)
{
    tHit = 0.0f;
    nHit = float3(0.0f, 1.0f, 0.0f);
    cHit = int2(0, 0);
    lvl = 0;
    gWalkHitMip = 0;
    gWalkCanopy = false;
    const int levels = int(gClip0.w);
    const float top = gClip0.x + gClip0.y * gClipLevel[0].y;   // the tallest column's top, metres
    // THE FINEST LEVEL HOLDING THE ORIGIN
    int k = 0;
    [loop]
    for (; k < levels; ++k)
    {
        const float4 L = gClipLevel[k];
        const float span = L.y * float(kClipN);
        if (L.w > 0.5f && o.x >= L.x && o.z >= L.z && o.x < L.x + span && o.z < L.z + span) break;
    }
    float t = tMin;
    // A CAVE'S RAYS (gClip12, gCaveVoid): one leaving the cave's air that the cave's own rock stops inside the cave's box
    // meets no ground first -- the model is that rock -- so it walks none (most rays in a cave, the perf pass 2026-10-26:
    // "optimize the cave to reach 100+ fps"). Any other ray through the box keeps level 0 there (tCaveOut: no band
    // hands it out early), the only level that knows the hollow.
    float tCaveOut = -1.0f;
    gCaveEndIn = false;
    gCaveDone = false;
    if (gClip12.z > 0.0f && gClipLevel[0].w > 0.5f)
    {
        const float4 L0 = gClipLevel[0];
        const float2 bLo = (gClip12.xy - gClipOff[0].xy) * L0.y + L0.xz, bHi = bLo + gClip12.zw * L0.y;
        const float2 Dxz = float2(abs(d.x) < 1e-7f ? 1e-7f : d.x, abs(d.z) < 1e-7f ? 1e-7f : d.z);
        const float2 ta = (bLo - o.xz) / Dxz, tb = (bHi - o.xz) / Dxz;
        const float tIn = max(max(min(ta.x, tb.x), min(ta.y, tb.y)), tMin), tOut = min(max(ta.x, tb.x), max(ta.y, tb.y));
        if (tIn < min(tOut, tMax))
        {
            tCaveOut = tOut;
            // (NOT with the spans on: the ground is the cave's rock then -- nothing else would stop the ray)
            gCaveEndIn = tOut >= tMax && !caveSpansOn();   // (the ray's end -- the cave's rock it was traced to -- is inside the box)
            if (gCaveEndIn && inCaveHollow(o)) return false;   // (starts in its air, and its rock -- or its end -- is in the box)
        }
    }
    [loop]
    for (; k < levels; ++k)
    {
        const float4 L = gClipLevel[k];
        if (L.w < 0.5f) continue;
        const float span = L.y * float(kClipN);
        // the level's box, from far below to the tallest column
        const float3 lo = float3(L.x, -1.0e6f, L.z), hi = float3(L.x + span, top, L.z + span);
        const float3 D = float3(abs(d.x) < 1e-7f ? 1e-7f : d.x, abs(d.y) < 1e-7f ? -1e-7f : d.y,
                                abs(d.z) < 1e-7f ? 1e-7f : d.z);
        const float3 ta = (lo - o) / D, tb = (hi - o) / D;
        const float3 tn = min(ta, tb), tf = max(ta, tb);
        const float tA = max(t, max(tn.x, max(tn.y, tn.z)));
        const float tB = min(tMax, min(tf.x, min(tf.y, tf.z)));
        // A SECONDARY RAY WALKS EACH LEVEL ONLY OVER ITS OWN DISTANCE BAND (2026-10-10,
        // the Kebler prototype's step 2 -- measured: the shadow and bounce rays' walk
        // was ~38 of a 43 ms trace, the camera's ~2.4). In mountains a ray leaving
        // the ground is above the ground round it and below the tallest peak in the
        // data, so the max-mips cannot skip it far and it crossed all nine levels'
        // squares in middling steps, hundreds a ray. Here a level serves the ray only
        // while its column is finer than t * jump; past that the ray goes on in the
        // next level out (which holds the point -- every level is larger) from where
        // it is. Light from a bounce or the sun's occlusion does not need 10 cm
        // columns a hundred metres off; the camera's rays (jump 0) are untouched.
        float tEnd = tB;
        bool banded = false;
        if (jump > 0.0f && k + 1 < levels && gClipLevel[k + 1].w > 0.5f)
        {
            float tSw = gClipLevel[k + 1].y / jump;   // where the next level's column is fine enough
            if (k == 0 && tCaveOut > tSw) tSw = tCaveOut;   // (not inside a cave's box -- see tCaveOut)
            if (tA >= tSw)
            {
                continue;   // already past this level's band: straight on to the next
            }
            if (tSw < tB)
            {
                tEnd = tSw;
                banded = true;
            }
        }
        gWalkStopM = 0.0f;   // (this level's own, below)
        if (tA < tEnd) ++walked;
        if (tA < tEnd && walkClipLevel(k, o, d, tA, tEnd, cone, sheets, tHit, nHit, cHit, steps))
        {
            lvl = k;
            return true;
        }
        if (gCaveDone) return false;   // (into the cave's air, its end in the cave -- see gCaveEndIn)
        if (banded)
        {
            t = max(t, tEnd);
            continue;
        }
        if (gWalkStopM > 0.0f && gWalkStopM < tEnd)
        {   // this level ran out of steps there: the next level out goes on from that point
            t = max(t, gWalkStopM);
            continue;
        }
        // OUT OF THE TOP of the box: above every column of every level -- done
        if (tf.y <= min(tf.x, tf.z) && tf.y < tMax) return false;
        t = max(t, tB);
        if (t >= tMax) return false;
    }
    return false;
}

bool traceGround(float3 o, float3 d, float tMin, float tMax, float cone, bool sheets, out float tHit,
                 out float3 nHit, out int2 cHit, out int lvl, float jump = 0.0f)
{
    uint steps = 0u, walked = 0u;
    const bool hit = traceGroundWalk(o, d, tMin, tMax, cone, sheets, tHit, nHit, cHit, lvl, jump, steps, walked);
    if (gClip3.y > 0.5f)
    {
        const uint slot = (jump <= 0.0f || cone == groundConeCamera()) ? 0u : (jump == kBounceJump ? 1u : 2u);
        gGroundStats.InterlockedAdd(slot * 12u + 0u, 1u);
        gGroundStats.InterlockedAdd(slot * 12u + 4u, steps);
        gGroundStats.InterlockedAdd(slot * 12u + 8u, walked);
    }
    return hit;
}

// THE FAMILIES (ClipGround::Family) -> the ground's materials (groundHit, below)
static const uint kGroundGrass = 0u, kGroundLitter = 1u, kGroundSoil = 2u, kGroundRock = 3u, kGroundSand = 4u;
// THE DESERT'S OWN PHOTOGRAPH COLOURS (user 2026-10-25: "allow more color to the desert terrain. I want to see darker
// browns in the terrain"): Organ Pipe's eight (its bake's ramp -- source/places/sonoran/bake/world.vbcov), which a desert
// column's colour index (bits 29..31) names -- tools/tahoe_desert_east.py keeps it; Tahoe's eight are greys and beiges
static const float3 kDesertPhoto[8] = {
    float3(163.0f, 142.0f, 107.0f) / 255.0f, float3(153.0f, 134.0f, 100.0f) / 255.0f, float3(141.0f, 125.0f, 90.0f) / 255.0f,
    float3(127.0f, 114.0f, 79.0f) / 255.0f,  float3(169.0f, 150.0f, 117.0f) / 255.0f, float3(108.0f, 100.0f, 66.0f) / 255.0f,
    float3(177.0f, 160.0f, 133.0f) / 255.0f, float3(80.0f, 82.0f, 51.0f) / 255.0f};
// MOSS (2026-10-10, v1.6's floor moss under the firs): the wood's grass ramp, a shade a
// voxel (groundShade on kGrass0), and no blades on it
static const uint kGroundMoss = 5u;

// THE GRAND CANYON, ORANGE TO MAROON (the .vbplace's rock 'strata', gClip6.z 3 -- user 2026-10-30: "the color of the
// grand canyon isnt correct" + a sunset photograph from the rim -> the beds by height, Kaibab..Vishnu, came out pale and
// patchy -> "colors still dont look good. make an orange gradient on the terrain. it goes from orange to a darker orange
// almost a maroon color towards the top of the highest points of the terrain"): ONE gradient by height above the sea --
// orange at the river (~750 m), a darker burnt orange through the middle walls, near maroon on the rim and the temples'
// tops (~2300 m, Brahma Temple 2303 m). (The 2021 NAIP is no help here: a late-October flight, its walls pale grey-tan and
// whole slopes in blue-black shadow.) Linear albedo.
float canyonAsl(float3 p) { return p.y - gClip0.x + gClip6.w - gClip18.x; }   // (a merged canyon: its own heights)
// HOW MUCH OF THE CANYON IS HERE, 0..1: a canyon place everywhere; the canyon laid into a bigger map (gClip17) inside its
// square, eased in over the seam's feather on its west, north and south sides (its east side is the map's own edge)
float canyonHere(float3 p)
{
    if (int(gClip6.z + 0.5f) == 3) return 1.0f;
    if (gClip17.z <= gClip17.x) return 0.0f;
    const float2 w = p.xz + gClip10.xy;
    if (w.x < gClip17.x - 600.0f || w.y < gClip17.y - 600.0f || w.x > gClip17.z + 600.0f || w.y > gClip17.w + 600.0f) return 0.0f;
    // (from the nearest SEAM side, gClip18.z: 1 west, 2 north, 4 east, 8 south -- a side on the map's edge has none)
    // (gClip18.z also carries the corners' radius over two seams: seams + 16 x metres -- place.h canyonRound)
    // (warp 3: the canyon's OWN shape -- tools/canyon_mask.py's weights, n x n nodes over the square, bilinear; place.h
    //  canyonWeight the same)
    if (gClip18.w > 2.5f)
    {
        uint mw, mh;
        gCanyonMask.GetDimensions(mw, mh);
        if (mw > 1u)
        {
            const float2 uv = clamp((w - gClip17.xy) / (gClip17.zw - gClip17.xy) * float(mw - 1u), 0.0f, float(mw - 1u) - 0.001f);
            const int2 c = int2(uv);
            const float2 f = uv - float2(c);
            const float a0 = lerp(gCanyonMask.Load(int3(c, 0)), gCanyonMask.Load(int3(c + int2(1, 0), 0)), f.x);
            const float a1 = lerp(gCanyonMask.Load(int3(c + int2(0, 1), 0)), gCanyonMask.Load(int3(c + int2(1, 1), 0)), f.x);
            return lerp(a0, a1, f.y);
        }
    }
    const uint seams = uint(gClip18.z + 0.5f) & 15u;
    const float rr = floor((gClip18.z + 0.5f) / 16.0f);
    float a = 1e9f, b = 1e9f;
    if ((seams & 1u) != 0u) a = min(a, w.x - gClip17.x);
    if ((seams & 4u) != 0u) a = min(a, gClip17.z - w.x);
    if ((seams & 2u) != 0u) b = min(b, w.y - gClip17.y);
    if ((seams & 8u) != 0u) b = min(b, gClip17.w - w.y);
    float d = (a < rr && b < rr) ? rr - length(float2(rr - a, rr - b)) : min(a, b);
    // (the seam's wave, gClip18.w -- place.h canyonWarpM, the same numbers)
    if (gClip18.w > 0.5f)
        d = d - 1320.0f + 900.0f * sin(w.x / 2300.0f + 1.3f) * cos(w.y / 1900.0f + 0.7f) + 420.0f * sin((w.x + w.y) / 830.0f + 2.1f);
    // (warp 2: and in LOBES -- place.h canyonLobe, kCanyonLobeM 3000)
    if (gClip18.w > 1.5f)
        d -= 3000.0f * (0.5f + 0.28f * sin(w.x / 4100.0f + 0.4f) * cos(w.y / 3700.0f + 1.9f) + 0.22f * sin((w.x - 0.6f * w.y) / 2900.0f + 0.8f));
    const float t = saturate(d / max(gClip18.y, 1.0f));
    return t * t * (3.0f - 2.0f * t);
}
float3 canyonStrata(float3 p, float along, float vj)
{
    const float t = saturate((canyonAsl(p) - 750.0f) / (2300.0f - 750.0f));
    const float3 orange = float3(0.560f, 0.170f, 0.035f), burnt = float3(0.380f, 0.085f, 0.020f),
                 maroon = float3(0.170f, 0.030f, 0.018f);
    float3 c = t < 0.5f ? lerp(orange, burnt, t * 2.0f) : lerp(burnt, maroon, (t - 0.5f) * 2.0f);
    // (not one flat sheet: level bands a shade apart a metre or two thick, as a canyon wall's beds, and a voxel a touch
    //  lighter or darker than the next)
    c *= (0.9f + 0.2f * wNoise2(float2(along / 50.0f, canyonAsl(p) / 2.2f))) * (0.93f + 0.14f * vj);
    return c;
}

// A ground hit, shaded the way the meshed ground was: the family through
// groundShade (one shade per voxel), the place's material table.
// THE CLIFFS' GLOWING MOSS CLUSTERS (user 2026-11-12: "can you add moss to the cliffs" + "with lights, like the cave"):
// one chance a 16 m world cell (about a third), its middle somewhere in the cell, 1..3 m across -- the SAME hash as
// clipground.cpp's hashVoxel, so ForestApp::publishCliffMossLights (world/app_cave.cpp) lights exactly these
uint cliffHash(int x, int y, int z)
{
    uint hh = uint(x) * 374761393u + uint(y) * 1103515245u + uint(z) * 668265263u;
    hh = (hh ^ (hh >> 13)) * 1274126177u;
    return hh ^ (hh >> 16);
}
bool cliffMossCluster(int2 cell, out float2 ctr, out float rad)
{
    const uint hh = cliffHash(cell.x, cell.y, 2207);
    ctr = (float2(cell) + 0.15f + 0.7f * float2(float((hh >> 10) & 1023u), float((hh >> 20) & 1023u)) / 1023.0f) * 16.0f;
    rad = 1.0f + 2.0f * float(cliffHash(cell.x, cell.y, 2209) & 1023u) / 1023.0f;
    return (hh & 1023u) < 330u;
}
// SCREE (the ecological floor's loose stones, 2026-11-17 -- clipground.cpp screeStone, number for number): the stone a 10 cm
// column (its WORLD index) lies on, the nearest of a jittered 4-column grid's points; crack on the seam between two
int floorDivI(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// (cell: the grid's spacing in columns -- 4 the scree's, 7 the talus's; crackW the seam's width in columns)
uint screeStone(int2 col, out bool crack, int cell = 4, float crackW = 0.9f)
{
    const int2 g = int2(floorDivI(col.x, cell), floorDivI(col.y, cell));
    float best = 1e9f, second = 1e9f;
    uint id = 0u;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 cc = g + int2(dx, dz);
            const uint hh = cliffHash(cc.x, cc.y, 1951);
            const float fc = float(cell);
            const float ox = float(col.x - cc.x * cell) + 0.5f - fc * (0.15f + 0.7f * float(hh & 1023u) / 1023.0f);
            const float oz = float(col.y - cc.y * cell) + 0.5f - fc * (0.15f + 0.7f * float((hh >> 10) & 1023u) / 1023.0f);
            const float d = sqrt(ox * ox + oz * oz);
            if (d < best) { second = best; best = d; id = hh; }
            else if (d < second) second = d;
        }
    crack = second - best < crackW;
    return id;
}

// ...IN THREE DIMENSIONS, FOR THE TALUS (user 2026-11-18: "you seem to stretch the rock texture on the cliffs: dont do
// that. fix it") -- clipground.cpp screeStone3, number for number: the jittered points in a 3D grid, the same spacing up
// as across, so a cliff's stones break with height instead of running its whole face
// ...STONES OF MANY SIZES (user 2026-11-18: "anyway you could improve the talus texture?"): each point carries a weight
// (bits 27-31 of its hash) taken off its distance, up to 0.3 of a cell -- a heavy point's stone grows into its
// neighbours', a light one's shrinks to a chip -- so the field is blocks and gravel together, not one size; `edge` the
// distance to the nearest other stone (0 on a crack's middle), for the crown's raise and the rim's shade
// ONE ROCK FOR ALL THE GROUND (user 2026-11-19: "make a universal pattern of rock texture ... less dark grey in between the
// rocks ... variation in rock sizes and make the rocks round") -- clipground.cpp's kRock*, the same numbers: the talus and
// the soil's scree alike
static const int kRockCell = 7;
static const float kRockCrackW = 0.8f, kRockWeight = 0.5f;
uint screeStone3(int3 col, out bool crack, int cell, float crackW, out float edge)
{
    const int3 g = int3(floorDivI(col.x, cell), floorDivI(col.y, cell), floorDivI(col.z, cell));
    float best = 1e9f, second = 1e9f;
    uint id = 0u;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx)
            {
                const int3 cc = g + int3(dx, dy, dz);
                const uint hh = cliffHash(cc.x, cc.z, 1951 + cc.y * 7919);
                const float fc = float(cell);
                const float ox = float(col.x - cc.x * cell) + 0.5f - fc * (0.15f + 0.7f * float(hh & 1023u) / 1023.0f);
                const float oz = float(col.z - cc.z * cell) + 0.5f - fc * (0.15f + 0.7f * float((hh >> 10) & 1023u) / 1023.0f);
                const float oy = float(col.y - cc.y * cell) + 0.5f - fc * (0.15f + 0.7f * float((hh >> 20) & 1023u) / 1023.0f);
                const float d = sqrt(ox * ox + oy * oy + oz * oz) - fc * kRockWeight * float((hh >> 27) & 31u) / 31.0f;
                if (d < best) { second = best; best = d; id = hh; }
                else if (d < second) second = d;
            }
    crack = second - best < crackW;
    edge = second - best;
    return id;
}

// THE FLOOR'S SATELLITE TINT (user 2026-11-15: "im not a fan of the green and brown patches on the terrain" -> "do the
// satellite tint"): the place's real summer colour at the scale of tens of metres -- tools/floor_tint.py, Sentinel-2's
// median surface reflectance (an albedo as it is), 20 m, read bilinear at a LOCAL point. rgb linear, w how open the
// ground is there (0 under shut crowns, where the colour is the open ground's round it). w < 0: no tint on this map
float4 floorTintAt(float2 pl)
{
    if (gClip40.w <= 0.0f) return float4(0.0f, 0.0f, 0.0f, -1.0f);
    uint tw, th;
    gFloorTint.GetDimensions(tw, th);
    const int2 lim = int2(int(tw), int(th)) - 1;
    const float2 g = (pl + gClip10.xy - gClip40.xy) / gClip40.z - 0.5f;
    const int2 g0 = int2(floor(g));
    const float2 f = g - float2(g0);
    const float4 c00 = gFloorTint.Load(int3(clamp(g0, int2(0, 0), lim), 0));
    const float4 c10 = gFloorTint.Load(int3(clamp(g0 + int2(1, 0), int2(0, 0), lim), 0));
    const float4 c01 = gFloorTint.Load(int3(clamp(g0 + int2(0, 1), int2(0, 0), lim), 0));
    const float4 c11 = gFloorTint.Load(int3(clamp(g0 + int2(1, 1), int2(0, 0), lim), 0));
    return lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y);
}
// ...THE LEAN: a family's own colour toward the satellite's, by how much that colour is this ground's (w: the open ground's
// own, or a meadow's beside it under the crowns at its edge; 0 deep in a wide forest -- the satellite saw only crowns there)
// -- grass and bare earth half (their two colours come within half of each other: the patchwork softens into the
// hillside's real colour), the woods' litter and the rock's tops less (a cliff face is in its own shade), moss and sand (a
// lake's bed) not at all. Each 10 cm voxel keeps a shade of its own (+-12%)
float3 floorTinted(float3 albedo, float3 pv, float3 n, uint fam, bool blade)
{
    const float4 t = floorTintAt(pv.xz);
    if (t.w <= 0.0f) return albedo;
    float k = (blade || fam == kGroundGrass || fam == kGroundSoil) ? 0.5f * t.w
            : fam == kGroundLitter ? 0.2f * t.w
            : fam == kGroundRock ? 0.3f * t.w * saturate(n.y * 1.5f)
            : 0.0f;
    k = saturate(k * gClip40.w);
    if (k <= 0.0f) return albedo;
    const int3 vc = int3(floor(pv / gClipLevel[0].y));
    const float jit = 0.88f + 0.24f * frac(sin(dot(float3(vc), float3(39.13f, 11.77f, 83.41f))) * 43758.5453f);
    return lerp(albedo, t.rgb * jit, k);
}

// THE GRASS IN THE TREES' GREEN (user 2026-11-17: "can you make the grass match the color of the trees. the grass terrain
// and strands"): the turf, its strands and the swaying blades (TraceRadiance) take the conifers' own blue-green -- pinegen's
// needles, kPgBG0 (40, 72, 52) and kPgBG1 (58, 92, 68), whose hue is this one -- at each voxel's own brightness, a little
// darker; a sixth of their old hue is kept so the patches still differ. Not the desert oasis's lime (its own ask)
// ...THE NEEDLES' OWN COLOURS, NOTHING YELLOW LEFT (the same evening: "I want to get rid of the yellowish grass strand. it
// looks like dead grass" + "again just use the tree colors as a guide"): no share of the old hue is kept -- a voxel's
// brightness picks its colour between the deep needle (kPgBG0, linear) for the dark ones and the lighter needle (kPgBG1)
// for the bright ones, lifted a little toward the light (a blade in the sun is brighter than a needle in a crown's shade)
float3 grassTreeHue(float3 a)
{
    const float L = dot(a, float3(0.2126f, 0.7152f, 0.0722f));
    const float t = saturate((L - 0.04f) / 0.30f);
    // (the needles' greens with their blue taken down -- the first render, the same evening, under a blue sky's light the
    //  blades read cyan and mint beside the trees; and lifted less in the sun: a pale mint sheet from the air)
    const float3 bg0 = float3(0.0212f, 0.0648f, 0.0262f), bg1 = float3(0.0450f, 0.1100f, 0.0350f);
    // ...DARKER, AS THE TREES ARE (user 2026-11-18: "make the grass a darker green to match the trees"): lifted 0.75-1.05x
    // the needles' greens, not 1.1-1.6x -- about a third darker, the sunlit blade no brighter than the needle it matches
    return lerp(bg0, bg1, t) * (0.75f + 0.3f * t);
}

// THE MEADOW'S OWN COLOURS OVER THE TREES' GREEN (user 2026-11-20, an open meadow one flat green from the air: "blend in the
// satellite photo's own colour more strongly, plus large soft patches of yellow-green and brown, so it's not one flat
// tint"): `tree` is grassTreeHue's green, `pre` the colour before it (the photograph's and the satellite tint's hue, which
// grassTreeHue drops), p the LOCAL point. Two things on top, at the voxel's own brightness:
//   - the PHOTOGRAPH'S HUE back at 35% -- a swale greener, a dry bench tan, where the satellite saw it;
//   - soft PATCHES ~24 m across (7 m inside them) of yellow-green (sun-cured sedge) and of brown (dried grass and earth),
//     world-fixed value noise (gClip10 re-bases the frame) -- big and gentle, never a single yellow blade.
// One noise pair per shaded grass hit (not per step); the swaying blades (TraceRadiance) take the same.
float3 meadowHue(float3 tree, float3 pre, float3 p)
{
    const float lt = max(1e-4f, dot(tree, float3(0.2126f, 0.7152f, 0.0722f)));
    const float lp = max(1e-4f, dot(pre, float3(0.2126f, 0.7152f, 0.0722f)));
    float3 a = lerp(tree, pre * (lt / lp), 0.35f);
    const float2 w = p.xz + gClip10.xy;
    const float n1 = snowPileNoise(w / 24.0f + float2(311.0f, 97.0f)), n2 = snowPileNoise(w / 7.0f + float2(53.0f, 801.0f));
    const float n3 = snowPileNoise(w / 31.0f + float2(907.0f, 433.0f));
    const float yel = smoothstep(0.56f, 0.78f, 0.75f * n1 + 0.25f * n2);
    const float brn = smoothstep(0.60f, 0.80f, 0.7f * n3 + 0.3f * n2) * (1.0f - yel);
    const float la = max(1e-4f, dot(a, float3(0.2126f, 0.7152f, 0.0722f)));
    const float3 yg = float3(0.080f, 0.095f, 0.022f) * (la / 0.090f), br = float3(0.070f, 0.050f, 0.024f) * (la / 0.053f) * 0.95f;
    a = lerp(a, yg, 0.55f * yel);
    return lerp(a, br, 0.5f * brn);
}
// BRYCE'S HOODOOS (the .vbplace's rock 'hoodoos', gClip6.z 4 -- user 2026-11-20 with a photograph of the amphitheater from
// its rim: "this is what bryce canyon should look like"): the Claron Formation's limestone -- a saturated orange-red, beds a
// metre or two thick a shade apart wavering along the face, thinner pink beds and the odd cream-white limestone bed, and
// near the rim (~2,400 m and up) the paler white member taking over. Linear albedo
float3 hoodooRock(float3 p, float along, float vj)
{
    const float asl = canyonAsl(p);
    float3 c = lerp(float3(0.50f, 0.15f, 0.048f), float3(0.66f, 0.26f, 0.095f), wNoise2(float2(along / 35.0f, asl / 2.6f)));
    const float pink = wNoise2(float2(along / 90.0f, asl / 1.6f) + 2.3f);
    c = lerp(c, float3(0.70f, 0.38f, 0.23f), 0.7f * saturate((pink - 0.62f) * 5.0f));
    const float pale = wNoise2(float2(along / 70.0f, asl / 2.4f) + 6.1f);
    c = lerp(c, float3(0.74f, 0.62f, 0.46f), 0.8f * saturate((pale - 0.80f) * 6.0f));
    c = lerp(c, float3(0.68f, 0.54f, 0.39f), 0.5f * saturate((asl - 2420.0f) / 60.0f));   // (the rim's white member: a warm cream, half way -- full strength washed the rim out, 11-20)
    return c * (0.92f + 0.16f * vj);
}
// A STONE'S OWN COLOUR BY THE PLACE'S ROCK (user 2026-11-17, Yellowstone: "will there be orange colors in the terrain?"
// -> "implement 1 and 2"): the talus, the cliffs' stone blocks, the scree and the stones at a face's foot were the Sierra's
// grey granite on every map, so the Grand Canyon of the Yellowstone's yellow and orange walls would have baked grey -- the
// place's rock (the .vbplace's rock, gClip6.z -- the deep cliff faces' palette below) now colours ALL its stone. s0 a
// stone's light-to-dark, s1 its warm-to-cool, s2 its odd one out, each 0..1 (the stone's hash).
//   0 granite: grey, warm or cool, one in eight rust-stained (as it was)
//   1 the Maroon Formation's red beds: maroon mudstone, the odd pale grey-tan sandstone
//   2 Yellowstone's canyon rhyolite: cream and pale yellow to deep ochre, one in four orange or salmon where the iron
//     came through, the odd white of the unaltered rock
// `mean`: the place's average stone (a bounce's colour, the far levels' blend)
float3 rockStone(float s0, float s1, float s2)
{
    const int kind = int(gClip6.z + 0.5f);
    float3 c;
    if (kind == 4)   // (Bryce's Claron: orange to deep orange, one in five a cream limestone stone)
    {
        c = lerp(float3(0.60f, 0.22f, 0.075f), float3(0.42f, 0.13f, 0.045f), s0);
        if (s2 < 0.2f) c = float3(0.72f, 0.60f, 0.45f) * (0.9f + 0.2f * s1);
        return c * (0.92f + 0.16f * s1);
    }
    if (kind == 2)
    {
        c = lerp(float3(0.55f, 0.48f, 0.31f), float3(0.44f, 0.30f, 0.11f), s0);   // cream .. ochre
        if (s2 < 0.18f) c = lerp(float3(0.50f, 0.22f, 0.08f), float3(0.56f, 0.31f, 0.20f), s1);   // orange, salmon
        else if (s2 > 0.94f) c = float3(0.62f, 0.60f, 0.54f);                                      // unaltered, white
        return c * (0.92f + 0.16f * s1);
    }
    if (kind == 1)
    {
        c = lerp(float3(0.10f, 0.05f, 0.045f), float3(0.24f, 0.14f, 0.12f), s0);
        if (s2 < 0.12f) c = float3(0.28f, 0.24f, 0.19f) * (0.85f + 0.3f * s1);   // a sandstone bed's stone
        return c;
    }
    c = lerp(float3(0.085f, 0.085f, 0.082f), float3(0.23f, 0.22f, 0.20f), s0) *
        lerp(float3(1.05f, 1.0f, 0.93f), float3(0.94f, 1.0f, 1.07f), s1);
    if (s2 < 0.12f) c = lerp(c, float3(0.20f, 0.12f, 0.07f), 0.6f);   // rust
    return c;
}
float3 rockStoneMean()
{
    const int kind = int(gClip6.z + 0.5f);
    return kind == 4 ? float3(0.55f, 0.20f, 0.075f) : kind == 2 ? float3(0.47f, 0.36f, 0.19f) : kind == 1 ? float3(0.17f, 0.10f, 0.085f) : float3(0.13f, 0.125f, 0.118f);
}

// the desert's shrub land at a LOCAL point, by level 0's column (a swaying blade stands only there)
bool groundNoSnowAt(float3 p)
{
    const float4 L = gClipLevel[0];
    const int2 col = (int2(floor((p.xz - L.xz) / L.y)) + int2(gClipOff[0].xy)) & (kClipN - 1);
    return gTexNoSnow(gClipH.Load(int4(col, 0, 0)));
}

// THE SLOPE'S OWN SHADE AT A DISTANCE (user 2026-11-18, the far cliffs in wavy white and grey bands: "at a distance the
// cliffs look bad ... looks like maybe LODs... investigate this and make it look better at distance"): a slope is a stair
// of columns, each a lit top and a shaded side; once a voxel is under a pixel the stair's stripes alias into waves -- the
// moire. Past that the SHADING normal (h.ns; the geometry and its ng are untouched) leans over to the slope's own, from the
// columns two either side at the hit's level, by how far under a pixel a voxel has gone: the tops and sides lit alike.
// 0 near (the voxels as they are), 1 by a footprint of ~2.5 voxels
float groundFarBlend(float t) { return saturate((t * groundConeCamera() / gClipLevel[0].y - 0.6f) / 1.9f); }
float3 groundSlopeNormal(int2 c, int lvl)
{
    const float cell = gClipLevel[lvl].y, vs = gClipLevel[0].y;
    const int K = 2;
    // KEPT INSIDE THE LEVEL'S SQUARE (user 2026-11-19, a dark line drawn across the far stone, a ring round you): c is a
    // texel of the toroidal slice, so c +- K at the square's edge wrapped to its FAR side -- heights from 200 m+ away, a
    // wild normal along every level's edge. The neighbours are now clamped to the square (one-sided there)
    const int2 off = int2(gClipOff[lvl].xy);
    const int2 lc = (c - off) & (kClipN - 1);   // (the column in the level's own square, 0..kClipN-1)
    const int x0 = max(lc.x - K, 0), x1 = min(lc.x + K, kClipN - 1), z0 = max(lc.y - K, 0), z1 = min(lc.y + K, kClipN - 1);
    const float hx0 = float(gClipH.Load(int4((int2(x0, lc.y) + off) & (kClipN - 1), lvl, 0)) & 0xFFFFu) * vs;
    const float hx1 = float(gClipH.Load(int4((int2(x1, lc.y) + off) & (kClipN - 1), lvl, 0)) & 0xFFFFu) * vs;
    const float hz0 = float(gClipH.Load(int4((int2(lc.x, z0) + off) & (kClipN - 1), lvl, 0)) & 0xFFFFu) * vs;
    const float hz1 = float(gClipH.Load(int4((int2(lc.x, z1) + off) & (kClipN - 1), lvl, 0)) & 0xFFFFu) * vs;
    return normalize(float3(-(hx1 - hx0) / (float(max(x1 - x0, 1)) * cell), 1.0f, -(hz1 - hz0) / (float(max(z1 - z0, 1)) * cell)));
}

// ...BLENDED ACROSS THE CELLS (user 2026-11-19, a far mountainside of grey squares: "in the distance the rock in the
// mountains looks terrible ... looks like maybe LODs? clean this up"): groundSlopeNormal gives ONE normal a cell, and a far
// level's cell is 6-25 m -- each shaded flat, a square of its own shade beside its neighbours'. Now the four cells round
// the hit point's spot in its level, their normals mixed by where in between it lies (bilinear): the light runs on across
// a cell's edge as the slope does
float3 groundSlopeNormalSmooth(float3 p, int lvl)
{
    const float4 L = gClipLevel[lvl];
    const float2 g = (p.xz - L.xz) / L.y - 0.5f;
    const int2 b = int2(floor(g));
    const float2 f = g - float2(b);
    const int2 off = int2(gClipOff[lvl].xy);
    const float3 n00 = groundSlopeNormal((b + off) & (kClipN - 1), lvl);
    const float3 n10 = groundSlopeNormal((b + int2(1, 0) + off) & (kClipN - 1), lvl);
    const float3 n01 = groundSlopeNormal((b + int2(0, 1) + off) & (kClipN - 1), lvl);
    const float3 n11 = groundSlopeNormal((b + int2(1, 1) + off) & (kClipN - 1), lvl);
    return normalize(lerp(lerp(n00, n10, f.x), lerp(n01, n11, f.x), f.y));
}

Hit groundHit(float3 o, float3 d, float t, float3 n, int2 c, int lvl, Hit h)
{
    const int2 c0 = c;   // (the column -- the rock's block below names a colour c)
    h.hit = true;
    h.t = t;
    h.p = o + d * t;
    h.ng = n;
    h.ns = n;
    const float farW = groundFarBlend(t);   // (see groundSlopeNormal)
    if (farW > 0.0f) h.ns = normalize(lerp(n, groundSlopeNormalSmooth(o + d * t, lvl), farW));   // (smooth across cells, 2026-11-19)
    // THE STAIR'S STEPS DO NOT SHADE EACH OTHER (user 2026-11-19, recordings/v2_edit_002, the talus above the road: "see
    // how the shadows are moving.. this looks wrong"): a slope is a stair of 10 cm columns, and every step's riser cast
    // its shadow on the next tread -- a zebra of dark lines over the whole face, finer than the eye can hold, sliding in
    // bands as the camera went by. Past a few metres, on a slope, a sun / sky ray starts lifted 0.2 m out along the
    // slope's own normal (clear of the stair's teeth): a tree, a boulder, a ridge still shades it; its own steps do not.
    // Flat ground is left alone (the grass blades' contact shadows); near you the voxels keep theirs
    h.stepLift = float3(0.0f);
    h.grassShade = 0.0f;
    {
        const float3 sn = groundSlopeNormal(c, lvl);
        // ...AT EVERY DISTANCE (user 2026-12-12, recordings/v2_edit_003, walking up a talus slope: "the shadows on the rocks in
        // the ground are flickering"): the lift used to ease in from 3 to 8 m from the EYE, so the band where a step's
        // shadow on the next came and went walked over the ground with you -- every tread in it flicking dark and light as
        // you stepped. A ground point is lifted or not by its own slope now, wherever you stand
        const float steep = saturate((0.985f - sn.y) / 0.06f);
        if (steep > 0.0f && gShadowCfg.w > 0.5f) h.stepLift = sn * (0.2f * steep);   // ([L]'s slope smoothing)
    }
    h.held = false;
    // THE VOXEL THE HIT IS ON, not the point (2026-10-10, user: "theres a bug in the terrain,
    // its flickering"): a hit lies ON a face, exactly between two voxels, so floor(h.p / cell)
    // took either one by a rounding -- and the per-voxel shade, needle flecks and pale grains
    // hashed off it flipped between neighbours from frame to frame as the camera moved
    // (single voxels blinking dark). Half a voxel in along the face's normal is always the
    // hit voxel itself -- the strand rows below already do this.
    const float3 pv = h.p - n * (0.5f * gClipLevel[0].y);
    h.hurt = 0.0f;
    h.fade = 0.0f;
    h.moved = float3(0.0f);   // the ground never moves: the static reprojection is exact
    const uint hv0 = gClipH.Load(int4(c, lvl, 0));
    // (a FAR-FOREST column, family 6, keeps its ground's own family in bits 16..18)
    const bool canopyCol = gTexCanopyCol(hv0);
    const uint fam = gTexWet(hv0) ? kGroundSand : canopyCol ? (hv0 >> 16) & 7u : (hv0 >> 19) & 7u;   // a lake's bed is sand
    uint packed = fam == kGroundRock ? kRock : fam == kGroundSand ? kSand : fam == kGroundSoil ? kSoil0
                : (fam == kGroundGrass || fam == kGroundMoss) ? kGrass0 : kLitter0;
    // A GRASS STRAND'S VOXEL (above its column's ground) reads the blade ramp
    bool flowerHead = false;
    // (a strand past the fade is not there -- strandGone, as the walk's)
    const float cellL = gClipLevel[clamp(lvl, 0, 8)].y;
    const uint strandLen = (lvl < 3 && gTexStrand(hv0) != 0u && strandGone(int2(floor((pv.xz + gClip10.xy) / cellL)), cellL))
                               ? 0u : gTexStrand(hv0);
    // (levels 0..2 since 2026-11-22 -- ClipGround::texelAt's kStrandRings: the next two rings stand blades too, so the
    //  grass's shadows reach ~4x as far; a row is the same 10 cm on every level)
    if (lvl < 3 && strandLen != 0u)
    {
        const uint ground = hv0 & 0xFFFFu;
        const float row = floor((h.p.y - n.y * 0.5f * gClipLevel[0].y - gClip0.x) / gClipLevel[0].y);
        if (row >= float(ground))
            packed = kGrass0 | ((1u + (ground >> kStrandRowShift) % kStrandPhases) << kTriStrandShift);
        // A FLOWER (strand 6 / 7, ClipGround::texelAt): its top voxel is the head
        if (strandLen >= 6u && row >= float(ground + strandLen - 1u)) flowerHead = true;
    }
    // (for the snow that lies -- see Hit::kind: the ground, a blade if a strand's voxel, the voxel in the world)
    // A VOXEL OF THE SNOW'S PILE (snowPileRows): over the ground and under the pile's top -- snow, not a blade
    bool pileSnow = false;
    if (lvl == 0 && gWalkCamRay && gParams.snowOffset.w > 0.0f)
    {
        const uint rows = snowPileRows(hv0, pv.xz);
        const float rowP = floor((pv.y - gClip0.x) / gClipLevel[0].y);
        pileSnow = rows > 0u && rowP >= float(hv0 & 0xFFFFu) && rowP < float((hv0 & 0xFFFFu) + rows);
        if (pileSnow) packed = packed & ~(kTriStrandMask << kTriStrandShift);
    }
    h.kind = KIND_TERRAIN;
    h.shelter = (fam == kGroundLitter || fam == kGroundMoss) ? 0.25f : fam == kGroundRock ? 0.7f : 1.0f;   // (as snowPileRows)
    h.blade = ((packed >> kTriStrandShift) & kTriStrandMask) != 0u;
    // NO STAIR LIFT ON THE GRASS (user 2026-11-22: "theres still a grass blade shadow you are missing" / "you seem to have
    // 2 different shadow types on the blades of grass"): the lift above starts a slope's sun ray 0.2 m off the ground
    // past 3-8 m from the eye -- over a short blade's top, so on any hillside the sward's shadows were whole near you
    // and thin or gone past that, a ring that walked with you. Where blades stand (the grass's family, a stranded
    // column or a blade's own voxel, on the levels that carry them) the ray starts on the ground at every distance:
    // one shadow for the grass. Rock, talus, soil and duff keep the lift -- the stair's zebra it was made for
    if (lvl < 3 && (fam == kGroundGrass || strandLen != 0u || h.blade)) h.stepLift = float3(0.0f);
    // THE SWARD'S SHADE WHERE ITS BLADES ARE NOT DRAWN (user 2026-11-22, recordings/v2_edit_009: the meadow speckled and
    // darker by its blades' shadows near the camera, and smooth and BRIGHTER past ~160 m -- a line that walked with you,
    // and from the air the whole meadow bright): a meadow hit on a coarse block (gWalkHitMip > 0: no blade there to
    // shade the ground) is marked, and its sunlight cut by the share the blades shade (sampleSunSplit). Only where blades
    // would stand -- the rings that carry them, the grass's family, not a strand faded out
    if (gWalkHitMip > 0 && lvl < 3 && fam == kGroundGrass && !gTexWet(hv0) && !gTexSnow(hv0)) h.grassShade = 1.0f;
    h.voxP = pv;
    {   // (its top: the ground's rows stand on gClip0.x, a row a voxel)
        const float s = gClipLevel[0].y;
        h.voxTop = float3(pv.x, gClip0.x + (floor((pv.y - gClip0.x) / s) + 1.0f) * s, pv.z);
    }
    const uint shade = groundShade(packed, h.p, n);
    V6Material L = gMaterials[gParams.matBase + shade];
    // THE PHOTOGRAPH'S COLOUR (the Kebler prototype, 2026-10-10, "the dirt/grass ...
    // looks a little stale"): each column leans toward the NAIP photo's colour of its
    // metre (texel bits 29..31), every voxel a touch lighter or darker than the next,
    // so a hillside carries its real dry patches, green swales, roads and scree
    {
        // (a BLADE on the desert's floor -- the oasis's sward, class 11 -- leans to the wood's own green photograph colour,
        //  not the desert's tan under it: user 2026-10-25, "the grass doesnt seem to be colored correctly ... it only
        //  colors within distance" -- the swaying blades near the eye take the same, TreeStream::grassUpdate)
        const float4 pc = gTexWet(hv0) ? float4(0.0f) : gPhoto[(h.blade && gTexNoSnow(hv0)) ? 2u : (hv0 >> 29)];
        if (pc.w > 0.5f && !flowerHead)
        {
            const int3 vc = int3(floor(pv / gClipLevel[0].y));
            const float jit = 0.88f + 0.24f * frac(sin(dot(float3(vc), float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
            const bool blade = ((packed >> kTriStrandShift) & kTriStrandMask) != 0u;   // a grass strand's voxel
            // (litter lightly: over a wood the photograph is the CANOPY, not the floor)
            // (SAND none: a sand column is a lake's BED, and over a lake the photograph is the WATER -- a
            //  drained lake, the WORLD box's water off, wore it as a black floor, 2026-10-11)
            // (GRASS GROUND as its blades: user 2026-10-25, "make the terrain baked grass match the grass strands laying
            //  ontop of it" -- it leaned 0.6 to the photograph, its blades 0.25)
            float k = fam == kGroundSand ? 0.0f : fam == kGroundRock ? 0.45f : (fam == kGroundLitter || fam == kGroundMoss) ? 0.15f
                    : (blade || fam == kGroundGrass) ? 0.25f : 0.6f;
            // (the OASIS'S grass far off -- a class-11 column past level 0 is grass, ClipGround -- its own lime green, as
            //  its blades and the palms' leaves: user 2026-10-25, "make the olive green terrain at a distance a lighter
            //  lime green like the grass in the pine forest or the leaves of the palm tree")
            if (fam == kGroundGrass && gTexNoSnow(hv0)) k = 0.0f;
            // (the photograph is DISPLAY-stretched -- a tan slope reads near white -- so
            // its colour is taken at about half, the brightness real soil and grass have)
            L.albedo = lerp(L.albedo, pc.rgb * 0.5f * jit, k);
            // and the litter, which barely leans to the canopy's colour, its own grain
            if (fam == kGroundLitter) L.albedo *= lerp(1.0f, jit * jit, 0.7f);
        }
    }
    // ...AND ITS FLOOR AS v1.5's WAS (user 2026-10-25, v1.5's desert as the picture: "heres the desert we want"): the
    // SAND stays the pale cream sand, a breath of the photograph through it; the EARTH -- the hills, where Organ Pipe's
    // photograph is its browns -- takes that colour (kDesertPhoto, at about half: the photograph is display-stretched,
    // as Tahoe's); the darker browns are the pavement's pebbles and the rock (the volcanic block below)
    // (not its BLADES: the oasis's sward stands on the desert's own floor, user 2026-10-25: "keep it the desert terrain.
    //  just add grass on top" -- a blade is the grass's green)
    // A DIFFUSE BOUNCE TAKES THE GROUND'S PLAIN COLOUR (2026-11-12 night, "pursue deep optimizations"): the light a bounce
    // carries off the ground is its colour averaged over a hemisphere -- the joints, streaks, needle flecks, grains and
    // stones below change nothing you can see in it, and were run at every bounce vertex of every pixel. Measured,
    // three interleaved pairs: 14.1 / 15.1 / 15.1 ms of trace with, 15.0 / 16.4 / 16.1 without. The camera's own hits
    // and a mirror's (a lake's reflection: gGroundLite is off down a specular chain) keep every detail. Kept for all:
    // the photograph's colour above, the desert's and the canyon's colours, turned earth, snow, water.
    // gClip32.z 1 = off (V2_NO_GROUND_LITE)
    const bool lite = gGroundLite && !gWalkCamRay && gClip32.z < 0.5f;
    // THE FLOOR'S SATELLITE TINT (floorTint): not on a lake, snow, the desert's floor, a far forest's canopy, turned earth or a
    // dug hole (each keeps its own), nor a flower; the grass after its patch green below (the turf as its swaying blades,
    // TraceRadiance's), except on a bounce, which has no patch green
    const bool tintable = !gTexWet(hv0) && !gTexSnow(hv0) && !gTexNoSnow(hv0) && !canopyCol && !gTexDug(hv0) &&
                          ((hv0 >> 25) & 1u) == 0u && !flowerHead && !pileSnow;
    const bool tintGrassLate = !lite && (fam == kGroundGrass || h.blade);
    if (tintable && !tintGrassLate) L.albedo = floorTinted(L.albedo, pv, n, fam, h.blade);
    const bool treeHued = (fam == kGroundGrass || h.blade) && !flowerHead && !pileSnow && !gTexWet(hv0) && !gTexNoSnow(hv0) &&
                          !gTexSnow(hv0) && !gTexDug(hv0) && !canopyCol && ((hv0 >> 25) & 1u) == 0u;   // (grassTreeHue)
    if (lite && treeHued) L.albedo = meadowHue(grassTreeHue(L.albedo), L.albedo, pv);   // (a bounce: the same green)
    if ((fam == kGroundSand || fam == kGroundSoil) && gTexNoSnow(hv0) && !flowerHead && !h.blade)
    {
        const float3 dc = kDesertPhoto[(hv0 >> 29) & 7u];
        // (its shade by soft ~1.5 m patches, not voxel to voxel: "no jittery noise in the terrain", 2026-10-25)
        if (fam == kGroundSoil) L.albedo = lerp(L.albedo, dc * (0.48f + 0.14f * wNoise2(h.p.xz / 1.5f)), 0.8f);
        else L.albedo = lerp(L.albedo, dc * 0.62f, 0.15f);
    }
    // THE DESERT'S ROCK IS VOLCANIC (user 2026-10-25: "add rocks to the desert. but the rocks are different then the pine
    // forest"): its outcrops and talus are the Ajo Range's rhyolite and andesite (v1.5's world/desertstone.h, the
    // boulders' own palette) -- pink-buff where freshly broken, dark brown-black under desert varnish, by ~2 m patches and
    // voxel to voxel -- not the Sierra's granite grey the photograph's ramp gives (it has no warm desert tones)
    if (fam == kGroundRock && gTexNoSnow(hv0) && !flowerHead)
    {
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vh = frac(sin(dot(float3(vc), float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
        const float varnish = saturate(0.68f + 0.9f * (wNoise2(h.p.xz / 2.2f) - 0.5f) + 0.25f * (vh - 0.5f));   // (mostly dark)
        const float3 fresh = lerp(float3(0.62f, 0.48f, 0.38f), float3(0.50f, 0.44f, 0.46f), vh * vh);   // rhyolite, andesite
        const float3 dark = lerp(float3(0.17f, 0.13f, 0.11f), float3(0.32f, 0.21f, 0.14f), vh);        // the varnish
        L.albedo = lerp(fresh, dark, varnish) * (0.9f + 0.2f * vh);
    }
    // THE MOUNTAINS' ROCK, JOINTED AND WEATHERED (user 2026-11-12, a North Cascades cliff beside a climbing photo: "make
    // the cliffs and edges look more rocky"): not one grey sheet -- on the photograph's grey, a face's own structure, read
    // along the face (u, the horizontal across it) and down it (y), at each 10 cm voxel's middle so it stays voxels:
    // vertical joints (dark cracks every ~1.5-2.5 m, wandering), water streaks down the face (dark, long and thin), faint
    // bedding ledges, warm and cool patches of the stone itself, and lichen -- yellow-ochre and rust -- in clumps
    // TALUS (ClipGround::texelAt, user 2026-11-17: "Im still not happy with the look of the bare patches" + "it looks good
    // when stone is in the mixture"): a rock column's floor kind 1 -- the mountain's bare ground under 50 degrees, broken
    // stones ~0.7 m across (screeStone, cell 7, texelAt's bumps the same stones): each a weathered grey of its own, light to
    // dark, warm or cool, one in eight rust-stained; dark lichen crusts and the odd pale green-grey rosette on its top, its
    // sides in their own shade, near-black cracks between. Far off (level 2 out, a column wider than a stone) their average,
    // by the stone under the hit so it still breaks up. A ~23 / 41 m drift over it all, as the living floor's
    const bool screeK = fam == kGroundSoil && ((hv0 >> 22) & 3u) == 3u && gTexStrand(hv0) == 0u && !h.blade;   // (one rock, 2026-11-19)
    const bool talusK = ((fam == kGroundRock && ((hv0 >> 22) & 3u) == 1u) || screeK) && !gTexSnow(hv0) && !gTexNoSnow(hv0) &&
                        !gTexWet(hv0) && !canopyCol && !flowerHead;
    if (lite && talusK) L.albedo = rockStoneMean();   // (a bounce: the stones' average -- the place's rock)
    else if (lite && fam == kGroundRock && !gTexNoSnow(hv0) && !gTexSnow(hv0))   // (the rock's own average under its detail --
        L.albedo = lerp(L.albedo * 0.8f, rockStoneMean(), 0.85f);              //  the stone blocks' since 2026-11-17)
    if (!lite && talusK)
    {
        const float vs = gClipLevel[0].y;
        const int2 wc = int2(floor((pv.xz + gClip10.xy) / vs));
        const int vy = int(floor((pv.y - gClip0.x) / vs));
        const uint vh = cliffHash(wc.x, vy, wc.y ^ 0x7A1D);
        const float r0 = float(vh & 1023u) / 1023.0f, r1 = float((vh >> 10) & 1023u) / 1023.0f;
        bool crack;
        // THE COLUMN'S OWN STONE, AS ITS RELIEF HAS IT (user 2026-11-18, a talus field with its dark cracks lying flat among
        // the stones: "carve out the rocks one voxel deep. where the dark grey voxels are that are dividing the rocks"):
        // texelAt raises each stone 1-3 voxels over the cracks -- screeStone3 asked at the column's BASE (its top less that
        // raise) -- but the colour was asked at the HIT's own height, a voxel or three up: often another stone or a crack, so
        // dark cracks lay on raised tops and the carved columns between came out stone-coloured. Here the base is found back
        // from the column's top (level 0, where the raise is; a talus column has no rib): the raise b, 0 to 3, that the stone
        // at top - b itself gives. A crack is then exactly a carved column, a stone exactly a raised one, sides and all
        // (...SINCE THE SAME EVENING, TOLD BY THE TOP ITSELF -- "now theres too much dark grey on the talus texture": guessing
        //  the raise back took many raised stones for cracks. texelAt now picks each raise so that the stone at the column's
        //  TOP gives it, so the top's stone is the column's, exactly)
        // ...BUT ONLY THE COLUMN'S TOP STONE (user 2026-11-18, a cliff of talus in vertical streaks: "the pattern on steep cliffs
        // are not correct.... make them like the talus on regular ground"): a cliff column's side runs many voxels down, and
        // the top's one stone coloured all of it -- a streak per column. The top's stone is the column's within its raise (the
        // top 3 voxels); under that, the 3D stones by the voxel's own height, which break up with height as they do across
        const int topV = int(hv0 & 0xFFFFu);
        const int baseY = (lvl == 0 && !gTexDug(hv0) && vy >= topV - 3) ? topV : vy;
        float sEdge;
        const uint st = screeStone3(int3(wc.x, baseY, wc.y), crack, kRockCell, kRockCrackW, sEdge);   // (3D: a cliff's stones not streaked)
        const float s0 = float(st >> 22) / 1023.0f, s1 = float((st >> 12) & 1023u) / 1023.0f, s2 = float((st >> 2) & 1023u) / 1023.0f;
        const float2 wxz = (float2(wc) + 0.5f) * vs;
        float3 tc = rockStone(s0, s1, s2);   // (the place's rock -- rockStone)
        if (n.y > 0.5f)
        {
            const float li = wNoise2(wxz / 0.35f + s1 * 17.0f);
            if (li > 0.68f) tc *= 0.55f;                                                 // a dark crust
            else if (li < 0.1f) tc = lerp(tc, float3(0.20f, 0.23f, 0.17f), 0.7f);        // a pale rosette
        }
        else
        {
            tc *= lerp(0.72f, 1.0f, farW);   // a stone's side (...its own shade gone at a distance -- groundFarBlend)
            // A CLIFF'S STONES BULGE OUT OF IT (user 2026-11-19: "the texture should show the rocks coming out of the cliff
            // side... just like the rocks behave when its on flat terrain"): a column only rises, so a face's stones cannot
            // stand out of it as the flat's stand up -- they are SHAPED BY THEIR LIGHT here: the shading normal leans
            // outward toward each stone's rim (away from its middle -- the way its edge distance falls, sampled a voxel
            // either way along the face), none on its crown, so each catches the sun as a rounded lump. Near only (farW)
            if (farW < 1.0f && abs(n.y) < 0.5f && !crack)
            {
                const int3 tg = int3(int(round(n.z)), 0, -int(round(n.x)));   // (along the face, level)
                bool cq;
                float e0, e1, e2, e3;
                const uint u0 = screeStone3(int3(wc.x, baseY, wc.y) + int3(tg.x, 0, tg.z), cq, kRockCell, kRockCrackW, e0);
                const uint u1 = screeStone3(int3(wc.x, baseY, wc.y) - int3(tg.x, 0, tg.z), cq, kRockCell, kRockCrackW, e1);
                const uint u2 = screeStone3(int3(wc.x, baseY + 1, wc.y), cq, kRockCell, kRockCrackW, e2);
                const uint u3 = screeStone3(int3(wc.x, baseY - 1, wc.y), cq, kRockCell, kRockCrackW, e3);
                float2 g = float2(e0 - e1, e2 - e3);   // (toward the stone's middle, in the face: along, up)
                const float gl = length(g);
                if (gl > 1e-3f)
                {
                    g /= gl;
                    const float rim = 1.0f - saturate((sEdge - kRockCrackW) / 2.8f);   // (1 at its edge, 0 on its crown)
                    const float3 T = float3(tg);
                    // (GENTLER, AND NEVER TURNED FROM THE EYE -- user 2026-11-19, black slivers down the cliffs: "theres black
                    //  artifacts in the stone cliffs": at 1.1 a rim's normal leant ~48 degrees, and where it leant away from
                    //  the camera the surface shaded black. Now 0.55 (~29 degrees), and a lean that would face less than
                    //  ~20 degrees toward the eye is taken back to the face's own normal)
                    const float3 lean = -(T * g.x + float3(0.0f, 1.0f, 0.0f) * g.y) * (0.55f * rim);
                    float3 nb = normalize(n + lean);
                    if (dot(nb, -d) < 0.35f) nb = n;
                    h.ns = normalize(lerp(nb, h.ns, farW));
                }
            }
        }
        tc *= 0.9f + 0.2f * r0;
        // ...ROUNDED, NOT CUT (user 2026-11-18, "improve the talus texture"): a stone darker toward its rim and lightest on its
        // crown -- the light falling off a rounded top -- by how far in from its edge the voxel is; and a fine grain across it
        tc *= lerp(0.8f, 1.08f, saturate((sEdge - kRockCrackW) / 2.8f));
        tc *= 0.95f + 0.1f * frac(sin(dot(float3(wc.x, vy, wc.y), float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
        // (the seam a DARK STONE GREY, not near-black -- user 2026-11-19: "less dark grey in between the rocks")
        if (crack) tc = rockStoneMean() * (0.42f + 0.16f * r1);
        if (lvl >= 2) tc = lerp(tc, rockStoneMean() * (0.8f + 0.4f * s0), 0.65f);
        const float3 drift = (0.88f + 0.24f * wNoise2(wxz / 23.0f)) * lerp(float3(1.05f, 1.0f, 0.93f), float3(0.95f, 1.0f, 1.06f), wNoise2(wxz / 41.0f + 5.3f));
        tc *= drift;
        // FAR OFF, THE STONES' AVERAGE (user 2026-11-28, a far peak's talus in a lattice of dark dots: "at a distance the
        // LODs are noticable... refine them a bit"): a stone is ~0.7 m and its seam a voxel; once a pixel's footprint is a
        // good part of a stone, one pixel in a few lands on a seam and the rest on stones -- the seams alias into a regular
        // grid of dark specks (the lvl >= 2 blend above still left them 35% dark). From a 25 cm footprint to 75 cm the
        // stones and seams go over to their mean under the same 23 / 41 m drift -- the slope keeps its broad light and dark
        const float stoneFar = saturate((t * groundConeCamera() - 0.25f) / 0.5f);
        if (stoneFar > 0.0f) tc = lerp(tc, rockStoneMean() * drift, stoneFar);
        L.albedo = tc;
        L.roughness = 0.9f;
    }
    // THE HOT GROUND (tools/thermal_paint.py -- user 2026-11-17, Yellowstone: "will there be orange colors in the terrain?"
    // -> "implement 1 and 2"): a geyser basin's bare ground inside the USGS / NPS thermal-area map, the sand family with its
    // kind in bits 22..23 (ClipGround::texelAt, cover class 13). 1 SINTER: the white-grey crust, cream by ~1.7 m patches,
    // grey where it is wet (~6 m), the odd speck of sulfur yellow. 2 ORANGE MATS round the hot pools and down their
    // runoff: yellow-orange to orange in ~1.7 m streaks, rust where it thickens. 3 BROWN MATS further out: brown, the odd
    // olive-green film. A little sheen on the wet mats. Per 10 cm voxel by an integer hash of its WORLD column
    const uint hotK = (fam == kGroundSand && !gTexWet(hv0) && !canopyCol && !flowerHead && !gTexSnow(hv0) && !gTexDug(hv0))
                          ? (hv0 >> 22) & 3u : 0u;
    if (lite && hotK != 0u)
        L.albedo = hotK == 1u ? float3(0.54f, 0.52f, 0.47f) : hotK == 2u ? float3(0.60f, 0.32f, 0.07f) : float3(0.33f, 0.19f, 0.07f);
    if (!lite && hotK != 0u)
    {
        const float vs = gClipLevel[0].y;
        const int2 wc = int2(floor((pv.xz + gClip10.xy) / vs));
        const uint vh = cliffHash(wc.x, int(floor((pv.y - gClip0.x) / vs)), wc.y ^ 0x4073);
        const float r0 = float(vh & 1023u) / 1023.0f, r1 = float((vh >> 10) & 1023u) / 1023.0f;
        const float2 wxz = (float2(wc) + 0.5f) * vs;
        const float m1 = wNoise2(wxz / 1.7f), m2 = wNoise2(wxz / 6.0f + 3.3f), m3 = wNoise2(wxz / 0.6f + 9.1f);
        float3 hc;
        if (hotK == 1u)
        {
            hc = lerp(float3(0.50f, 0.49f, 0.46f), float3(0.62f, 0.58f, 0.50f), m1);
            if (m2 > 0.72f) hc = lerp(hc, float3(0.38f, 0.37f, 0.35f), 0.6f);              // wet crust, grey
            if (m3 > 0.88f && r1 < 0.5f) hc = float3(0.60f, 0.52f, 0.16f);                 // sulfur
            L.roughness = 0.85f;
        }
        else if (hotK == 2u)
        {
            hc = lerp(float3(0.66f, 0.42f, 0.08f), float3(0.58f, 0.22f, 0.05f), smoothstep(0.3f, 0.7f, m1));
            hc = lerp(hc, float3(0.42f, 0.15f, 0.05f), 0.6f * saturate((m2 - 0.6f) * 3.0f));   // rust where it thickens
            L.roughness = 0.45f;
        }
        else
        {
            hc = lerp(float3(0.30f, 0.15f, 0.06f), float3(0.40f, 0.24f, 0.09f), m1);
            if (m2 > 0.7f) hc = lerp(hc, float3(0.20f, 0.22f, 0.08f), 0.6f);              // an olive-green film
            L.roughness = 0.55f;
        }
        L.albedo = hc * (0.92f + 0.16f * r0);
        L.translucency = 0.0f;
    }
    if (!lite)
    {
    if (fam == kGroundRock && !talusK && !gTexNoSnow(hv0) && !gTexSnow(hv0) && !flowerHead && !gTexWet(hv0) && gClip30.z < 0.5f)
    {
        const float vs = gClipLevel[0].y;
        const int3 vc = int3(floor(pv / vs));
        const float3 q = (float3(vc) + 0.5f) * vs;
        const float vh = frac(sin(dot(float3(vc), float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
        const float2 across = abs(n.y) < 0.5f ? normalize(float2(-n.z, n.x)) : float2(0.7071f, 0.7071f);
        const float u = dot(q.xz, across);
        const float y = q.y;
        float3 c = L.albedo;
        // the stone's own patches: cool grey to a warm tan (the photograph is display-stretched -- taken at ~0.85)
        const float warm = wNoise2(float2(u / 7.0f, y / 9.0f));
        c = lerp(c * 0.85f, float3(0.36f, 0.32f, 0.26f), 0.35f * warm);
        // vertical joints: thin dark cracks, their line wandering with height
        // (RESTORED 2026-11-12 evening -- user: "cliffs look terrible. restore them" after a broken-block try without them)
        // ...NOT A GRID (user, same evening: "the shapes are all exactly the same. needs way more variety"): the joints'
        // spacing wanders 1.2..4.5 m by ~25 m patches, a joint runs only in stretches (it breaks off and starts again),
        // and the bedding's spacing (1.6..6 m) and presence the same -- was every 1.9 m and every 3.1 m, everywhere
        const float jsp = 1.2f + 3.3f * wNoise2(float2(u / 25.0f + 3.7f, y / 30.0f));
        const float jx = u / jsp + 0.8f * wNoise2(float2(u / 6.0f, y / 5.0f)) + 0.25f * wNoise2(float2(u / 1.3f, y / 1.1f));
        const float jOn = smoothstep(0.35f, 0.55f, wNoise2(float2(u / 2.5f + 11.3f, y / 4.0f)));
        float joint = frac(jx);
        if (jOn < 0.5f) joint = 1.0f;
        if (joint < 0.06f) c *= 0.42f + 0.25f * vh;
        else if (joint < 0.1f) c *= 0.75f;   // (its shadowed lip)
        // water streaks: long, thin, dark, running down the face
        const float st = wNoise2(float2(u / 0.8f, y / 16.0f));
        c *= lerp(1.0f, 0.55f, smoothstep(0.6f, 0.84f, st));
        // bedding: faint ledges across the face, by stretches
        const float bsp = 1.6f + 4.4f * wNoise2(float2(u / 35.0f, y / 28.0f + 5.1f));
        const float bOn = wNoise2(float2(u / 6.0f + 2.9f, y / 3.0f));
        if (bOn > 0.5f && frac(y / bsp + 0.6f * wNoise2(float2(u / 9.0f, y / 7.0f))) < 0.03f) c *= 0.72f;
        // lichen clumps: yellow-ochre, the odd rust
        const float li = 0.65f * wNoise2(float2(u / 2.4f, y / 2.0f)) + 0.35f * wNoise2(float2(u / 0.7f, y / 0.6f));
        // ...DARKER GREY, NOT YELLOW (user 2026-11-12: "remove those yellow staines. make them darker grey"): the same
        // clumps, now weathered stone a shade darker than the face -- was ochre (0.48, 0.40, 0.10) and rust (0.42, 0.22, 0.07)
        if (li > 0.62f && joint >= 0.12f)
        {
            c = lerp(c, c * (0.55f + 0.1f * vh), saturate((li - 0.62f) / 0.12f) * 0.8f);
        }
        L.albedo = c * (0.9f + 0.2f * vh);
        // ...THE SAME BROKEN STONE AS THE TALUS (user 2026-11-17, a smooth grooved cliff beside the road's talus: "make the
        // cliffs have the same rocky texture"): the face is coloured by the very blocks ClipGround::texelAt now stands out
        // of it (screeStone, cell 6 -- a column's block, so the colour and the relief agree): each its own weathered grey,
        // warm or cool, the odd rust stain, near-black seams between; on a face the block is cut into courses 0.4..0.9 m
        // high with dark horizontal seams (stacked rock, not a vertical stripe a column), lichen on the tops; the water
        // streaks down the face kept over it. Mostly the stone; a little of the old jointed face under it
        {
            const int2 wcol = int2(floor((pv.xz + gClip10.xy) / vs));
            bool seam;
            const uint blk = screeStone(wcol, seam, 6, 1.0f);
            const float b0 = float(blk >> 22) / 1023.0f, b1 = float((blk >> 12) & 1023u) / 1023.0f, b2 = float((blk >> 2) & 1023u) / 1023.0f;
            float3 sc = rockStone(b0, b1, b2);   // (the place's rock -- rockStone)
            if (abs(n.y) < 0.5f)
            {
                const float bh = 0.4f + 0.5f * b1;
                const float yy = pv.y / bh + 3.0f * b2;
                const uint rh = cliffHash(int(blk & 0xFFFFu), int(floor(yy)), 77);
                sc *= 0.82f + 0.36f * float(rh & 255u) / 255.0f;   // each course its own shade
                if (frac(yy) < 0.1f) sc *= 0.35f;                   // the seam under it
                sc *= 0.8f;                                          // a face in its own shade
                sc *= lerp(1.0f, 0.55f, smoothstep(0.6f, 0.84f, st));   // the water streaks
            }
            else
            {
                const float li = wNoise2((float2(wcol) + 0.5f) * vs / 0.35f + b1 * 17.0f);
                if (li > 0.68f) sc *= 0.55f;
                else if (li < 0.1f) sc = lerp(sc, float3(0.20f, 0.23f, 0.17f), 0.7f);
            }
            if (seam) sc = float3(0.022f, 0.02f, 0.018f) * (0.8f + 0.4f * vh);
            L.albedo = lerp(L.albedo, sc * (0.9f + 0.2f * vh), 0.85f);
        }
        // THE STONE INTO THE GROUND (user 2026-11-17, a pale outcrop standing sheer out of the forest floor: "you still need
        // to blend the cliff stone better with the terrain"): near the eye, a face's foot -- a side voxel within 0.9 m over
        // the ground beside it -- takes the earth splashed up it (moss under the trees), fading up the face; and a top under
        // the crowns lies under needles and moss in patches, so the rock sits IN the floor rather than on it
        if (lvl == 0)
        {
            const float4 ft = floorTintAt(pv.xz);
            const float under = ft.w >= 0.0f ? saturate(1.0f - ft.w) : 0.3f;   // (how shut the crowns are over it)
            if (abs(n.y) < 0.5f)
            {
                const int2 cn = (c0 + int2(int(round(n.x)), int(round(n.z)))) & int2(kClipN - 1, kClipN - 1);
                const uint hn = gClipH.Load(int4(cn, lvl, 0));
                const float above = pv.y - (gClip0.x + float(hn & 0xFFFFu) * vs);
                if (above < 0.9f)
                {
                    float k2 = saturate(1.0f - above / 0.9f);
                    k2 = k2 * k2 * (0.65f + 0.35f * vh);
                    const float3 stain = wNoise2(q.xz / 0.7f + q.y) < under ? float3(0.045f, 0.075f, 0.03f) : float3(0.07f, 0.055f, 0.04f);
                    L.albedo = lerp(L.albedo, stain, 0.85f * k2);
                }
            }
            else if (under > 0.25f)
            {
                const float m = 0.7f * wNoise2(q.xz / 0.9f) + 0.3f * vh;
                if (m < 0.5f * under)
                    L.albedo = vh < 0.5f ? float3(0.05f, 0.085f, 0.03f) * (0.8f + 0.4f * vh) : float3(0.11f, 0.07f, 0.04f) * (0.8f + 0.4f * vh);
            }
        }
        L.roughness = 0.9f;
    }
    // THE LAKE'S BED AS TAHOE'S IS (user 2026-10-14: "add ... deep water moss beds"): a wet column's bed (sand by its
    // family) is MOSS 50..150 m down, Tahoe's deep-water moss beds, in patches -- dark greens no diver's light has bleached.
    // (The cobble beds and the algae film on them went the same day: "remove cobble and pebble beds".)
    if (gTexWet(hv0) && !flowerHead)
    {
        const float depthM = float(gTexWater(hv0)) * gClipLevel[0].y;
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vh = frac(sin(dot(float3(vc), float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
        const float vh2 = frac(vh * 37.17f + 0.31f);
        const float mossW = saturate((depthM - 50.0f) / 10.0f) * saturate((150.0f - depthM) / 15.0f);
        if (mossW > 0.0f && mossW * (0.6f * wNoise2(h.p.xz / 9.0f) + 0.4f * wNoise2(h.p.xz / 2.3f)) > 0.38f && vh2 < 0.88f)
        {
            L.albedo = lerp(float3(0.07f, 0.17f, 0.06f), float3(0.15f, 0.29f, 0.09f), vh);
            L.roughness = 0.9f;
        }
    }
    // ...AND ITS PATCH'S GREEN (2026-10-11, "multiple color patches of different green shades"):
    // texel bits 22..23 -- ClipGround::texelGreen / kBladeGreen, the swaying blades' own tint
    // (and a blade on the desert's floor -- the oasis's sward, 2026-10-25 -- as any meadow's; and the GROUND under a
    //  blade, its own column's patch green, so the sward and its turf are one colour -- "make the terrain baked grass match
    //  the grass strands laying ontop of it")
    // (...AND THE BLADELESS GRASS GROUND, at every level, a little under a blade's -- the ecological floor, 2026-11-17:
    //  ClipGround::texelAt gives it its patch's green, damp swales lush, wet hollows the sedges' blue-green, dry rises and
    //  a dry meadow's thatch the cured olive)
    if ((fam == kGroundGrass || (h.blade && gTexNoSnow(hv0))) && !flowerHead && !gTexWet(hv0) && !canopyCol)
    {
        const uint g = (hv0 >> 22) & 3u;
        const float gk = (h.blade || (lvl == 0 && gTexStrand(hv0) != 0u)) ? 1.0f : 0.35f;
        float3 gm = float3(1.0f, 1.0f, 1.0f);
        if (g == 1u) gm = float3(0.62f, 1.20f, 0.58f);
        else if (g == 2u) gm = float3(0.42f, 0.82f, 0.66f);
        else if (g == 3u) gm = float3(1.22f, 1.06f, 0.52f);
        L.albedo *= lerp(float3(1.0f, 1.0f, 1.0f), gm, gk);
    }
    if (tintable && tintGrassLate) L.albedo = floorTinted(L.albedo, pv, n, fam, h.blade);   // (the grass's -- see above)
    if (treeHued) L.albedo = meadowHue(grassTreeHue(L.albedo), L.albedo, pv);   // (the trees' green -- see grassTreeHue; the meadow's patches -- meadowHue)
    // BARE EARTH IS EARTH (2026-10-10): the photograph took a dry slope near white and
    // the dirt came out cream, a beach. The Elk Mountains' soils are grey-brown off
    // the shale and red-brown off the volcanics: the dirt leans to one of the two by a
    // ~9 m patch, each voxel a touch damper or drier than the next
    // ...AND THE FLOOR BETWEEN THE BLADES is thatch and earth, not the photograph's
    // bright straw: a dry meadow's open floor read as sand (2026-10-10)
    // ...TAKEN OFF (user 2026-10-25: "make the terrain baked grass match the grass strands laying ontop of it"): the grass
    // ground is its blades' colour now -- this thatch-and-earth lean (2026-10-10) kept it darker and browner than them
    if (false && fam == kGroundGrass && !flowerHead && ((packed >> kTriStrandShift) & kTriStrandMask) == 0u && !gTexNoSnow(hv0))
    {
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(17.231f, 63.977f, 5.413f))) * 43758.5453f);
        L.albedo = lerp(L.albedo, float3(0.12f, 0.10f, 0.055f) * (0.8f + 0.4f * vj), 0.5f);
    }
    // ...AND MOSS IS MOSS GREEN: Tahoe's grass ramp is a dry September yellow-green, and
    // moss wearing it read as more grass. It keeps the ramp's shade a voxel (the spread)
    // but leans most of the way to a deep, shaded moss green, a touch lighter or darker
    // a voxel, so the patches read against the duff and the meadow both
    if (fam == kGroundMoss && !flowerHead)
    {
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(53.17f, 19.73f, 71.29f))) * 43758.5453f);
        const float3 moss = lerp(float3(0.035f, 0.075f, 0.022f), float3(0.07f, 0.12f, 0.035f), vj);
        L.albedo = lerp(L.albedo, moss * (0.85f + 0.3f * frac(vj * 7.0f)), 0.75f);
        L.roughness = 0.92f;
        // THE CLIFFS' MOSS (bits 22..23 = 3: ClipGround::texelAt's moss standing on a cliff's stone -- user 2026-11-12: "can
        // you add moss to the cliffs" + "with lights, like the cave" + "make sure the moss sits on top of the stone"): a
        // touch brighter and mossier than the floor's, and within a glowing cluster (cliffMossCluster -- the same 16 m
        // lattice ForestApp::publishCliffMossLights hangs its lights on) a speckle of luminous voxels: a NEGATIVE h.hurt,
        // which Trace.cs.slang draws as the moss's own green glow
        if (((hv0 >> 22) & 3u) == 3u)
        {
            const float k3 = frac(vj * 5.37f);
            // (VINES now -- user 2026-11-12: "make the moss look like vines instead": leaf greens, light and deep, and the
            //  odd woody stem voxel)
            const float3 mg = k3 < 0.35f ? float3(0.09f, 0.19f, 0.04f)
                            : (k3 < 0.65f ? float3(0.16f, 0.30f, 0.06f)
                            : (k3 < 0.88f ? float3(0.22f, 0.36f, 0.08f) : float3(0.14f, 0.11f, 0.05f)));
            L.albedo = mg * (0.85f + 0.3f * vj);
            const float2 wp = (float3(vc) + 0.5f).xz * gClipLevel[0].y + gClip10.xy;
            const int2 cc = int2(floor(wp / 16.0f));
            float best = 1e9f, bestR = 1.0f;
            for (int oz = -1; oz <= 1; ++oz)
                for (int ox = -1; ox <= 1; ++ox)
                {
                    float2 ctr;
                    float rad;
                    if (!cliffMossCluster(cc + int2(ox, oz), ctr, rad))
                        continue;
                    const float d = length(wp - ctr) / rad;
                    if (d < best)
                        best = d, bestR = rad;
                }
            // (GOLDEN BERRIES -- user 2026-11-12: "make the glow look like the cave golden berries": the cave's glow-berry
            //  colour, cavegen.h kGlowBerryRgb 255,150,40, sparser along the vines -- was a green speckle)
            if (best < 1.0f && frac(vj * 13.71f) < 0.2f)
            {
                L.albedo = float3(1.0f, 0.59f, 0.16f);
                h.hurt = -(0.55f + 0.9f * frac(vj * 3.17f)) * (1.0f - 0.6f * best);
            }
        }
    }
    // (the EARTH, not a blade standing on it: the oasis's sward grows on the desert's earth, user 2026-10-25 -- "the grass
    //  doesnt seem to be colored correctly": every blade there wore this dirt)
    if (fam == kGroundSoil && !flowerHead && !h.blade)
    {
        const float2 q = h.p.xz / 9.0f;
        const float2 qi = floor(q);
        const float2 qf = q - qi;
        const float2 qs = qf * qf * (3.0f - 2.0f * qf);
        float4 hq = float4(dot(qi, float2(269.5f, 183.3f)), dot(qi + float2(1, 0), float2(269.5f, 183.3f)),
                           dot(qi + float2(0, 1), float2(269.5f, 183.3f)), dot(qi + float2(1, 1), float2(269.5f, 183.3f)));
        hq = frac(sin(hq) * 43758.5453f);
        const float pn = lerp(lerp(hq.x, hq.y, qs.x), lerp(hq.z, hq.w, qs.x), qs.y);
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(39.346f, 11.135f, 83.155f))) * 43758.5453f);
        float3 dirt = lerp(float3(0.105f, 0.085f, 0.066f), float3(0.15f, 0.085f, 0.055f), pn) * (0.8f + 0.4f * vj);
        // ...OR THE SIERRA'S DECOMPOSED GRANITE (--granite, gClip6.y): pale grey-tan grus,
        // lighter where it is fresh, a little warmer where it has weathered
        if (gClip6.y > 0.5f)
            // (darker since 2026-11-17 -- "Im still not happy with the look of the bare patches": 0.20..0.24 read as a
            //  bleached sheet in the sun)
            dirt = lerp(float3(0.13f, 0.12f, 0.105f), float3(0.16f, 0.14f, 0.11f), pn) * (0.85f + 0.3f * vj);
        // ...AND NOT ONE FLAT SHADE (user 2026-10-10: "the dirt ... looks a little flat/stale"):
        // a 1.5 m mottle of damper (darker) and drier ground, and per 10 cm voxel the odd dark
        // fleck of needles and twigs and the odd pale grain (the quartz in granite grus), so a
        // patch of dirt reads as a surface with things on it
        {
            const float2 m = h.p.xz / 1.5f;
            const float2 mi = floor(m);
            const float2 mf = m - mi;
            const float2 ms = mf * mf * (3.0f - 2.0f * mf);
            float4 mq = float4(dot(mi, float2(127.1f, 311.7f)), dot(mi + float2(1, 0), float2(127.1f, 311.7f)),
                               dot(mi + float2(0, 1), float2(127.1f, 311.7f)), dot(mi + float2(1, 1), float2(127.1f, 311.7f)));
            mq = frac(sin(mq) * 24634.6345f);
            const float mot = lerp(lerp(mq.x, mq.y, ms.x), lerp(mq.z, mq.w, ms.x), ms.y);
            dirt *= 0.82f + 0.32f * mot;
            const float fl = frac(sin(dot(float3(vc), float3(71.13f, 23.71f, 9.97f))) * 37851.237f);
            if (fl < 0.07f) dirt = float3(0.045f, 0.032f, 0.022f) * (0.8f + 2.0f * fl);   // a needle, a twig: dark brown
            else if (fl > 0.955f) dirt = gClip6.y > 0.5f ? float3(0.36f, 0.35f, 0.33f) : float3(0.22f, 0.19f, 0.15f);   // a pale grain
        }
        L.albedo = lerp(L.albedo, dirt, 0.8f);
        L.roughness = 0.95f;
    }
    // THE FLOOR'S KINDS (user 2026-11-17: "we need better terrain then just simply green and brown patches" -> the
    // ecological floor; "make sure all the maps share similar rules"): ClipGround::texelAt reads each column's wetness off
    // the map's own ground (hollow or rise, north or south face) and writes a bladeless litter or soil column's KIND in
    // bits 22..23 -- every map, one rule. Litter: 0 duff, 1 the fresh rusty needle mat, 2 damp dark humus (moss creeping in,
    // a crumb of rotten wood), 3 cones and grey twigs on the dry rises. Soil: 0 the dirt, 1 dark moist earth, 2 pale gritty
    // soil and gravel, 3 SCREE (screeStone: a grey stone a column group, warm or cool, dark cracks between). And on every
    // living floor -- grass, litter, soil, moss -- a 3 m mottle on the duff and a ~27 / 47 m DRIFT, a shade lighter or darker
    // and a touch warmer or cooler, so no wide stretch is one flat colour. Per voxel by an integer hash of its WORLD index
    if (!gTexWet(hv0) && !canopyCol && !h.blade && !flowerHead && !gTexNoSnow(hv0) && !gTexSnow(hv0) && !gTexDug(hv0) &&
        ((hv0 >> 25) & 1u) == 0u && !pileSnow &&
        (fam == kGroundLitter || fam == kGroundSoil || fam == kGroundGrass || fam == kGroundMoss))
    {
        const float vs = gClipLevel[0].y;
        const int2 wc = int2(floor((pv.xz + gClip10.xy) / vs));   // (the voxel's WORLD column)
        const int vy = int(floor((pv.y - gClip0.x) / vs));
        const uint vh = cliffHash(wc.x, vy, wc.y ^ 0x5BD1);
        const float r0 = float(vh & 1023u) / 1023.0f, r1 = float((vh >> 10) & 1023u) / 1023.0f;
        const float2 wxz = (float2(wc) + 0.5f) * vs;
        const uint kind = ((fam == kGroundLitter || fam == kGroundSoil) && gTexStrand(hv0) == 0u) ? (hv0 >> 22) & 3u : 0u;
        if (fam == kGroundLitter)
        {
            L.albedo *= 0.82f + 0.36f * wNoise2(wxz / 3.2f);   // (the duff's damper and drier drifts)
            if (kind == 1u)
            {
                // (toned down, the same day: from the air every crown wore a rust-orange ring -- a browner, duller mat)
                float3 c = lerp(float3(0.10f, 0.065f, 0.038f), float3(0.135f, 0.088f, 0.05f), r0);
                if (r1 < 0.22f) c = float3(0.17f, 0.125f, 0.072f);        // a straw-pale needle
                else if (r1 > 0.86f) c = float3(0.05f, 0.033f, 0.022f);   // one shadowed under the mat
                L.albedo = lerp(L.albedo, c, 0.6f);
            }
            else if (kind == 2u)
            {
                float3 c = lerp(float3(0.034f, 0.026f, 0.018f), float3(0.055f, 0.040f, 0.026f), r0);
                if (wNoise2(wxz / 0.9f) > 0.6f && r1 < 0.7f) c = lerp(float3(0.035f, 0.07f, 0.02f), float3(0.06f, 0.11f, 0.03f), r1);
                else if (r1 > 0.95f) c = float3(0.15f, 0.075f, 0.03f);   // rotten wood
                L.albedo = lerp(L.albedo, c, 0.8f);
                L.roughness = 0.97f;
            }
            else if (kind == 3u)
            {
                L.albedo *= 0.9f;
                if (wNoise2(wxz / 0.8f + 7.3f) > 0.55f && r1 < 0.35f)
                    L.albedo = lerp(float3(0.09f, 0.045f, 0.022f), float3(0.14f, 0.075f, 0.035f), r0);   // a cone's scales
                else if (r1 > 0.93f)
                    L.albedo = float3(0.20f, 0.18f, 0.15f) * (0.8f + 0.4f * r0);   // a grey weathered twig
            }
        }
        else if (fam == kGroundSoil && kind == 1u)
        {
            L.albedo *= float3(0.55f, 0.55f, 0.6f);
            if (r1 > 0.94f) L.albedo = float3(0.04f, 0.075f, 0.022f);   // a speck of moss
        }
        else if (fam == kGroundSoil && kind == 2u)
        {
            // (darker and greyer, the same day: the pale tan read as a bleached sheet)
            L.albedo = lerp(L.albedo, float3(0.14f, 0.13f, 0.112f) * (0.85f + 0.3f * r0), 0.6f);
            if (r1 < 0.22f) L.albedo = lerp(float3(0.07f, 0.068f, 0.064f), float3(0.24f, 0.225f, 0.20f), r0);   // gravel
        }
        else if (fam == kGroundSoil && kind == 3u && false)   // (the scree: the talus's stones above since 2026-11-19 -- screeK)
        {
            bool crack;
            const uint st = screeStone(wc, crack);
            const float s0 = float(st >> 22) / 1023.0f, s1 = float((st >> 12) & 1023u) / 1023.0f;
            float3 c = rockStone(s0, s1, float((st >> 2) & 1023u) / 1023.0f) * 1.25f * (0.9f + 0.2f * r0);   // (the place's rock)
            if (crack) c = float3(0.025f, 0.022f, 0.02f) * (0.8f + 0.4f * r0);
            else if (n.y < 0.5f) c *= 0.8f;   // a stone's side
            L.albedo = c;
            L.roughness = 0.88f;
        }
        if (!(fam == kGroundSoil && kind == 3u))   // (the scree has the talus's own drift)
            L.albedo *= (0.9f + 0.2f * wNoise2(wxz / 27.0f)) *
                        lerp(float3(1.05f, 1.0f, 0.93f), float3(0.95f, 1.0f, 1.06f), wNoise2(wxz / 47.0f + 3.1f));
    }
    // THE ROADS (user 2026-11-12: "make the roads look better. use actual roads.... darker grey concrete, with yellow doted
    // street lines. like a road should look like"): OpenStreetMap's roads (tools/osm_roads.py -> <map>.vbroads,
    // ClipGround::loadRoads) as asphalt, a yellow dashed middle line (3 m on, 9 m off) and white edge lines -- painted
    // by each 10 cm voxel's own middle, so the lines are voxels too. Not on the water, a flower or a blade; a hole dug in
    // the road is earth again (below)
    // ...AS FAR AS THE GROUND GOES (user 2026-11-12: "give the roads the same render distance as the trees. they render way
    // too short" -- level 0 alone is ~100 m round the eye): the asphalt on every clip level, read at the hit point past
    // level 0 (a coarser level's column is wider than a line); the lines to level 3 (~800 m), where a 20 cm line is still
    // more than a pixel -- past it they would only shimmer
    // (THE CAMERA'S RAYS ONLY -- the earth.bat GPU A/B, 2026-11-12: roads on every level cost ~0.3 ms of the trace; a
    //  bounce or sun ray off the road takes the dirt's colour under it, which no one can see in the light it brings back)
    // ...AND THE GROUND AT ITS FOOT (the same ask): what falls off a face lies round its foot -- a ground voxel's top
    // within ~0.5 m of a rock column standing 40 cm or more over it is stones (screeStone, small: cell 3) and gravel,
    // thick against the face and thinning out, so the floor runs up into the stone instead of stopping at a wall.
    // The camera's rays, level 0 (the near ground) only: eight neighbour reads
    if (gWalkCamRay && lvl == 0 && n.y > 0.5f && !gTexWet(hv0) && !gTexSnow(hv0) && !canopyCol && !flowerHead && !h.blade &&
        (fam == kGroundLitter || fam == kGroundSoil || fam == kGroundGrass || fam == kGroundMoss))
    {
        const uint own = hv0 & 0xFFFFu;
        float nearR = 0.0f;
        for (int q = 0; q < 8; ++q)
        {
            const int dd = q < 4 ? 2 : 5;
            const int qq = q & 3;
            const int2 o = int2(qq == 0 ? dd : qq == 1 ? -dd : 0, qq == 2 ? dd : qq == 3 ? -dd : 0);
            const uint hn = gClipH.Load(int4((c0 + o) & int2(kClipN - 1, kClipN - 1), lvl, 0));
            if (((hn >> 19) & 7u) == kGroundRock && ((hn >> 24) & 1u) == 0u && (hn & 0xFFFFu) >= own + 4u)
                nearR = max(nearR, q < 4 ? 1.0f : 0.5f);
        }
        if (nearR > 0.0f)
        {
            const float vs = gClipLevel[0].y;
            const int2 wc = int2(floor((pv.xz + gClip10.xy) / vs));
            bool crack;
            const uint st = screeStone(wc, crack, 3, 0.7f);
            const float s0 = float(st >> 22) / 1023.0f, s1 = float((st >> 12) & 1023u) / 1023.0f;
            if (!crack && s1 < 0.75f * nearR)
                L.albedo = rockStone(s0, s1, float((st >> 2) & 1023u) / 1023.0f);   // a fallen stone (the place's rock)
            else if (s1 < nearR)
                L.albedo = lerp(L.albedo, float3(0.10f, 0.095f, 0.085f), 0.6f);                      // gravel and grit
        }
    }
    bool paved = false;   // (a road's voxel: not the dug earth below)
    if (gWalkCamRay && !gTexWet(hv0) && !flowerHead && !h.blade)
    {
        const float vs = gClipLevel[0].y;
        const int3 vc = int3(floor(pv / vs));
        const float2 wxz = (lvl == 0 ? (float2(vc.xz) + 0.5f) * vs : h.p.xz) + gClip10.xy;   // (WORLD metres)
        uint rp0 = roadPaint(wxz);
        if (rp0 == 0u && gClip41.x > 1.5f)
            rp0 = tunnelPaint(wxz, h.p.y - gClip0.x);
        const uint rp = (lvl > 3 && rp0 >= 2u) ? 1u : rp0;
        if (rp != 0u)
        {
            const float vj = frac(sin(dot(float3(vc), float3(17.31f, 61.97f, 29.53f))) * 43758.5453f);
            const float2 m = wxz / 2.5f;
            const float2 mi = floor(m);
            const float2 mf = m - mi;
            const float2 ms = mf * mf * (3.0f - 2.0f * mf);
            float4 mq = float4(dot(mi, float2(127.1f, 311.7f)), dot(mi + float2(1, 0), float2(127.1f, 311.7f)),
                               dot(mi + float2(0, 1), float2(127.1f, 311.7f)), dot(mi + float2(1, 1), float2(127.1f, 311.7f)));
            mq = frac(sin(mq) * 24634.6345f);
            const float wear = lerp(lerp(mq.x, mq.y, ms.x), lerp(mq.z, mq.w, ms.x), ms.y);   // (patches, ~2.5 m)
            const bool top = n.y > 0.5f;
            if (rp == 2u && top) L.albedo = float3(0.62f, 0.42f, 0.035f) * (0.9f + 0.15f * vj);        // the yellow line
            else if (rp == 3u && top) L.albedo = float3(0.62f, 0.62f, 0.60f) * (0.9f + 0.12f * vj);    // the white edge
            else L.albedo = float3(0.060f, 0.060f, 0.064f) * (0.82f + 0.3f * wear) * (0.92f + 0.16f * vj);   // the asphalt
            L.roughness = (rp == 1u || !top) ? 0.88f : 0.6f;
            paved = true;
        }
    }
    // THE EARTH UNDER THE GROUND, WHERE IT WAS DUG (user 2026-10-18: "when digging into the ground with a shovel, the
    // dirt turns much lighter"): every column wore its SURFACE all the way down -- a meadow's pale grass ramp, the
    // granite's sun-bleached grus -- so a hole's walls and floor read lighter than the ground round it. A dug column
    // (gTexDug: its top and its sides) and a wall the dig laid open (a side face looking into a dug column, under its
    // own top voxel -- the turf's line stays) are the subsoil: a moist, darker brown-grey earth, a voxel a touch damper
    // or drier than the next. Natural steps on a slope look into undug columns and keep their colours.
    if (lvl == 0 && !gTexWet(hv0) && !canopyCol && !gTexSnow(hv0) && fam != kGroundRock && fam != kGroundSand &&
        ((hv0 >> 25) & 1u) == 0u && !flowerHead && !paved)
    {
        bool sub = gTexDug(hv0);
        if (!sub && abs(n.y) < 0.5f)
        {
            const int2 cn = (c + int2(int(round(n.x)), int(round(n.z)))) & int2(kClipN - 1, kClipN - 1);
            const uint hn = gClipH.Load(int4(cn, lvl, 0));
            const float row = floor((pv.y - gClip0.x) / gClipLevel[0].y);
            sub = gTexDug(hn) && row < float(hv0 & 0xFFFFu) - 1.0f;
        }
        if (sub)
        {
            const int3 vc = int3(floor(pv / gClipLevel[0].y));
            const float vj = frac(sin(dot(float3(vc), float3(47.53f, 13.37f, 91.11f))) * 43758.5453f);
            const float vk = frac(vj * 13.17f + 0.37f);
            // (a moist brown well under the surface's ~0.2: a hole's walls take the low sun full on their faces, and the
            //  first cut -- 0.08..0.105, a neutral grey-brown -- still read as light as the ground round it)
            float3 earth = lerp(float3(0.048f, 0.032f, 0.021f), float3(0.066f, 0.044f, 0.028f), vj) * (0.85f + 0.3f * vk);
            if (vk > 0.95f) earth = float3(0.11f, 0.10f, 0.09f);   // a pale grain of the granite in it
            L.albedo = earth;
            L.roughness = 0.97f;
            L.translucency = 0.0f;
        }
    }
    // THE FLOWER'S HEAD: its species by the meadow's own patches (a ~20 m noise, so a
    // slope is mostly one or two kinds, as a real one is), the Kebler meadows' own --
    // mule's ears, lupine, paintbrush, orange sneezeweed, larkspur, yarrow, fireweed
    if (flowerHead)
    {
        static const float3 kHead[7] = { float3(0.80f, 0.56f, 0.04f),    // mule's ears, yellow
                                         float3(0.16f, 0.12f, 0.55f),    // lupine, blue-purple
                                         float3(0.70f, 0.06f, 0.04f),    // paintbrush, scarlet
                                         float3(0.82f, 0.30f, 0.03f),    // sneezeweed, orange
                                         float3(0.06f, 0.06f, 0.60f),    // larkspur, deep blue
                                         float3(0.78f, 0.76f, 0.70f),    // yarrow, white
                                         float3(0.66f, 0.12f, 0.36f) };  // fireweed, pink
        const float2 q = h.p.xz / 21.0f;
        const float2 qi = floor(q);
        const float2 qf = q - qi;
        const float2 qs = qf * qf * (3.0f - 2.0f * qf);
        float4 hq = float4(dot(qi, float2(127.1f, 311.7f)), dot(qi + float2(1, 0), float2(127.1f, 311.7f)),
                           dot(qi + float2(0, 1), float2(127.1f, 311.7f)), dot(qi + float2(1, 1), float2(127.1f, 311.7f)));
        hq = frac(sin(hq) * 43758.5453f);
        const float pn = lerp(lerp(hq.x, hq.y, qs.x), lerp(hq.z, hq.w, qs.x), qs.y);
        const int2 cc = int2(floor(pv.xz / gClipLevel[0].y));
        const float ch = frac(sin(dot(float2(cc), float2(41.37f, 289.11f))) * 24634.6345f);
        // two species a patch, picked by the patch; a column takes one of the two
        const int a = int(floor(pn * 6.999f)), b = (a + 1 + int(floor(frac(pn * 13.0f) * 5.999f))) % 7;
        L.albedo = kHead[ch < 0.7f ? a : b] * (0.85f + 0.3f * frac(ch * 17.0f));
        L.roughness = 0.65f;
        L.translucency = 0.25f;
    }
    // THE FAR FOREST (the Kebler prototype, 2026-10-10): the lidar trees are drawn
    // to gClip4.x; past it a forest's floor would show as bare litter, a brown
    // hillside where the photograph has a wood. There the litter takes the canopy's
    // colour instead, faded in over gClip4.w metres.
    if ((fam == kGroundLitter || fam == kGroundMoss) && gClip4.x > 0.0f)
    {
        const float dist = length(h.p.xz - gClip4.yz);
        const float k = farWoodK(dist);
        L.albedo = lerp(L.albedo, float3(0.030f, 0.052f, 0.026f), k);
        L.roughness = lerp(L.roughness, 0.9f, k);
    }
    // ...AND EVERY OTHER GROUND UNDER A REAL WOOD (2026-11-12 night -- user: "increase the tree distance more: I still see
    // patches of grass"; every tree as a model was 13 fps): past the drawn trees a meadow-class or bare slope that the
    // map's own crowns cover (gTreeCover, TreeStream's 32 m cover map, read bilinear) wears the canopy too, by how much
    // of it they cover -- broken a little by ~10 m patches so it is a wood's top, not a green sheet. Not water, snow, a
    // road's paint or a flower
    if (gClip31.w > 0.5f && gClip4.x > 1.0f && !gTexWet(hv0) && !gTexSnow(hv0) && !flowerHead)
    {
        const float dist = length(h.p.xz - gClip4.yz);
        const float k = farWoodK(dist);
        if (k > 0.0f)
        {
            const float2 wp = h.p.xz + gClip10.xy;
            const float2 g = (wp - gClip31.xy) / gClip31.z - 0.5f;
            const int2 g0 = int2(floor(g));
            const float2 f = g - float2(g0);
            const int2 lim = int2(int(gClip32.x) - 1, int(gClip32.y) - 1);
            const float c00 = gTreeCover.Load(int3(clamp(g0, int2(0, 0), lim), 0));
            const float c10 = gTreeCover.Load(int3(clamp(g0 + int2(1, 0), int2(0, 0), lim), 0));
            const float c01 = gTreeCover.Load(int3(clamp(g0 + int2(0, 1), int2(0, 0), lim), 0));
            const float c11 = gTreeCover.Load(int3(clamp(g0 + int2(1, 1), int2(0, 0), lim), 0));
            const bool inMap = all(g0 >= int2(-1, -1)) && all(g0 <= lim);
            const float cover = inMap ? lerp(lerp(c00, c10, f.x), lerp(c01, c11, f.x), f.y) : 0.0f;
            const float2 pc = floor(wp / 10.0f);
            const float ph = frac(sin(dot(pc, float2(127.1f, 311.7f))) * 43758.5453f);
            const float wood = k * smoothstep(0.08f, 0.55f, cover + 0.15f * (ph - 0.5f));
            L.albedo = lerp(L.albedo, float3(0.030f, 0.052f, 0.026f) * (0.8f + 0.5f * ph), wood);
            L.roughness = lerp(L.roughness, 0.9f, wood);
        }
    }
    // THE FAR FOREST'S CANOPY (2026-10-11, see gTexCanopyUp): a hit above its column's ground
    // is the wood itself -- the needles' deep green, an aspen stand's lighter yellow-green, a
    // crown's worth a touch lighter or darker than the next, leaning a little to the
    // photograph's own colour there, and the column's sides darker toward its foot (the
    // shade inside a wood, which no shadow ray sees: the secondary rays take the bare mesh)
    if (canopyCol || gWalkCanopy)
    {
        const float groundTop = gClip0.x + float(hv0 & 0xFFFFu) * gClipLevel[0].y;
        const float up = float(gTexCanopyUp(hv0, pv.xz)) * gClipLevel[0].y;
        if ((up > 0.0f && pv.y > groundTop) || gWalkCanopy)
        {
            const float jc = frac(sin(dot(float2(c) + float2(lvl * 17, lvl * 31), float2(12.9898f, 78.233f))) * 43758.5453f);
            const bool aspen = ((hv0 >> 28) & 1u) != 0u;
            float3 a = aspen ? lerp(float3(0.050f, 0.070f, 0.026f), float3(0.085f, 0.088f, 0.030f), jc)
                             : lerp(float3(0.018f, 0.048f, 0.030f), float3(0.032f, 0.078f, 0.048f), jc);   // pinegen's blue-green needles (kPgBG0/BG1), a shade under
            const float4 pc = gTexWet(hv0) ? float4(0.0f) : gPhoto[hv0 >> 29];
            if (pc.w > 0.5f) a = lerp(a, pc.rgb * 0.3f, 0.15f);
            if (abs(n.y) < 0.5f) a *= lerp(0.45f, 1.0f, saturate((pv.y - groundTop) / max(up, 1.0f)));
            L.albedo = a;
            L.roughness = 0.9f;
            L.translucency = 0.15f;
        }
    }
    // THE CLIFF FACE IS ROCK (user 2026-10-29, Yosemite: "can you make cliff faces voxel bodies?" -> step 1, "go ahead"):
    // a column's SIDE more than 1.2 m under its own top is a cliff's face, and it wore its top's photograph colour all the
    // way down -- one colour smeared tens of metres down every wall in vertical bands. Now the face is the Sierra's granite:
    // pale and grey by ~6 m patches, dark water / lichen streaks running down it (long vertical noise), vertical cracks and
    // the exfoliation sheets' joints across it, a warm iron stain now and then, a touch lighter or darker a voxel. Its own
    // coordinate along the face (x on a z-facing side, z on an x-facing one) and its height. Small steps (a natural slope's
    // 10-40 cm risers) keep their colours; not a dug wall (the subsoil above), the desert's volcanic rock, a canopy's side,
    // snow or a lake
    if (abs(n.y) < 0.5f && !canopyCol && !gTexWet(hv0) && !gTexSnow(hv0) && !gTexNoSnow(hv0) && !gTexDug(hv0) && !flowerHead &&
        ((hv0 >> 25) & 1u) == 0u)
    {
        const float colTop = gClip0.x + float(hv0 & 0xFFFFu) * gClipLevel[0].y;
        const float depth = colTop - pv.y;
        // (...and three times the level's column wide: a far level's columns are metres across, and a plain 45-degree
        //  hillside's risers there stand well over 1.2 m -- only a face steeper than ~72 degrees is a cliff at any range;
        //  the first test, on Trinity Dam's grassed fill, would have painted every far hillside granite)
        if (depth > max(1.2f, 3.0f * gClipLevel[lvl].y))
        {
            const float along = abs(n.x) > 0.5f ? pv.z : pv.x;
            const int3 vc = int3(floor(pv / gClipLevel[0].y));
            const float vj = frac(sin(dot(float3(vc), float3(29.71f, 83.17f, 11.93f))) * 43758.5453f);
            const int rockKind = int(gClip6.z + 0.5f);
            const bool redBeds = rockKind == 1 || rockKind == 4, rhyolite = rockKind == 2;
            float3 rock;
            if (rockKind == 4)
                rock = hoodooRock(pv, along, vj);   // (Bryce's: its beds by height -- hoodooRock; the red beds' joints)
            else if (rhyolite)
            {   // YELLOWSTONE'S CANYON RHYOLITE (user 2026-10-29, the Grand Canyon of the Yellowstone): the hot springs
                // rotted the lava to soft clay in blotches, not beds -- pale cream and yellow ochre by ~15 m patches,
                // orange and salmon-pink washes where the iron came through, a whiter streak of the unaltered rock
                const float patch = wNoise2(float2(along, pv.y) / 15.0f);
                rock = lerp(float3(0.42f, 0.30f, 0.12f), float3(0.55f, 0.47f, 0.30f), patch) * (0.92f + 0.16f * vj);
                const float iron = wNoise2(float2(along, pv.y * 0.7f) / 25.0f + 5.7f);
                rock = lerp(rock, float3(0.46f, 0.19f, 0.09f), 0.75f * saturate((iron - 0.68f) * 4.0f));
                const float pale = wNoise2(float2(along / 8.0f, pv.y / 30.0f) + 1.9f);
                rock = lerp(rock, float3(0.60f, 0.57f, 0.50f), 0.6f * saturate((pale - 0.8f) * 6.0f));
            }
            else if (redBeds)
            {   // THE MAROON FORMATION (user 2026-10-29, the Maroon Bells: "the cliff faces are red mudstone, not granite"):
                // maroon mudstone and siltstone laid in beds a metre or two thick -- the colour runs in level bands, each
                // bed a shade of its own wavering slowly along the face; a pale grey-tan sandstone bed now and then
                // (MUTED, user 2026-10-29 "that intial view is so important": the noon photograph from Maroon Lake reads
                //  mauve-grey with a maroon cast, not brick -- the saturated red it had would glow on the postcard)
                const float bed = wNoise2(float2(along / 40.0f, pv.y / 1.8f));
                rock = lerp(float3(0.12f, 0.06f, 0.055f), float3(0.24f, 0.14f, 0.12f), bed) * (0.92f + 0.16f * vj);
                const float sand = wNoise2(float2(along / 60.0f, pv.y / 4.5f) + 3.1f);
                rock = lerp(rock, float3(0.28f, 0.24f, 0.19f), 0.7f * saturate((sand - 0.8f) * 6.0f));
            }
            else
            {
                const float patch = wNoise2(float2(along, pv.y) / 6.0f);
                rock = lerp(float3(0.22f, 0.215f, 0.20f), float3(0.31f, 0.30f, 0.285f), patch) * (0.92f + 0.16f * vj);
            }
            // the streaks: tall thin dark runs down the face (where water and lichen run off the rim)
            const float streak = wNoise2(float2(along / 1.3f, pv.y / 16.0f));
            rock *= lerp(1.0f, rhyolite ? 0.7f : 0.42f, saturate((streak - 0.62f) * 4.0f));   // (the soft rhyolite's fainter)
            // a warm iron stain now and then (granite's only: the red beds and the rhyolite are all iron)
            const float stain = wNoise2(float2(along, pv.y) / 11.0f + 7.3f);
            if (rockKind == 0) rock = lerp(rock, float3(0.30f, 0.22f, 0.15f), 0.6f * saturate((stain - 0.78f) * 6.0f));
            // vertical cracks and the sheets' joints (wavering a little), a voxel or two wide -- the red beds' joints
            // sparser, their bedding planes closer and straighter; the rhyolite's few, the clay crumbles instead
            const float vcr = frac(along / (redBeds ? 9.0f : rhyolite ? 14.0f : 5.3f) + 0.25f * wNoise2(float2(pv.y / 9.0f, along / 30.0f)));
            const float hcr = frac(pv.y / (redBeds ? 1.6f : rhyolite ? 11.0f : 3.7f) +
                                   (redBeds ? 0.08f : 0.35f) * wNoise2(float2(along / 7.0f, pv.y / 40.0f)));
            if (vcr < 0.022f || hcr < (redBeds ? 0.03f : 0.018f)) rock *= rhyolite ? 0.7f : 0.5f;
            // (its top metre blends from the column's own surface: the rim keeps its grass or litter lip)
            L.albedo = lerp(L.albedo, rock, saturate((depth - 1.2f) / 0.8f));
            L.roughness = 0.85f;
            L.translucency = 0.0f;
        }
    }
    // THE GRAND CANYON'S ORANGE OVER ALL ITS GROUND (rock 'strata' -- canyonStrata, above; user 2026-10-30: "make an
    // orange gradient on the terrain"): every wall, step and top, the rim's too -- all but the blades standing on it (and a
    // lake, snow, a dug hole, tilled earth, a far forest's canopy, which keep theirs)
    // (...and in the canyon laid into a bigger map, inside its square -- canyonHere, eased over the seam)
    }   // (!lite)
    const float canyonW = canyonHere(pv);
    // (...and not its SAND: a beach on the island's canyon coast, the river's bars -- user 2026-10-31: "add sandy beaches
    //  around the island ... make the other biomes match")
    if (canyonW > 0.0f && fam != kGroundSand && !canopyCol && !gTexWet(hv0) && !gTexSnow(hv0) && !gTexDug(hv0) && !flowerHead &&
        !h.blade && ((hv0 >> 25) & 1u) == 0u)
    {
        const bool face = abs(n.y) < 0.5f;
        const float along = face ? (abs(n.x) > 0.5f ? pv.z : pv.x) : pv.x + 0.6f * pv.z;
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(29.71f, 83.17f, 11.93f))) * 43758.5453f);
        L.albedo = lerp(L.albedo, canyonStrata(pv, along, vj), canyonW);
        L.roughness = lerp(L.roughness, 0.85f, canyonW);
        L.translucency = lerp(L.translucency, 0.0f, canyonW);
    }
    // BRYCE'S ORANGE OVER ITS BARE GROUND (rock 'hoodoos', 11-20): every rock and bare-soil column -- the amphitheater's
    // slopes, fins and spires, the scree at their feet -- the Claron's colours (hoodooRock), not the photograph's shaded
    // tan; the forest's litter, grass, moss, sand, water, snow and dug ground keep theirs
    if (int(gClip6.z + 0.5f) == 4 && (fam == kGroundRock || fam == kGroundSoil) && !canopyCol && !gTexWet(hv0) && !gTexSnow(hv0) &&
        !gTexDug(hv0) && !flowerHead && !h.blade && ((hv0 >> 25) & 1u) == 0u)
    {
        const bool face = abs(n.y) < 0.5f;
        const float along = face ? (abs(n.x) > 0.5f ? pv.z : pv.x) : pv.x + 0.6f * pv.z;
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(29.71f, 83.17f, 11.93f))) * 43758.5453f);
        const float k = fam == kGroundRock ? 1.0f : 0.8f;
        L.albedo = lerp(L.albedo, hoodooRock(pv, along, vj), k);
        L.roughness = lerp(L.roughness, 0.85f, k);
        L.translucency = lerp(L.translucency, 0.0f, k);
    }
    // TURNED EARTH (ClipGround::till, user 2026-10-15: the hoe "should be tilling dirt like it was in the past"): bit 25
    // of a dry column -- v1's tilled brown (mat::TILLED, linear 0.30 0.17 0.07), a shade a voxel and darker in every
    // other row, the furrows; and bits 26..27 a SEED on it, its top voxel one of the held seeds' three greens (mat::SEED_0)
    if (!gTexWet(hv0) && !canopyCol && ((hv0 >> 25) & 1u) != 0u)
    {
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(61.13f, 17.91f, 29.37f))) * 43758.5453f);
        float3 a = float3(0.30f, 0.17f, 0.07f) * (0.82f + 0.3f * vj) * ((vc.z & 1) != 0 ? 0.78f : 1.0f);
        const uint seed = (hv0 >> 26) & 3u;
        const float row = floor((pv.y - gClip0.x) / gClipLevel[0].y);
        if (seed != 0u && row >= float(hv0 & 0xFFFFu) - 1.0f)
            a = seed == 1u ? float3(0.407f, 1.0f, 0.072f) : seed == 2u ? float3(0.156f, 1.0f, 0.089f) : float3(0.087f, 1.0f, 0.191f);
        L.albedo = a;
        L.roughness = seed != 0u ? 0.92f : 0.98f;
        L.translucency = 0.0f;
    }
    // THE PEAKS' SNOW (gTexSnow): v1.6's matte white (mat::SNOW_0..2, voxelworld.h), one of its three a voxel
    // -- taken down to late-season snow (~0.8: v1.6's 0.93 blew the summit out to one flat sheet) and
    // mottled over ~6 m, the sun-crust brighter than the older, dustier pack, so a slope reads its shape
    // ...ITS EDGE NOT IN SQUARES AT A DISTANCE (user 2026-11-28, a far ridge's snowfields in white blocks: "the white snow
    // looks like squares at distance: fix that"): the snow is a bit a column, and out where a level's column is 0.4-13 m
    // across its edge ran along the columns -- a staircase of squares. On a coarse level the hit now asks its column and
    // the three toward its nearest corner, blends their snow by where in the column it lies (the four corners' share),
    // and is snow where that share passes a threshold that wanders with a world-fixed noise about the column's own size
    // and a finer grain: the edge runs between the columns' centres as a ragged line, the fields' shapes kept
    bool snowHere = gTexSnow(hv0);
    if (lvl >= 2)
    {
        const float cell = gClipLevel[lvl].y;
        const float2 u = pv.xz / cell - 0.5f;
        const float2 fu = u - floor(u);   // (where in the 2 x 2 of column centres round it, from the lower one)
        // (the hit's own column is the centre nearest it: under half way, the lower one -- its neighbour the next up; past
        //  half way, the upper -- its neighbour the one below)
        const int2 sgn = int2(fu.x < 0.5f ? 1 : -1, fu.y < 0.5f ? 1 : -1);
        const int2 cA = c, cB = (c + int2(sgn.x, 0)) & (kClipN - 1), cC = (c + int2(0, sgn.y)) & (kClipN - 1), cD = (c + sgn) & (kClipN - 1);
        const float sA = gTexSnow(hv0) ? 1.0f : 0.0f;
        const float sB = gTexSnow(gClipH.Load(int4(cB, lvl, 0))) ? 1.0f : 0.0f;
        const float sC = gTexSnow(gClipH.Load(int4(cC, lvl, 0))) ? 1.0f : 0.0f;
        const float sD = gTexSnow(gClipH.Load(int4(cD, lvl, 0))) ? 1.0f : 0.0f;
        if (sA + sB + sC + sD > 0.5f && sA + sB + sC + sD < 3.5f)
        {
            // the weights: bilinear between the four centres -- this column's share along each way 1 at its own centre,
            // 0.5 at its edge (dx, dz: how far from its centre, in columns, 0..0.5)
            const float dx = fu.x < 0.5f ? fu.x : 1.0f - fu.x, dz = fu.y < 0.5f ? fu.y : 1.0f - fu.y;
            const float ax = 1.0f - dx, az = 1.0f - dz;
            const float share = sA * ax * az + sB * (1.0f - ax) * az + sC * ax * (1.0f - az) + sD * (1.0f - ax) * (1.0f - az);
            const float2 pw = pv.xz + gClip10.xy;
            const float thr = 0.5f + 0.32f * (wNoise2(pw / (1.7f * cell)) - 0.5f) + 0.18f * (wNoise2(pw / (0.45f * cell) + 7.3f) - 0.5f);
            snowHere = share > thr;
        }
    }
    if (snowHere || pileSnow)
    {
        const int3 vc = int3(floor(pv / gClipLevel[0].y));
        const float vj = frac(sin(dot(float3(vc), float3(27.17f, 91.31f, 43.73f))) * 43758.5453f);
        const float3 sv = vj < 0.34f ? float3(0.930f, 0.945f, 0.970f) : vj < 0.67f ? float3(0.945f, 0.955f, 0.975f) : float3(0.915f, 0.935f, 0.965f);
        const float2 q = h.p.xz / 6.0f;
        const float2 qi = floor(q);
        const float2 qf = q - qi;
        const float2 qs = qf * qf * (3.0f - 2.0f * qf);
        float4 hq = float4(dot(qi, float2(311.7f, 127.1f)), dot(qi + float2(1, 0), float2(311.7f, 127.1f)),
                           dot(qi + float2(0, 1), float2(311.7f, 127.1f)), dot(qi + float2(1, 1), float2(311.7f, 127.1f)));
        hq = frac(sin(hq) * 43758.5453f);
        const float mot = lerp(lerp(hq.x, hq.y, qs.x), lerp(hq.z, hq.w, qs.x), qs.y);
        L.albedo = sv * (0.80f + 0.12f * mot) * float3(1.0f, 0.995f, 0.985f + 0.02f * mot);
        L.roughness = 0.95f;
        L.translucency = 0.0f;
    }
    // THE CAVE'S FLOORS AND CEILINGS, DRAWN AS GROUND (caves 2 step 3, gClip19.y): a face of one of the cave's air runs,
    // deep under its column's own top -- its walls are the cliff faces' granite above; a floor is stone with moss where
    // the damp lies (patches a metre or two across), a ceiling darker stone. A voxel's own shade off its position
    if (caveSpansOn() && lvl == 0 && abs(n.y) > 0.5f && inCaveBox(pv))
    {
        const float colTop = gClip0.x + float(hv0 & 0xFFFFu) * gClipLevel[0].y;
        if (pv.y < colTop - 0.4f)
        {
            const float3 vq = floor(pv / gClipLevel[0].y);
            const float hv = frac(sin(dot(vq, float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
            const float2 mq = floor(pv.xz / 1.3f);
            const float mh = frac(sin(dot(mq, float2(41.37f, 289.11f))) * 24634.6345f);
            const float3 stone = float3(0.19f, 0.18f, 0.16f) * (0.8f + 0.4f * hv);
            if (n.y > 0.0f)
                L.albedo = mh < 0.45f ? lerp(float3(0.055f, 0.085f, 0.035f), float3(0.08f, 0.11f, 0.045f), hv) : stone;
            else
                L.albedo = stone * 0.75f;
            L.roughness = 0.9f;
            L.translucency = 0.0f;
        }
    }
    // THE UNDERWATER SAND, TEXTURED (user 2026-12-01: "I want you to give the underwater sand more texture"): the wet bed
    // was one flat tone per column; now each 10 cm voxel takes its own grain (+-5%), 40 cm mottling under it (+-4%), the
    // shallows' sand ripples -- bands ~60 cm apart on a slowly bending heading, read at each voxel's middle and stepped in
    // three levels so they stay blocky, fading out by ~8 m -- and a dark pebble in about one voxel of forty. Before the
    // deep mud below, which covers it as the bed goes down
    if (gTexWet(hv0))
    {
        const float depS = float(gTexWater(hv0)) * gClipLevel[0].y;
        const float2 cv = floor(h.p.xz / 0.1f);
        const float grain = frac(sin(dot(cv, float2(127.1f, 311.7f))) * 43758.5453f);
        const float mott = frac(sin(dot(floor(h.p.xz / 0.4f), float2(269.5f, 183.3f))) * 43758.5453f);
        const float2 cc = (cv + 0.5f) * 0.1f;
        const float ang = 0.6f + 0.35f * sin(cc.x * 0.031f) + 0.25f * cos(cc.y * 0.027f);
        const float rip = sin(dot(cc, float2(cos(ang), sin(ang))) * (6.2832f / 0.6f) + 1.7f * sin(dot(cc, float2(0.21f, 0.17f))));
        const float ripW = 1.0f - smoothstep(1.0f, 8.0f, depS);
        float k = 1.0f + 0.10f * (grain - 0.5f) + 0.08f * (mott - 0.5f) + 0.10f * ripW * (floor(rip * 1.5f + 0.5f) / 1.5f);
        if (grain > 0.975f) k *= 0.55f;   // (a pebble)
        L.albedo *= k;
    }
    // THE DEEP BED'S MUD (kWFDeepMud -- user 2026-12-01's underwater pass, #4): a lake's bed was one sand to its middle; past
    // ~4 m it turns to the fine dark silt a flooded valley's floor really is, all of it by ~22 m, in 40 cm patches of shade
    if (gTexWet(hv0) && (gParams.waterFlags & kWFDeepMud) != 0u)
    {
        const float depM = float(gTexWater(hv0)) * gClipLevel[0].y;
        const float kMud = smoothstep(4.0f, 22.0f, depM);
        const float vMud = frac(sin(dot(floor(h.p.xz / 0.4f), float2(12.9898f, 78.233f))) * 43758.5453f);
        L.albedo = lerp(L.albedo, float3(0.085f, 0.075f, 0.06f) * (0.85f + 0.3f * vMud), 0.85f * kMud);
    }
    h.mtl = shade;
    h.privateColour = false;
    h.noEmit = true;
    h.mat.type = MAT_OPAQUE;
    h.mat.albedo = L.albedo;
    h.mat.roughness = L.roughness;
    h.mat.specular = L.specular;
    h.mat.translucency = L.translucency;
    h.mat.alpha = L.alpha;
    // A LAKE'S SURFACE: a hit over a water column's bed is its sheet -- water,
    // as the meshed lakes were drawn (TraceRadiance's water branch, flat lid)
    const uint wv = gTexWater(hv0);
#if V2_SMOOTH_WATER
    // THE SWASH (2026-11-15, the shore's surf -- surfSwash): a dry beach column the run-up reaches is wet -- a thin film
    // and the darkened sand it leaves -- with the white edge of the water running up and back over it
    // ...OFF (user 2026-11-21, a second shot of the same bank after the voxel pass: "the foam is still gltiching out the
    // terrain"): even per cell, the run-up's wet tint and white edge cells read as grey-blue blotches and stray pale blocks
    // on a grassy bank -- the dry ground is left as it is; the water's own surf and foam are untouched. 1 brings it back
#ifndef V2_SHORE_SWASH
#define V2_SHORE_SWASH 0
#endif
    if (V2_SHORE_SWASH != 0 && wv == 0u && n.y > 0.5f && gClip9.x > 0.5f && gClip37.x > 0.5f && h.t < 300.0f)
    {
        // ...IN VOXELS, AND NO MIRROR (user 2026-11-21, a shot of a lake bank: "the foam is causing the ground to artifact
        // weirdly... clean this up"): read per hit point, the run-up's front was a smooth noise curve slicing across the
        // blocks, and its wet film (specular 0.6, roughness 0.2) mirrored the sky -- a pale blue-white sheet painted over
        // the bank with the taller blocks standing dark out of it. Now each 10 cm cell of the world's grid is read at its
        // middle (wet or dry whole, as the water's own foam), the wet sand only darkens with a little sheen, and the white
        // edge is a cell all foam or none, frayed by its own threshold
        const float cellM = featureSizeM(h.t, kVoxelM);
        const float2 cellS = floor((h.p.xz + gClip10.xy) / cellM);
        const float2 pcS = (cellS + 0.5f) * cellM - gClip10.xy;
        float wet, edge;
        if (surfSwash(pcS, h.p.y, wet, edge))
        {
            const float rS = frac(sin(dot(cellS, float2(41.37f, 19.71f))) * 43758.5453f);
            h.mat.albedo *= lerp(1.0f, 0.62f, wet);
            h.mat.roughness = lerp(h.mat.roughness, 0.5f, wet);
            h.mat.specular = lerp(h.mat.specular, 0.25f, wet);
            if (edge > 0.2f + 0.6f * rS) h.mat.albedo = float3(0.82f, 0.84f, 0.84f);
        }
    }
#endif
    if (wv != 0u && abs(n.y) > 0.5f && h.p.y > gClip0.x + (float(hv0 & 0xFFFFu) + 0.5f) * gClipLevel[0].y)
    {
        h.waterTop = h.p.y;
#if V2_SMOOTH_WATER
        // THE STILL LINE, NOT THE WAVE (user 2026-10-14: "the seaweed isnt showing through still"): the tracer pushes the
        // refracted ray under this before it goes on, and at a crest's own height the ray started OVER the ground mesh's
        // lid (the hydro-flattened surface) -- the lid was the structure's nearest hit, ignored, and the seaweed under it
        // never reported: seen by a diver, invisible from above
        if (gClip9.x > 0.5f) h.waterTop = gClip0.x + float((hv0 & 0xFFFFu) + wv) * gClipLevel[0].y;
#endif
        h.mat.type = MAT_DIELECTRIC;
        h.mat.ior = 1.333f;
        h.mat.roughness = 0.0f;
        h.mat.albedo = float3(1.0f);
        h.mat.translucency = 0.0f;
        h.mat.alpha = 1.0f;
#if V2_SMOOTH_WATER
        if (gClip9.x <= 0.5f)
#endif
        {
            // v1.6's WATER, WORD FOR WORD (2026-10-11, user: "literally just import v1.6 water into
            // our pine forest? its close, but not exact"): the sheet was glass and the ripple and
            // nothing else -- no standing foam at the bank, its own material leftovers (the sand's
            // specular, the shade's id). Now the hit is handed to v1.6's own lake branch
            // (TraceWater.slang's v16WaterSurface) as v1.6's mesh handed it a lake quad: a POS_Y
            // face, its normal up from either side, the material at TraceRadiance's defaults.
            h.ng = float3(0.0f, 1.0f, 0.0f);
            h.ns = h.ng;
            h.mtl = 0u;
            h.mat.type = MAT_OPAQUE;
            h.mat.albedo = float3(0.0f);
            h.mat.roughness = 1.0f;
            h.mat.specular = 0.0f;
            h.mat.translucency = 0.0f;
            h.mat.alpha = 1.0f;
            h.mat.ior = 1.0f;
            // ...AND v1.6's SHORE BAND: its mesher gave a column kFoam where the water was
            // foamDepthVox (6) or less over the top solid voxel -- 5 or fewer water voxels here --
            // and that band churns (foamMix) wherever the bank map does not reach
            return v16WaterSurface(o, d, h, true, wv <= 5u);
        }
#if V2_SMOOTH_WATER
        if (gClip9.x > 0.5f)
        {   // THE SMOOTH WATER's normal and whitecaps, from the same cascades the camera's march met
            float2 sl;
            float foam;
            const float shoal = smoothShoal(float(wv) * gClipLevel[0].y);
            // THE RAY'S OWN FOOTPRINT (the 10-14 perf pass: the normal was 0.7 ms of the shore's trace): a bounce
            // meeting the water reads it at the bounce's cone, as its walk does -- the chop and the ripples it could
            // never resolve drop out, as they do for a far pixel; the camera's ray still reads every wave
            const float fp = h.t * (gWalkCamRay ? groundConeCamera() : groundConeBounce());
            // THE NEW WATER'S SURFACE IN VOXELS (user 2026-11-28, a shot of the glare off the pond: "can you make the sun glare
            // on the water pixelated"): its normal -- so the sun's glare and every reflection with it -- read at the middle of
            // the 10 cm cell of the WORLD's grid the point is in (the whitecaps' cells, below: one grows with range so it never
            // shrinks under a pixel and shimmers). Each cell one facet: the glare breaks into voxels. pN: where it is read
            float2 pN = h.p.xz;
            // ...AND AT A DISTANCE TOO (user 2026-11-28: "up close the sun glare on the water is pixelated but at a distance its
            // not. fix this. make it pixelated at a distance as well"): far off a cell was held to only 3 render pixels and the
            // waves resolved there are long, so neighbouring facets tilted alike and the denoiser blended them -- a smooth
            // glare. Now a cell is at least kGlarePx render pixels, grown in whole doublings of the 10 cm voxel (10, 20, 40 cm
            // ...: steps, never a size that swims), and a grown cell takes a small tilt of its own (glareJit, below) -- the
            // chop too fine to see at that range, which is what breaks a real glare into glitter -- so each far facet lights
            // or not on its own: blocks. Up close (a 10 cm cell) nothing changes
            float2 glareJit = float2(0.0f);
            // (ALL OF IT OFF -- user 2026-11-28 night: "revert the pixel effect" -> "All pixelation": the glare smooth
            //  everywhere again, the normal read at the hit point. The code kept; kWaterGlarePixels true brings it back)
            static const bool kWaterGlarePixels = false;
            if (kWaterGlarePixels && gParams.waterGlacial > 0.5f)
            {
                const float kGlarePx = 6.0f;
                const float want = max(kVoxelM, h.t * kPixelRad * kGlarePx);
                const float grow = exp2(ceil(log2(want / kVoxelM)));
                const float cmN = kVoxelM * grow;
                const float2 cellN = floor((h.p.xz + gClip10.xy) / cmN);
                pN = (cellN + 0.5f) * cmN - gClip10.xy;
                if (grow > 1.5f)
                {
                    const float j0 = frac(sin(dot(cellN + grow * 7.13f, float2(12.9898f, 78.233f))) * 43758.5453f);
                    const float j1 = frac(sin(dot(cellN + grow * 3.71f, float2(39.3467f, 11.135f))) * 24634.6345f);
                    glareJit = (float2(j0, j1) - 0.5f) * 0.12f * saturate((grow - 1.0f) / 3.0f);
                }
            }
            smoothEta(pN, fp, sl, foam);
            // THE RIPPLES UNDER THE CHOP (normal only): a JONSWAP lake under-counts the 5-40 cm
            // waves that make a glitter path, so the chop's slopes are read again at 1/3.7 of
            // their scale, turned 37 degrees -- the same slopes, smaller -- gone by ~9 cm a pixel
            {
                const float2 pw = pN + gClip10.xy;
                const float2 q = float2(0.8f * pw.x - 0.6f * pw.y, 0.6f * pw.x + 0.8f * pw.y) * 3.7f;
                const float wd = 0.7f * (1.0f - smoothstep(0.02f, 0.09f, fp));
                if (wd > 0.0f) sl += wd * gOceanSlope2.SampleLevel(gOceanSamp, q / smoothTile(2), 0.0f).xy;
            }
            // UP FROM EITHER SIDE, as v1.6's lake quad (v16WaterSurface): the tracer tells a ray going in from one
            // coming out by the geometric normal (Trace.cs, 2026-10-14) -- one flipped to face the ray said "in" both ways
            // THE RIVER, THE SURF AND THE WAKE (2026-11-15 -- see surfWave): a river's water runs, it carries no lake
            // waves; a shore's shallows take the surf; the boat's trail its Kelvin wake. slX / foamX are theirs
            const float2 pwR = pN + gClip10.xy;
            const float4 rv = riverFlow(pwR);
            const float rsp = length(rv.xy);
            const float river = rsp > 0.05f ? saturate(0.35f + 3.0f * rv.z) : 0.0f;
            sl *= 1.0f - river;
            foam *= 1.0f - river;
            float2 slX = float2(0.0f);
            float foamX = 0.0f;
            if (river > 0.0f)
            {
                // THE CHOP CARRIED DOWNSTREAM (flow mapping): two copies of the chop's slopes, each dragged along the
                // flow for a period and then reset, half a period apart, cross-faded -- the ripples run with the water
                const float P = 1.6f;
                const float tt = gParams.waterTime / P;
                const float ph0 = frac(tt), ph1 = frac(tt + 0.5f);
                const float w0 = 1.0f - abs(2.0f * ph0 - 1.0f);
                const float2 dir = rv.xy / rsp;
                const float tile2 = smoothTile(2);
                const float2 q0 = (pwR - rv.xy * ph0 * P) * 2.2f;
                const float2 q1 = (pwR - rv.xy * ph1 * P) * 2.2f + float2(3.7f, 1.9f);
                const float2 s0 = gOceanSlope2.SampleLevel(gOceanSamp, q0 / tile2, 0.0f).xy;
                const float2 s1 = gOceanSlope2.SampleLevel(gOceanSamp, q1 / tile2, 0.0f).xy;
                const bool rapids = rv.w > 1.5f;
                const float amp = (0.45f + 0.5f * saturate(rsp / 2.0f) + (rapids ? 0.8f : 0.0f)) *
                                  (1.0f - smoothstep(0.08f, 0.5f, fp));
                slX += (s0 * w0 + s1 * (1.0f - w0)) * amp * river;
                // ...AND ITS FOAM: streaks drawn out along the current and carried with it, thicker as it runs faster,
                // white water in the rapids, a frill along the banks
                const float2 perp = float2(-dir.y, dir.x);
                const float along = dot(pwR, dir) - rsp * gParams.waterTime, across = dot(pwR, perp);
                const float st = 0.65f * wNoise2(float2(across * 1.1f, along * 0.22f)) +
                                 0.35f * wNoise2(float2(across * 3.1f + 7.0f, along * 0.9f));
                const float thr = rapids ? 0.40f : lerp(0.80f, 0.62f, saturate(rsp / 2.5f));
                const float bank = smoothstep(0.3f, 0.0f, rv.z);
                foamX = max(foamX, saturate((st - thr) * 4.0f) * river);
                foamX = max(foamX, saturate((st - 0.5f) * 3.0f) * bank * 0.8f);
            }
            if (river < 0.01f && gClip37.x > 0.5f && float(wv) * gClipLevel[0].y < surfReachM())
            {
                float dd;
                float2 gr, s2;
                float f2;
                if (surfField(pN, dd, gr))
                {
                    surfWave(pwR, dd, gr, s2, f2);
                    slX += s2;
                    foamX = max(foamX, f2);
                }
            }
            if (gClip39.w > 0.0f && dot(h.p.xz - gClip39.xy, h.p.xz - gClip39.xy) < 200.0f * 200.0f)
            {
                const float e = 0.12f;
                // (the wake's height and its two neighbours from ONE call in a loop -- three calls were three inlined
                //  copies of its 24-segment loop: see smoothWaterHit's note)
                float fw = 0.0f, e0 = 0.0f, ex = 0.0f, ez = 0.0f;
                [loop]
                for (int k = 0; k < 3; ++k)
                {
                    float fk;
                    const float hk = wakeEta(pN + (k == 1 ? float2(e, 0.0f) : k == 2 ? float2(0.0f, e) : float2(0.0f, 0.0f)), fk);
                    if (k == 0) { e0 = hk; fw = fk; }
                    else if (k == 1) ex = hk;
                    else ez = hk;
                }
                slX += float2(ex - e0, ez - e0) / e;
                foamX = max(foamX, fw);
            }
            if (gClip42.w > 0.5f)
            {   // THE POND'S RIPPLES (rippleEta): their slope on the normal, whatever the depth -- a ring runs to the bank
                float2 sr;
                rippleEta(pN + gClip10.xy, sr);
                slX += sr;
            }
            h.ng = float3(0.0f, 1.0f, 0.0f);
            slX += glareJit * shoal;   // (a far facet's own tilt -- see glareJit)
            h.ns = normalize(float3(-sl.x * shoal - slX.x, 1.0f, -sl.y * shoal - slX.y));
#if defined(V2_WATER_CLOUDS) && V2_WATER_CLOUDS
            gWaterSmoothN = h.ns;
            if (gWalkCamRay && gParams.waterGlacial > 0.5f)
            {   // (the chop, its ripples and the pond's rings read again at the point itself -- see gWaterSmoothN)
                float2 slS;
                float foamS;
                smoothEta(h.p.xz, fp, slS, foamS);
                {
                    const float2 pw = h.p.xz + gClip10.xy;
                    const float2 q = float2(0.8f * pw.x - 0.6f * pw.y, 0.6f * pw.x + 0.8f * pw.y) * 3.7f;
                    const float wd = 0.7f * (1.0f - smoothstep(0.02f, 0.09f, fp));
                    if (wd > 0.0f) slS += wd * gOceanSlope2.SampleLevel(gOceanSamp, q / smoothTile(2), 0.0f).xy;
                }
                slS *= 1.0f - river;
                float2 slXS = slX - glareJit * shoal;   // (no far facet tilt in the smooth surface)
                if (gClip42.w > 0.5f)
                {
                    float2 srP, srS;
                    rippleEta(pN + gClip10.xy, srP);
                    rippleEta(h.p.xz + gClip10.xy, srS);
                    slXS += srS - srP;
                }
                gWaterSmoothN = normalize(float3(-slS.x * shoal - slXS.x, 1.0f, -slS.y * shoal - slXS.y));
            }
#endif
            if (waterOn(kWFFoam)) h.foam = saturate(foam * shoal);
            // WAVEWORKS' FOAM, ALWAYS (user 2026-11-14, "do all 3"): its whitecaps and the streaks they leave, whatever the
            // panel's foam row says -- broken up along the wind by a stretched noise so a patch reads as streaks of froth
            // over green water, not a flat white blot
            if (gClip34.w > 0.5f)
            {
                // ...IN VOXELS (user 2026-11-14: "can you pixelize or voxelize the foam on top"): read at the middle of its
                // 10 cm cell of the WORLD's grid (the voxels' own -- a cell grows with range as the glint's does, so it never
                // shrinks under a pixel and shimmers), and each cell all foam or none: on where the foam there passes the
                // cell's own threshold, so a patch's edge frays into single voxels as the ground's patch edges do
                const float cellM = featureSizeM(h.t, kVoxelM);
                const float2 pw0 = h.p.xz + gClip10.xy;
                const float2 cell = floor(pw0 / cellM);
                const float2 pw = (cell + 0.5f) * cellM;
                float2 slc;
                float fc;
                smoothEta(pw - gClip10.xy, fp, slc, fc);
                const float streak = 0.45f + 0.9f * wNoise2(float2(pw.x * 0.9f + pw.y * 0.35f, pw.y * 2.6f - pw.x * 0.5f));
                const float v = saturate(fc * shoal * streak);
                const float r = frac(sin(dot(cell, float2(12.9898f, 78.233f))) * 43758.5453f);
                // HALF THE WHITECAPS (user 2026-11-27, on the lakes: "can you reduce the foam in half"): a cell that would be
                // foam stays foam on its own second coin, kWwFoamKeep of them -- half the white, the same look (a dimmer
                // value would grey every patch instead; a lower density reshapes them)
                static const float kWwFoamKeep = 0.5f;
                const float keep = frac(sin(dot(cell, float2(39.3467f, 11.1353f))) * 43758.5453f);
                h.foam = (v * (1.0f - river) > 0.12f + 0.6f * r && keep < kWwFoamKeep) ? 0.9f + 0.1f * frac(r * 7.13f) : 0.0f;
            }
            // THE SURF'S, THE RIVER'S AND THE WAKE'S FOAM, in voxels as the whitecaps' (each 10 cm cell of the world's grid
            // all foam or none, its own threshold)
            if (foamX > 0.0f)
            {
                const float cellM = featureSizeM(h.t, kVoxelM);
                const float2 cell = floor(pwR / cellM);
                const float r = frac(sin(dot(cell, float2(27.619f, 57.583f))) * 43758.5453f);
                if (foamX > 0.08f + 0.55f * r) h.foam = max(h.foam, 0.88f + 0.12f * frac(r * 5.71f));
            }
        }
#endif
    }
    if (gClip1.w > 3.5f && gClip1.w < 4.5f)
    {   // V2_GROUND_DEBUG=4 (a MEASURING switch): what the hit was taken for -- blue the water's surface, red a wet
        // column's bed, green dry ground -- every ground hit opaque, so the camera's own hit is what shows
        const bool wetTex = gTexWater(hv0) != 0u;
        h.mat.type = MAT_OPAQUE;
        h.mat.albedo = h.waterTop != 0.0f ? float3(0.05f, 0.1f, 0.9f) : wetTex ? float3(0.9f, 0.05f, 0.05f) : float3(0.1f, 0.8f, 0.1f);
        h.mat.roughness = 1.0f;
        h.mat.translucency = 0.0f;
        h.mat.alpha = 1.0f;
        h.waterTop = 0.0f;
        return h;
    }
    if (gClip1.w > 4.5f && gClip1.w < 5.5f)
    {   // V2_GROUND_DEBUG=5 (MEASURING): the MIP of the block the hit was taken on -- red 0 (a column), orange 1, yellow 2,
        // green 3, cyan 4, blue 5, magenta 6
        static const float3 kMp[7] = { float3(1, 0, 0), float3(1, 0.5, 0), float3(1, 1, 0), float3(0, 1, 0), float3(0, 1, 1),
                                       float3(0, 0, 1), float3(1, 0, 1) };
        h.mat.type = MAT_OPAQUE;
        h.mat.albedo = kMp[clamp(gWalkHitMip, 0, 6)];
        h.mat.roughness = 1.0f;
        h.mat.translucency = 0.0f;
        h.mat.alpha = 1.0f;
        h.waterTop = 0.0f;
        return h;
    }
    if (gClip1.w > 0.5f && gClip1.w < 1.5f)
    {   // V2_GROUND_DEBUG: the level, by colour; a side face at half brightness
        static const float3 kLv[9] = { float3(1, 0, 0), float3(1, 0.5, 0), float3(1, 1, 0), float3(0, 1, 0), float3(0, 1, 1),
                                       float3(0, 0, 1), float3(1, 0, 1), float3(1, 1, 1), float3(0.3, 0.3, 0.3) };
        h.mat.albedo = kLv[clamp(lvl, 0, 8)] * (n.y > 0.5f ? 0.8f : 0.3f);
        h.mat.translucency = 0.0f;
    }
    return h;
}

// A HIT ON THE GROUND MESH (world/groundmesh.h): the triangle's own normal (its
// three vertices from gGroundVerts -- the transform is a translation), and the
// clipmap's column under the point for what the ground IS there, shaded the way a
// column is (groundHit). Only a bounce or a sun ray ever gets here.
// ...IN TWO HALVES ROUND groundHit (user 2026-11-17: "investiage why the trace shader got 5x slower to compile"): this
// called groundHit itself, traceRadiance called it three times and groundHit twice more -- FIVE inlined copies of the
// whole ground-and-water shading in every copy of traceRadiance, of which the trace has seven. groundLodResolve finds
// the column (the first half), groundLodFinish lifts the point (the last), and traceRadiance's one groundHit runs between
// them -- see GroundPick there.
void groundLodResolve(float3 o, float3 d, float t, uint slot, uint prim, out float3 nOut, out int2 colOut, out int kOut)
{
    const uint cell = prim >> 1u;
    const uint ci = cell % uint(kGMCells), cj = cell / uint(kGMCells);
    const uint v00 = cj * uint(kGMVerts) + ci, v10 = v00 + 1u, v01 = v00 + uint(kGMVerts), v11 = v01 + 1u;
    const uint base = slot * uint(kGMVerts * kGMVerts);
    uint3 tri = (prim & 1u) == 0u ? uint3(v00, v01, v10) : uint3(v10, v01, v11);
    const float3 a = asfloat(gGroundVerts.Load3((base + tri.x) * 12u));
    const float3 b = asfloat(gGroundVerts.Load3((base + tri.y) * 12u));
    const float3 c = asfloat(gGroundVerts.Load3((base + tri.z) * 12u));
    float3 n = normalize(cross(b - a, c - a));
    if (n.y < 0.0f) n = -n;
    const float3 p = o + d * t;
    // the finest level holding the point, and its column there
    const int levels = int(gClip0.w);
    int k = 0;
    for (; k < levels - 1; ++k)
    {
        const float4 L = gClipLevel[k];
        const float span = L.y * float(kClipN);
        if (L.w > 0.5f && p.x >= L.x && p.z >= L.z && p.x < L.x + span && p.z < L.z + span) break;
    }
    const float4 L = gClipLevel[k];
    const int2 col = (int2(floor((p.xz - L.xz) / L.y)) + int2(gClipOff[k].xy)) & (kClipN - 1);
    // ON TOP OF THE COLUMN, NOT UNDER IT (2026-10-10): the mesh lies a little under
    // the columns, so a hit on it is INSIDE the ground -- and the sun ray from there
    // walked the columns from within and was always blocked, every bounce off the
    // mesh coming back unlit (the shade under a pit or a riser went too dark). The
    // point goes up to the column's top (a lake's surface over its bed).
    gWalkCanopy = false;
    nOut = n;
    colOut = col;
    kOut = k;
}
Hit groundLodFinish(Hit r, int2 col, int k)
{
    const uint hv = gClipH.Load(int4(col, k, 0));
    const float top = gClip0.x + float((hv & 0xFFFFu) + gTexWater(hv)) * gClipLevel[0].y;
    r.p.y = max(r.p.y, top + 0.01f);
    return r;
}
