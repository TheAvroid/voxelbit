// ---------------------------------------------------------------------------
// Trace.cs.slang -- the whole renderer, as one compute shader.
//
// THIS FILE IS THE POINT OF v2. The integrator is v2's, unchanged in every
// decision that affects the picture: unidirectional paths, next-event
// estimation to the sun's disk, MIS against the BSDF, analytic height fog on
// the primary segment. What changed is that it stopped being five programs and
// a binding table and became one kernel.
//
// WHY THAT IS WORTH DOING. OptiX -- and DXR's pipeline mode with it -- is built
// around a shader binding table: geometry is bound to hit-group records, the
// driver dispatches into them on a hit, and the shading code lives in a program
// the caller never calls directly. That design earns its keep when different
// geometry needs genuinely different shading code. This scene does not have
// that. It has ONE hit path, and every hit does the same three things: look up
// a packed uint16, expand it to a normal and a material, come back.
//
// So the whole table was overhead. It cost:
//
//   * A RECORD PER RESIDENT CHUNK, allocated from a fixed slot pool, published
//     over the bus whenever the ring moved, with the slot lifetime hand-managed
//     against eviction. That is gone entirely -- an instance now carries an
//     offset into one shared buffer, and the offset is just a number in the
//     instance record the acceleration structure already needed.
//
//   * A PIPELINE TO LINK AND A STACK TO SIZE. v2 had to flatten its path loop
//     into raygen specifically so the continuation stack would not be sized for
//     the deepest path times every thread in flight. Inline ray tracing has no
//     continuation stack at all: the loop below is an ordinary loop in an
//     ordinary function, and the ray is a call.
//
//   * A SEPARATE SHADOW RAY TYPE with its own miss program, existing only to
//     clear a payload register. Here it is a RayQuery with
//     ACCEPT_FIRST_HIT_AND_END_SEARCH and no shading of any kind.
//
// What is left reads like the CPU tracer this lineage started as, which is the
// real argument: the shape of the code now matches the shape of the algorithm.
//
// ALL GEOMETRY IS DECLARED OPAQUE, which is what lets Proceed() return
// immediately -- there is no any-hit work to run, so traversal completes inside
// the RT cores and the shader never re-enters it. Foliage is cut out by its
// voxels, not by an alpha test, so there is nothing an any-hit could do.
// ---------------------------------------------------------------------------

// SER (V2_SER=1 -- user 2026-11-22 "do both, start with ser"): the camera pass as a RAY-GENERATION shader (serMain below),
// re-sorted after every hit by what it hit. NVIDIA's reorder needs NVAPI's extension slot visible, as Falcor's PathTracer
#if V2_SER
import Utils.NVAPI;
#endif
#include "Shared.slang"
#include "Vecmath.slang"
#include "BlueNoise.slang"
#include "Material.slang"
#include "Sky.slang"

// Zero unless the host set them -- see the note at the top of Sharc.slang.
#ifndef V2_SHARC_QUERY
#define V2_SHARC_QUERY 0
#endif
#ifndef V2_SHARC_UPDATE
#define V2_SHARC_UPDATE 0
#endif
#ifndef V2_SHARC_VOXEL_KEY
#define V2_SHARC_VOXEL_KEY 0
#endif
#include "Restir.slang"
#include "VolFog.slang"
#include "Clouds.slang"   // (the old deck, V2_CLOUDS_OLD -- the Cumulus clouds are their own pass: CumulusComposite.cs.slang)
#include "Ddgi.slang"

// The hash cache. Included in BOTH of this file's compilations -- the query one
// that the camera uses and the update one that fills it -- because they share
// every helper below and only differ in which entry point they end at.
#if V2_SHARC_QUERY || V2_SHARC_UPDATE
#if V2_SHARC_UPDATE
#define SHARC_UPDATE 1
#else
#define SHARC_QUERY 1
#endif
#include "Sharc.slang"
#endif

// THE CACHE IS COMPILED IN ONLY WHERE IT CAN RUN. Nrc.slang uses CoopVec, which
// does not exist on a D3D12 target below Shader Model 6.10 -- including it
// unconditionally does not disable the cache, it makes the WHOLE TRACER fail to
// compile, and the engine dies at startup with a shader error that mentions
// nothing about neural anything. The host sets this define only after it has
// confirmed the capability; see gpu/neural.h and gpu/tracer.h.
#ifdef V2_NRC
#include "Nrc.slang"
#endif

// NVIDIA's cache, which is a different thing from the one above and is
// mutually exclusive with it -- both answer "what leaves this point", so
// running the pair would add the indirect twice with nothing to notice.
// gpu/tracer.h sets at most one of the two defines.
#ifdef V2_NRCSDK
#include "NrcSdk.slang"
#endif

// ---------------------------------------------------------------------------
// Bindings
// ---------------------------------------------------------------------------
RaytracingAccelerationStructure gScene;
// THE FAR TREES' OWN STRUCTURE (World's split, world.h at treePacked_): built only when they change, never
// updated -- gScene holds what moves, the ground and the trees near the eye. Every ray asks both.
RaytracingAccelerationStructure gSceneFar;

// packTri(material, face), one uint16 per triangle, for every instance in the
// scene at once. An instance's triOffset plus the primitive index addresses it.
// See world.h for the allocator that hands out the ranges.
ByteAddressBuffer gTriPool;

StructuredBuffer<V6Instance> gInstances;
StructuredBuffer<V6Material> gMaterials;

// The radiance cache: 14 KB of weights, and the buffer the tracer writes its
// training records into. Both are bound every frame whether or not the cache is
// on -- see the note on gDiffRadiance below for why an unbound declared
// resource is a dispatch-time validation error rather than a dead branch.
#ifdef V2_NRC
ByteAddressBuffer gNrcWeights;
RWStructuredBuffer<NrcSample> gNrcSamples;
#endif

// ReSTIR needs no special hardware -- it is plain Slang and compiles on both
// backends -- so unlike the cache it is bound unconditionally and switched at
// runtime. gRestirFinal is LAST frame's resampled result, which is what this
// frame shades from; gRestirCandidate is where this frame's own bounce goes.
RWStructuredBuffer<Reservoir> gRestirCandidate;
StructuredBuffer<Reservoir> gRestirFinal;
RWTexture2D<float4> gPrimaryPos;

// The world-anchored fog volume, two cascades. R is sun visibility, G is sky
// visibility, A is density -- NOT radiance. What a parcel of air can see is a
// property of the air; how bright it looks is a property of where you are
// standing, so the radiance is assembled below, at march time, where the view
// direction exists. See the long note in VolFog.slang.
Texture3D<float4> gFogVol0;   // near cascade, fine cells
Texture3D<float4> gFogVol1;   // far cascade, coarse cells
SamplerState gFogSampler;

// The sky-view table, when the atmosphere path is on. Bound unconditionally --
// atmosphere.h creates the texture whether the feature is enabled or not -- so
// there is no unbound-resource case to guard; sky.atmoOn decides whether
// skyDome() actually reads it.
Texture2D<float4> gAtmoSkyView;
SamplerState gAtmoSamp;

// The cloud density cache -- a TILE of an endless deck, so the march samples it
// at frac(world / tile) and it never needs refilling as the player moves. Filled
// The moon's face. A photograph, sampled flat -- see moonDisk in Sky.slang.
Texture2D<float4> gMoonTex;
SamplerState gMoonSamp;
// THE VR SHOWCASE'S FRONT PANEL (vr.bat): the gameplay as the page's LEDs, one texel an LED, every frame of the clip in
// one atlas (game/assets/vr_panel.png, sRGB-loaded) -- see panelGlow and gClip20/21. A 1x1 black when there is none.
Texture2D<float4> gPanelTex;

// once by CloudFill; this shader only ever reads it.
Texture3D<float> gCloudVol;
SamplerState gCloudSamp;
// THE CUMULUS CLOUDS' RAY, per pixel, for their own pass (CumulusComposite.cs.slang -- user 2026-11-17: "why does it stall
// on 99 percent repeatedly": the march inlined here took the first frame's compile to minutes): xyz the primary ray, w
// how far it went (1e30 the sky), < 0 no clouds
RWTexture2D<float4> gCloudRay;
// ...AND THE WATER'S REFLECTION OF THEM (11-27's, brought back 2026-11-28 on water.bat ONLY -- user: "yes restore the cloud
// reflections on water.bat only"; V2_WATER_CLOUDS=1, tracer.cpp's define): where the camera's ray met water, xyz the
// reflected ray and w the Fresnel it took; CumulusComposite marches the clouds along it from the surface (gCloudRay's
// point) and lays them over the reflected sky. w <= 0: none. Off, the texture is 1x1 and nothing is written
#ifndef V2_WATER_CLOUDS
#define V2_WATER_CLOUDS 0
#endif
RWTexture2D<float4> gCloudRefl;

// -- the irradiance probes ---------------------------------------------------
//
// Bound every frame whether or not the volume is running, for the same reason
// the radiance cache is: a declared resource with nothing behind it is a
// validation error at dispatch time, not a dead branch. With DDGI off these
// point at a 1x1 placeholder the tracer owns and gParams.giMode is 0, so
// nothing ever reads them.
Texture2DArray<float4> gDdgiIrradiance;
Texture2DArray<float4> gDdgiDistance;
Texture2DArray<float4> gDdgiProbeData;
SamplerState gDdgiSampler;

cbuffer gDdgiCB
{
    V6DdgiConsts gDdgiConsts;
};

// The film. accum holds sums with the sample count in .w, so a resolve never
// has to consult a second buffer to know what to divide by.
RWTexture2D<float4> gAccum;
RWTexture2D<float4> gColor;

// ---------------------------------------------------------------------------
// The guide buffers DLSS Ray Reconstruction reads.
//
// EVERY ONE OF THESE IS A BY-PRODUCT OF THE PRIMARY HIT, and that is the whole
// reason this is cheap. A rasteriser has to draw the scene a second time to
// produce a G-buffer; here the first bounce of the path already knows the
// position, the normal, the material and the distance, and writing them out is
// six stores in a branch that runs once per pixel.
//
// Ray Reconstruction is not a denoiser bolted on after the fact -- it replaces
// the accumulation entirely. It is trained on exactly this: a one-sample path
// traced image plus the albedo and geometry that generated it, from which it
// can separate what is noise in the LIGHTING from what is detail in the
// SURFACE. That distinction is the thing a spatial denoiser cannot make, and it
// is why v2 removed every denoiser it tried: on a voxel canopy they turned
// thousands of needle-sized faces to felt, because the felt and the needles
// look the same once you have thrown the albedo away.
// ---------------------------------------------------------------------------
RWTexture2D<float4> gGuideAlbedo;    // diffuse albedo of the primary surface
RWTexture2D<float4> gGuideSpecular;  // specular albedo, Fresnel at this angle
RWTexture2D<float4> gGuideNormRough; // world normal in xyz, linear roughness in w
RWTexture2D<float> gGuideDepth;      // NDC depth, matching the projection below
RWTexture2D<float2> gGuideMotion;    // render pixels, this frame -> last frame

// THE TWO OPT-IN FEATURES' PATH STATE IS COMPILED OUT WHILE THEY ARE OFF (2026-10-11 GPU Trace).
// ReSTIR's record (giPos/giNormal/giBeta/giLBefore, primaryPos/Normal) and the demodulated split
// (Ldiff/Lspec/Lemit, demodAlbedo) were behind runtime uniforms, so the compiler carried them
// through every bounce: the camera pass sits at ~154 registers a thread, the cap, and spilled.
// A compile-time 0 lets it drop them: trace 10.27 -> 9.21 ms at 3820x1990 Performance.
// Tracer::renderSample flips them (like V2_OCEAN); a program that never sets them keeps both.
#ifndef V2_TRACE_RESTIR
#define V2_TRACE_RESTIR 1
#endif
#ifndef V2_TRACE_DEMOD
#define V2_TRACE_DEMOD 1
#endif
// ...and the GI cache the frame asks: 0 none, 1 the probes, 2 SHaRC; unset = decided at run time.
#ifndef V2_TRACE_GI
#define V2_TRACE_GI -1
#endif

// ---------------------------------------------------------------------------
// THE PIECES, in the order they always ran. Each is a plain #include of text
// that used to sit right here -- see the header of any of them.
// ---------------------------------------------------------------------------
#include "TraceSurface.slang"   // what a hit IS
#include "TraceWater.slang"   // the water surface
#include "TraceGround.slang"   // the ground: a clipmap of 10 cm column grids, traced directly
#include "TraceRadiance.slang"   // the two ray queries every bounce is made of

#include "Stars.slang"   // the real night sky (drawn by the tone map; the trace keeps it for the water)
RWTexture2D<float> gStarVis;   // how much sky the primary ray saw: the tone map draws the stars through it
// THE E MENU'S GLASS ITEMS AT DISPLAY RESOLUTION (user 2026-11-03: "the white squares in the ui seem to be rendering
// different from the rest of the ui. its a little fuzzy"): they were traced per RENDER pixel into gHolo and stretched up
// to the screen by the tone map's bilinear tap -- at DLSS ultra performance a third of the screen's pixels each way.
// Now each render pixel traces the DISPLAY pixels whose centres fall inside it, into this display-sized texture, which
// the tone map reads 1:1. gItemGlassDim: its size (the tone map's, when Ray Reconstruction upscales).
RWTexture2D<float4> gItemGlass;
cbuffer gItemGlassCB
{
    uint2 gItemGlassDim;
    uint2 gItemGlassPad;
}
#include "TraceLights.slang"   // next event estimation
#include "TraceFog.slang"   // the air

#include "TraceOverlay.slang"   // what is drawn INTO the scene rather than lit by it

// ---------------------------------------------------------------------------
// One camera path, start to finish.
// ---------------------------------------------------------------------------
// ===========================================================================
// FALLING SNOW (user 2026-10-19: "add falling snow ... toggle the snow with \ ...
// obey the 10cm voxel rule ... fall off the grid to allow for smooth motion (like
// the water particles) ... rotate slowly through the air ... subject to wind").
//
// Every flake is a 10 cm cube -- the voxel rule -- placed OFF the grid, as the
// water's floating particles are (waterParticleVoxel), and found the same way: the
// camera's own ray, against a field of them, nothing instanced. The field is a
// lattice of kSnowCellM cells in SNOW SPACE -- the world moved by everything the
// snow has done (snowOffset: the wind the app integrated, plus the fall) -- so a
// flake keeps its cell while the whole fall drifts and gusts as one. A share of
// cells (snowVel.w) holds one, anchored inside the middle of its cell; on that it
// FLUTTERS (a slow wander, < the cell's margin, so it never leaves its cell and the
// cell walk below stays exact) and it TURNS about its own axis at its own slow rate.
// The ray walks the cells front to back (Amanatides-Woo) and stops at the first
// flake it meets -- one a cell, each inside its own, so the first is the nearest.
// Returns the distance (< 0: none), the face normal it hit, and how far that point
// moved this frame (fall, wind, flutter and turn) for the motion guide.
// ===========================================================================
static const float kSnowCellM = 1.2f, kSnowHalfM = 0.05f, kSnowRangeM = 32.0f, kSnowFlutterM = 0.17f, kSnowNearM = 1.0f;
static const float3 kSnowAlbedo = float3(0.88f, 0.90f, 0.94f);
static const float kSnowShare = 0.35f;   // the share of cells that hold a flake (snowVel.w is the overcast now)

float snowHash(float3 c, float k)
{
    return frac(sin(dot(c, float3(12.9898f, 78.233f, 37.719f)) + k * 17.17f) * 43758.5453f);
}
// rotation by `a` about the unit axis `u` (Rodrigues), rows
float3x3 snowRot(float3 u, float a)
{
    const float s = sin(a), c = cos(a), t = 1.0f - c;
    return float3x3(t * u.x * u.x + c, t * u.x * u.y - s * u.z, t * u.x * u.z + s * u.y,
                    t * u.x * u.y + s * u.z, t * u.y * u.y + c, t * u.y * u.z - s * u.x,
                    t * u.x * u.z - s * u.y, t * u.y * u.z + s * u.x, t * u.z * u.z + c);
}
// a flake's middle (world) and turn at time t, the snow moved by S
void snowPose(float3 cell, float t, float3 S, out float3 mid, out float3 axis, out float ang)
{
    const float3 h = float3(snowHash(cell, 1.0f), snowHash(cell, 2.0f), snowHash(cell, 3.0f));
    const float3 g = float3(snowHash(cell, 4.0f), snowHash(cell, 5.0f), snowHash(cell, 6.0f));
    const float3 anchor = (cell + 0.3f + 0.4f * h) * kSnowCellM;
    const float3 flutter = kSnowFlutterM * float3(sin(t * (0.6f + 0.6f * g.x) + h.y * 6.283f),
                                                  0.5f * sin(t * (0.5f + 0.5f * g.y) + h.z * 6.283f),
                                                  sin(t * (0.6f + 0.6f * g.z) + h.x * 6.283f));
    mid = anchor + S + flutter;
    axis = normalize(float3(g.x, g.y, g.z) * 2.0f - 1.0f + float3(0.0f, 0.01f, 0.0f));
    ang = g.x * 6.283f + t * gParams.snowInfo.w * (0.5f + g.y);
}
float snowFlake(float3 o, float3 d, float segM, out float3 nOut, out float3 movedOut)
{
    nOut = float3(0.0f, 1.0f, 0.0f);
    movedOut = float3(0.0f);
    const float t = gParams.snowInfo.y, dt = gParams.snowInfo.z;
    const float3 S = gParams.snowOffset.xyz;
    const float3 q = o - S;   // the ray in snow space (the same direction: it is a translation)
    float3 cell = floor(q / kSnowCellM);
    const float3 stp = float3(d.x >= 0.0f ? 1.0f : -1.0f, d.y >= 0.0f ? 1.0f : -1.0f, d.z >= 0.0f ? 1.0f : -1.0f);
    const float3 ad = max(abs(d), float3(1e-6f));
    const float3 tDelta = kSnowCellM / ad;
    float3 tMax = ((cell + max(stp, float3(0.0f))) * kSnowCellM - q) / (stp * ad);
    float tEnter = 0.0f;
    [loop]
    for (int i = 0; i < 96; ++i)
    {
        if (tEnter > segM) break;
        if (snowHash(cell, 0.0f) < kSnowShare)
        {
            float3 mid, axis;
            float ang;
            snowPose(cell, t, S, mid, axis, ang);
            const float3x3 R = snowRot(axis, ang);   // flake -> world
            const float3 lo = mul(transpose(R), o - mid), ld = mul(transpose(R), d);
            const float3 ild = 1.0f / float3(abs(ld.x) < 1e-6f ? 1e-6f : ld.x, abs(ld.y) < 1e-6f ? 1e-6f : ld.y,
                                             abs(ld.z) < 1e-6f ? 1e-6f : ld.z);
            const float3 t0 = (-kSnowHalfM - lo) * ild, t1 = (kSnowHalfM - lo) * ild;
            const float3 tn = min(t0, t1), tf = max(t0, t1);
            const float tin = max(max(tn.x, tn.y), tn.z), tout = min(min(tf.x, tf.y), tf.z);
            if (tin <= tout && tin > kSnowNearM && tin < segM)   // (none nearer: a flake at the lens fills the view)
            {
                const float3 nl = tn.x >= tn.y && tn.x >= tn.z ? float3(-sign(ld.x), 0.0f, 0.0f)
                                : tn.y >= tn.z ? float3(0.0f, -sign(ld.y), 0.0f) : float3(0.0f, 0.0f, -sign(ld.z));
                nOut = mul(R, nl);
                // WHERE THIS POINT OF THE FLAKE WAS last frame: the same point of it, on its pose then
                const float3 p = o + d * tin;
                float3 midP, axisP;
                float angP;
                snowPose(cell, t - dt, S - gParams.snowVel.xyz * dt, midP, axisP, angP);
                const float3 pPrev = midP + mul(snowRot(axisP, angP), mul(transpose(R), p - mid));
                movedOut = p - pPrev;
                return tin;
            }
        }
        // the next cell along the ray
        if (tMax.x < tMax.y && tMax.x < tMax.z) { tEnter = tMax.x; tMax.x += tDelta.x; cell.x += stp.x; }
        else if (tMax.y < tMax.z) { tEnter = tMax.y; tMax.y += tDelta.y; cell.y += stp.y; }
        else { tEnter = tMax.z; tMax.z += tDelta.z; cell.z += stp.z; }
    }
    return -1.0f;
}

// THE VR SHOWCASE'S SKY (user 2026-11-06: "you didnt set up in the sky correctly" -- the cove's walls in bands of flat
// colour showed a hard grey-to-blue line): the walls and dome are a SKY now -- a glow, by how high the point stands as
// seen from the headset (gClip20, its origin): pale at the horizon, a deeper blue overhead, smooth all the way. Lit
// by every bounce, so it is the scene's skylight too. Its material in gClip24.w, its strength in gClip27.w (the ring
// rows' spare components -- the showcase's own channel, no new constants)
// THE FLOOR INTO THE SKY (user 2026-11-06: "blend in the platform with the sky better"): the cove's off-white floor ran
// to a line where the sky began. Now from 12 m out to its edge at 22 m it stops being a lit floor and becomes the sky's
// horizon -- its colour goes (floorFade, below) and the horizon's glow comes in (skyGlow) -- so at the fillet, where the
// sky starts at its horizon colour, there is nothing left to see. Only the floor's own byte (gClip28.z), and only out
// there: nothing of the scene stands 12 m out.
float floorFadeW(float3 p, uint mtl)
{
    if (!(gClip20.w > 0.0f) || !(gClip28.z > 0.5f) || mtl != (uint)(gClip28.z + 0.5f))
        return 0.0f;
    const float r = length(p.xz - gClip20.xz);
    const float R = gClip28.w > 0.0f ? gClip28.w : 22.0f;   // (the cove's floor radius -- asseteditor.bat's is far bigger)
    return smoothstep(0.55f * R, 0.98f * R, r);
}
void floorFade(inout Hit h)
{
    const float w = floorFadeW(h.p, h.mtl);
    if (w > 0.0f)
        h.mat.albedo *= 1.0f - w;
}
float3 skyGlow(float3 p, uint mtl)
{
    if (gClip20.w > 0.0f && gClip27.w > 0.0f)
    {
        const float w = floorFadeW(p, mtl);
        if (w > 0.0f)
            return float3(0.62f, 0.74f, 0.88f) * gClip27.w * w;   // (the horizon's own colour, as skyGlow's t 0)
    }
    if (!(gClip20.w > 0.0f) || !(gClip27.w > 0.0f) || mtl != (uint)(gClip24.w + 0.5f))
        return float3(0.0f);
    // (ONLY THE COVE'S SKY -- its fillet from 22 m out, its wall and dome; user 2026-11-06: "the textures in the animals
    //  are white. fix the life pallete": a life model's OWN colour table reuses the place's bytes, so a buck's or a
    //  bear's shade could wear the sky's and glowed as it. Nothing of the meadow stands 20 m out or 27 m up.)
    const float2 hd = p.xz - gClip20.xz;
    const float R = gClip28.w > 0.0f ? gClip28.w : 22.0f;   // (20 m out, 27 m up in vr.bat's 22 m cove; with it otherwise)
    if (dot(hd, hd) < (0.91f * R) * (0.91f * R) && p.y - gClip20.y < 1.23f * R)
        return float3(0.0f);
    const float3 d = normalize(p - gClip20.xyz);
    const float t = saturate(d.y * 1.15f + 0.04f);
    const float3 horizon = float3(0.62f, 0.74f, 0.88f), zenith = float3(0.12f, 0.30f, 0.72f);
    return lerp(horizon, zenith, pow(t, 0.7f)) * gClip27.w;
}

// THE HEADSET'S TEXTURES (vr.bat only -- user 2026-11-06: "go ahead and implement all 4 bullet points to vr.bat. make
// sure you are not touching run.bat with these changes"): drawn here, in the headset's own authored frame (the panel's:
// gClip20 its origin and scale -- zero, and so off, everywhere but the showcase), on the parts named in gClip25.w (the
// shell's, the strap's and the cushions' material bytes):
//   the STRAP a woven elastic -- fine ribs along it, cross threads over and under -- with "voxelbit" woven in at the back;
//   the CUSHIONS a knit -- rows of little V stitches;
//   the SHELL a soft-touch grain -- a fine matte speckle and a less glossy finish.
// Each changes the colour AND tilts the shading normal by its relief, so the sun picks it out. Before the denoiser's
// guides are written, so it keeps the texture as the surface's and does not average it away as noise.
// A POINT INTO THE HEADSET'S AUTHORED FRAME, and a direction in and out of it -- the headset TURNS on its podium (user
// 2026-11-06: "make the headset itself rotate on the podium"): world = R (local) + origin, R its yaw (gClip28 cos, sin;
// row-major {c 0 s; 0 1 0; -s 0 c}), so local = R^T (world - origin) / scale
float3 hsToLocal(float3 v)
{
    const float c = gClip28.x, s = gClip28.y;
    return float3(c * v.x - s * v.z, v.y, s * v.x + c * v.z);
}
float3 hsToWorld(float3 v)
{
    const float c = gClip28.x, s = gClip28.y;
    return float3(c * v.x + s * v.z, v.y, -s * v.x + c * v.z);
}
float3 hsPoint(float3 p) { return hsToLocal(p - gClip20.xyz) / gClip20.w; }

float hsHash(int3 c)
{
    uint h = uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return float(h & 0xFFFFFFu) / 16777216.0f;
}
float hsNoise(float3 x)
{
    const int3 i = int3(floor(x));
    float3 f = frac(x);
    f = f * f * (3.0f - 2.0f * f);
    const float a = lerp(hsHash(i), hsHash(i + int3(1, 0, 0)), f.x), b = lerp(hsHash(i + int3(0, 1, 0)), hsHash(i + int3(1, 1, 0)), f.x);
    const float c = lerp(hsHash(i + int3(0, 0, 1)), hsHash(i + int3(1, 0, 1)), f.x), d = lerp(hsHash(i + int3(0, 1, 1)), hsHash(i + int3(1, 1, 1)), f.x);
    return lerp(lerp(a, b, f.y), lerp(c, d, f.y), f.z);
}
// "voxelbit" IN THE GAME'S OWN FONT (user 2026-11-06: "not think you are using the right font. try agian"): the pixels of
// game/3x3-pixel.otf (the px3 face every word in the game is set in), read off the font file -- 5 rows (the ascender, then
// four), each letter its own width, one blank column between; a row a uint, the left column the high bit
static const uint kLogoW[8] = { 4u, 4u, 4u, 4u, 1u, 4u, 1u, 3u };            // v o x e l b i t
static const uint kLogoX[8] = { 0u, 5u, 10u, 15u, 20u, 22u, 27u, 29u };      // (its first column)
static const uint kLogoRows[8][5] = {
    { 0u, 9u, 9u, 10u, 12u },   // v
    { 0u, 6u, 9u,  9u,  6u },   // o
    { 0u, 9u, 6u,  6u,  9u },   // x
    { 0u, 7u, 15u, 8u,  7u },   // e
    { 1u, 1u, 1u,  1u,  1u },   // l
    { 8u, 14u, 9u, 9u, 14u },   // b
    { 1u, 0u, 1u,  1u,  1u },   // i
    { 2u, 7u, 2u,  2u,  1u },   // t
};
static const int kLogoCols = 32, kLogoRowsN = 5;
static const float kLogoCell = 0.016f, kLogoHalfW = 0.5f * kLogoCell * 32.0f, kLogoHalfH = 0.5f * kLogoCell * 5.0f;
// RED AND LIME, HALF THE HEADSET EACH (user 2026-11-06: "can you make half the headset red, and the other half lime
// green. keep the visor the same and the cushions the same"): the left half -- its ear cup's shell and the strap's left
// half -- the ear rings' red, the right half their lime (the rings themselves stay lime on the left and red on the right,
// so each lights against the other colour); the visor and every cushion as they were.
// ...IN PIXELS (user, the same minute: "can you give it a pixel texture"): the game's voxel look -- the surface cut into
// little cubes of space (kHsPixel authored units, ~3.5 mm of the real thing), each one a shade of the colour by a hash
// of its cell, as the wood's palettes give each voxel one of a few shades of its colour.
static const float3 kHalfRed = float3(0.80f, 0.035f, 0.025f), kHalfLime = float3(0.24f, 0.80f, 0.02f);
static const float kHsPixel = 0.035f;
// ...AND THE SEAM BLENDED, as the website's gradient (user 2026-11-06: "make the seem be blended together well, like the
// website was"): across the back, from 0.45 left of the middle to 0.45 right of it, the colour walks red -> orange ->
// yellow -> lime (the hue 0 -> 0.25 of an sRGB colour wheel, its saturation and value held), a step per pixel cell, the
// step dithered by the cell's hash so the band reads as pixels mixing rather than as stripes.
float3 hsHalfColour(float3 q)
{
    const int3 c = int3(floor(q / kHsPixel));
    const float xc = (float(c.x) + 0.5f) * kHsPixel;
    const float jitter = (hsHash(c + int3(17, 211, 5)) - 0.5f) * 0.16f;
    const float t = saturate(smoothstep(-0.45f, 0.45f, xc) + jitter);
    const float hue = 0.25f * t;
    const float3 wheel = saturate(abs(frac(hue + float3(1.0f, 2.0f / 3.0f, 1.0f / 3.0f)) * 6.0f - 3.0f) - 1.0f);
    const float3 srgb = lerp(float3(1.0f, 1.0f, 1.0f), wheel, 0.9f) * 0.94f;   // (saturation 0.9, value 0.94)
    return pow(srgb, 2.2f);   // (albedo is linear)
}
float3 hsPixel(float3 q, float3 base)
{
    const float v = hsHash(int3(floor(q / kHsPixel)) + int3(911, 37, 503));
    const float shade = v < 0.14f ? 0.74f : v < 0.42f ? 0.88f : v < 0.86f ? 1.0f : 1.14f;
    return saturate(base * shade);
}
// THE EYES' LENSES, MATTE (user 2026-11-06: "there seems to be color grading on the video in the eye holes. remove any
// color grading. I see a red and green overlay"): the lens is the visor's glass byte (so panelGlow plays the game in it),
// and that glass is glossy -- inside the headset it mirrored the strap's red and lime behind the eye over the picture.
// There, the glass is pure black and rough: no reflection, no bounce, only the video's own light. The outside visor keeps
// its gloss. (Inside = its depth, unbent from the visor's wrap, below 0 -- as panelGlow's test.)
void lensMatte(inout Hit h)
{
    if (!(gClip20.w > 0.0f) || h.mtl != (uint)(gClip21.x + 0.5f))
        return;
    const float3 q = hsPoint(h.p);
    if (abs(q.x) > 1.0f || abs(q.y) > 0.45f || q.z < -1.6f || q.z > 0.3f)
        return;
    if (length(float2(q.x, q.z + 1.2f)) - 1.2f >= 0.0f)
        return;   // (the outside visor: glossy as it was)
    h.mat.albedo = float3(0.0f);
    // (GLASSY AGAIN, AS THE FRONT IS -- user 2026-11-06: "can you give the inner visor a more glassy texture, like the
    //  front": its own glass's gloss and reflectance kept (roughness / specular untouched -- the front's), only the base
    //  black, so nothing but the video and the reflections show. Was roughness 1 / specular 0, matte, for the tint.)
}
void headsetTexture(inout Hit h)
{
    if (!(gClip20.w > 0.0f) || !(gClip25.w > 0.0f))
        return;
    const uint ids = (uint)(gClip25.w + 0.5f);
    const uint shellId = ids & 255u, strapId = (ids >> 8) & 255u, cushId = (ids >> 16) & 255u;
    if (h.mtl != shellId && h.mtl != strapId && h.mtl != cushId)
        return;
    const float3 q = hsPoint(h.p);   // (authored units: decimetres of the real ~20 cm headset -- turned with it)
    // (ONLY THE HEADSET'S OWN BOX -- user 2026-11-06: "theres green showing the deers tail": a life model's OWN colour
    //  table reuses the place's bytes, so the buck's tail could wear the strap's, and the old 4-unit ball (6 m at the
    //  headset's 15x) reached his walk. The headset fits |x| < 1, |y| < 0.45, z -1.6 to 0.3 authored units)
    if (abs(q.x) > 1.0f || abs(q.y) > 0.45f || q.z < -1.6f || q.z > 0.3f)
        return;
    float3 n = hsToLocal(h.ns);   // (the normal in its frame too; back out at the end)
    if (h.mtl == strapId)
    {
        // THE WEAVE: u along the strap (its arc round the head's middle), v up it (the wide woven strap again since
        // 2026-11-06 -- user: "bring back the strap as it was on the back that was wider")
        const float3 fromMid = float3(q.x, 0.0f, q.z + 0.85f);   // (the strap's middle, z -0.85 since the back came in)
        const float u = atan2(q.x, -(q.z + 0.85f)) * 0.60f, v = q.y;   // (0.60: the back's radius from it -- back z -1.45, 2026-11-06)
        const float kRib = 0.0075f, kCross = 0.011f;
        const float rib = 0.5f + 0.5f * cos(v * 6.2831853f / kRib);
        const float row = floor(v / kRib);
        const float xw = 0.5f + 0.5f * cos(u * 6.2831853f / kCross + (fmod(abs(row), 2.0f) > 0.5f ? 3.14159265f : 0.0f));
        const float w = rib * (0.55f + 0.45f * xw);
        float3 alb = hsPixel(q, hsHalfColour(q));   // (red left, lime right, blended across the back, in pixels)
        // "voxelbit" WOVEN IN at the back, on the outside, in the game's px3 face: 32 columns read left to right as seen
        // from behind (u falling), 5 rows down from its top
        const float vc = v - 0.05f;   // (up from the strap's middle -- the band rises to y 0.05 at the back of the head)
        if (dot(n, normalize(fromMid)) > 0.2f && abs(u) < kLogoHalfW && abs(vc) < kLogoHalfH)
        {
            const int col = int(floor((kLogoHalfW - u) / kLogoCell)), r = int(floor((kLogoHalfH - vc) / kLogoCell));
            bool ink = false;
            int inkL = 0;
            for (int li = 0; li < 8; ++li)
                if (col >= int(kLogoX[li]) && col < int(kLogoX[li] + kLogoW[li]) && r >= 0 && r < kLogoRowsN)
                {
                    ink = ((kLogoRows[li][r] >> (kLogoW[li] - 1u - uint(col - int(kLogoX[li])))) & 1u) != 0u;
                    inkL = li;
                }
            // ("voxel" RED and "bit" LIME -- user 2026-11-06: "make the voxel text on the back red and the bit text a lime
            //  green": the ear rings' two, as albedo)
            if (ink)
                alb = float3(0.86f, 0.86f, 0.84f);   // (WHITE on the red and lime halves -- in them it would vanish; was "voxel" red, "bit" lime)
        }
        h.mat.albedo = alb;
        // (AN EAR CUP wears this byte too -- its shell within 0.36 of its ring's middle: its colour in pixels, but no
        //  woven ribs and the shell's smoother finish)
        const bool cup = min(length(q - gClip22.xyz), length(q - gClip25.xyz)) < 0.36f ||
                         (q.z > -0.3f && abs(q.x) < 0.62f);   // (...or the visor's shell and rim: smooth too, 2026-11-06)
        h.mat.roughness = max(h.mat.roughness, cup ? 0.34f : 0.7f);
        if (!cup)
            n = normalize(n + float3(0.0f, 0.16f * sin(v * 6.2831853f / kRib), 0.0f));
    }
    else if (h.mtl == cushId)
    {
        // THE KNIT: on the plane the surface faces most, columns of V stitches
        const float3 an = abs(n);
        const float2 ab = an.x > an.y && an.x > an.z ? q.zy : (an.y > an.z ? q.xz : q.xy);
        const float colC = ab.x / 0.009f, rowC = ab.y / 0.011f;
        const float k = frac(rowC + abs(frac(colC) - 0.5f) * 1.2f);
        const float stitch = smoothstep(0.12f, 0.45f, k) * smoothstep(0.98f, 0.62f, k);
        h.mat.albedo *= 0.62f + 0.76f * stitch;
        h.mat.roughness = max(h.mat.roughness, 0.95f);
        const float3 t = normalize(cross(n, abs(n.y) < 0.9f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f)));
        n = normalize(n + t * (0.22f * (stitch - 0.5f)));
    }
    else
    {
        // THE SOFT-TOUCH GRAIN: two octaves of fine noise -- a speckle in the colour, a relief in the normal, and a
        // finish less glossy than bare plastic
        const float3 gq = q / 0.006f;
        const float g = 0.65f * hsNoise(gq) + 0.35f * hsNoise(gq * 2.3f + 17.0f);
        h.mat.albedo *= 0.965f + 0.05f * g;
        h.mat.roughness = max(h.mat.roughness, 0.34f);
        const float e = 0.35f;
        const float3 grad = float3(hsNoise(gq + float3(e, 0.0f, 0.0f)), hsNoise(gq + float3(0.0f, e, 0.0f)), hsNoise(gq + float3(0.0f, 0.0f, e))) -
                            hsNoise(gq);
        n = normalize(n - 0.09f * (grad - n * dot(grad, n)));
    }
    h.ns = hsToWorld(n);
}

// THE PANEL'S LIGHT AT A POINT OF THE GLASS (vr.bat): the point into the headset's authored units (it stands unturned:
// gClip20 its origin and scale), then the page's grid over the glass from (-0.97, 0.31), kPanelCw x kPanelCh -- and its
// colour there FILTERED out of this frame's tile of the atlas (user 2026-11-06: "its noisy/blurry still": hard cells,
// one texel each, shimmered against the render; a smooth image at 400 x 128 from the 1080p clip -- vr_panel_atlas.py)
static const int kPanelCw = 400, kPanelCh = 128;
// THE EAR RINGS' RUNNING LIGHT (the page's, user 2026-11-06: "make sure it circles like it used to"): one light round and
// round each ring, a comet's tail behind it -- how far round the hit is (its angle in the ring's own plane), against a
// head that runs round in 1.8 s; 1 for anything that is not a ring. The page's: 0.18 + 10 exp(-9 behind)
// -- A LEVEL'S SCREENS, ANIMATED (earth.bat's Times Square, 2026-11-10: "can you animate the bill boards") -------------
// The emitter row w 3000 + mtl: every billboard face wears that one material (tools/city_gen.py's (1, 1, 254) marker) and
// the picture is drawn HERE, per hit, from where on the wall it is and the wall clock (gParams.waterTime): the wall's own
// plane (a level's walls face +-x or +-z), cut into panel cells 9 x 7 m, each with its own seed -- a new "slide" every 5
// s, one of five kinds: bands scrolling, a pulsing disc, rows of blocky type running sideways, a colour wipe, a sparkling
// grid. Generic pictures, no ads. Returned in HDR, times the row's gain.
float scrHash(float2 q)
{
    q = frac(q * float2(123.34f, 456.21f));
    q += dot(q, q + 45.32f);
    return frac(q.x * q.y);
}
float3 scrHue(float h)
{
    const float3 k = saturate(abs(frac(h + float3(0.0f, 2.0f / 3.0f, 1.0f / 3.0f)) * 6.0f - 3.0f) - 1.0f);
    return k;
}
float3 screenGlow(float3 p, float3 n, float t)
{
    const bool facesX = abs(n.x) > abs(n.z);
    const float2 uv = facesX ? float2(p.z, p.y) : float2(p.x, p.y);
    const float2 cellSize = float2(9.0f, 7.0f);
    const float2 cell = floor(uv / cellSize);
    const float side = floor((facesX ? p.x : p.z) * 0.5f);
    const float seed = scrHash(cell + float2(side * 0.37f, facesX ? 17.3f : 3.1f));
    const float slide = floor(t / 5.0f + seed * 7.0f);
    const float k = scrHash(float2(seed * 91.7f, slide));
    const float2 q = frac(uv / cellSize);
    const float3 c1 = scrHue(frac(seed + slide * 0.27f));
    const float3 c2 = scrHue(frac(seed + slide * 0.27f + 0.42f));
    float3 col;
    if (k < 0.2f)
    {   // bands, scrolling up
        const float v = frac(q.y * 3.0f - t * 0.6f);
        col = lerp(c1, c2, smoothstep(0.35f, 0.65f, v));
    }
    else if (k < 0.4f)
    {   // a disc, breathing
        const float d = length((q - 0.5f) * float2(1.3f, 1.0f));
        const float r = 0.26f + 0.07f * sin(t * 3.1f + seed * 6.0f);
        col = d < r ? c2 * 1.3f : c1 * (0.45f + 0.15f * sin(t * 1.7f));
    }
    else if (k < 0.6f)
    {   // rows of blocky type, running sideways (odd rows the other way)
        const float rows = 6.0f;
        const float row = floor(q.y * rows);
        const float x = q.x * 26.0f + t * 5.0f * (fmod(row, 2.0f) < 1.0f ? 1.0f : -1.0f);
        const float fy = frac(q.y * rows);
        const bool glyph = scrHash(float2(floor(x), row + slide * 13.0f)) > 0.42f && frac(x) < 0.78f && fy > 0.22f && fy < 0.78f;
        col = glyph ? float3(1.0f, 1.0f, 1.0f) : c1 * 0.3f;
    }
    else if (k < 0.8f)
    {   // a colour wipe across
        col = q.x < frac(t * 0.35f + seed) ? c1 : c2;
    }
    else
    {   // a sparkling grid
        const float2 g = floor(q * float2(18.0f, 14.0f));
        const float b = scrHash(g + floor(t * 8.0f) * 0.731f);
        col = lerp(c1, c2, q.y) * (0.25f + 0.75f * b * b);
    }
    return col;
}

float ringChase(float3 p, uint mtl)
{
    if (!(gClip20.w > 0.0f))
        return 1.0f;
    const bool left = mtl == (uint)(gClip23.w + 0.5f), right = mtl == (uint)(gClip26.w + 0.5f);
    if (!left && !right)
        return 1.0f;
    const float3 q = hsPoint(p);   // (turned with the headset)
    const float3 d = q - (left ? gClip22.xyz : gClip25.xyz);
    if (dot(d, d) > 0.16f)
        return 0.0f;   // (not the ring: a life model's own colour wearing its byte, far from the ear -- see skyGlow)
    const float a = atan2(dot(d, left ? gClip24.xyz : gClip27.xyz), dot(d, left ? gClip23.xyz : gClip26.xyz));
    const float uu = frac(a * 0.15915494f);
    const float head = frac(gClip22.w * 0.55f);
    const float behind = frac(head - uu);
    return 0.18f + 10.0f * exp(-behind * 9.0f);
}
float3 panelGlow(float3 p, uint mtl)
{
    if (mtl != (uint)(gClip21.x + 0.5f))
        return float3(0.0f);
    float3 q = hsPoint(p);   // (turned with the headset)
    // THE EYES' GLASS, INSIDE (user 2026-11-06: "make it also play the game like its playing on the outside visor"): behind
    // the shell -- its depth unbent from the visor's wrap (vrheadset.h kRBend 1.2) below 0 -- it shows the same picture,
    // mirrored (it is seen from the other side) and spread over its smaller pane (0.445 x 0.18 of the outside's 0.56 x 0.27)
    const bool inner = length(float2(q.x, q.z + 1.2f)) - 1.2f < 0.0f;
    // (the visor 18% narrower since 2026-11-06 -- vrheadset.h kVisorA 0.82: the picture spread back over the glass's
    //  whole width, not cut off at its sides)
    if (inner)
    {
        // (THE ONE INNER PANE again -- user 2026-11-06: "remove the eye holes. go back to the single visor for the vision":
        //  vrheadset.h's 0.445 x 0.18 pane, the picture's CLEAN middle on it at its own aspect -- the pane's half height the
        //  squircle core's 0.21 (vr_panel_atlas.py fades to black past it, the bars the lenses showed), the sides cropped to
        //  match (+-0.52 of the picture) -- mirrored, as seen from inside)
        q.x = -q.x * (0.21f / 0.18f);
        q.y = q.y * (0.21f / 0.18f);
    }
    else
    {
        q.x *= 1.0f / 0.56f;   // (...and narrower again, 0.82 -> 0.70 -- user 2026-11-06: "make the visor less wide still";
                               //  0.70 -> 0.56, the face cushion's size plus a rim -- "make the visor match the size of the cushion")
        q.y *= 0.33f / 0.27f;   // (...and 18% less tall -- vrheadset.h FB 0.27)
    }
    if (abs(q.x) > 0.97f || abs(q.y) > 0.31f || abs(q.z) > 0.5f)   // (z: the glass, not an animal wearing its byte)
        return float3(0.0f);
    const float pitch = 1.94f / float(kPanelCw);
    const float2 g = float2((q.x + 0.97f) / pitch, (0.31f - q.y) / pitch);
    // (held half a texel inside the tile, so the filter never reaches the next frame's)
    const float2 gc = clamp(g, float2(0.5f, 0.5f), float2(float(kPanelCw) - 0.5f, float(kPanelCh) - 0.5f));
    const int frame = int(gClip21.y + 0.5f), cols = max(1, int(gClip21.z + 0.5f));
    uint tw, th;
    gPanelTex.GetDimensions(tw, th);
    const float2 at = float2(float((frame % cols) * kPanelCw), float((frame / cols) * kPanelCh)) + gc;
    return gPanelTex.SampleLevel(gMoonSamp, at / float2(float(tw), float(th)), 0.0f).rgb * gClip21.w;
}

// THE CAMERA PASS'S BODY, shared by its two entries: the compute kernel (main, every card) and, with V2_SER=1, the
// ray-generation shader (serMain) that re-sorts its threads after each hit (see the ReorderThread in the bounce loop)
void traceMain(uint3 tid);

[numthreads(8, 8, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    traceMain(tid);
}

#if V2_SER
// THE SAME PASS AS RAY GENERATION (2026-11-22, the Nsight GPU Trace of a forest frame at 4K: the camera trace 25.1 of
// 34.7 ms, ~13 of 32 threads busy per instruction, "no instruction" the top stall -- warps running different shading
// paths). A ray-generation thread can be REORDERED (NVIDIA SER); a compute thread cannot. Same body, same bindings
[shader("raygeneration")]
void serMain()
{
    traceMain(uint3(DispatchRaysIndex().xy, 0u));
}
#endif

void traceMain(uint3 tid)
{
    if (tid.x >= gParams.dim.x || tid.y >= gParams.dim.y)
        return;
    const uint2 pix = tid.xy;
    const uint pixIndex = pix.y * gParams.dim.x + pix.x;
    gHolo[pix] = float4(0.0f);   // every pixel, every frame -- see buildMarch

    // One PCG stream per pixel, advanced by the frame index. Seeded from the
    // monotonic tick, not the accumulation index: while the camera moves the
    // accumulation restarts every frame, and seeding from it would redraw the
    // SAME sample over and over.
    Rng rng;
    rng.init(
        uint64_t(pixIndex) + 1ull,
        uint64_t(gParams.tick) * 0x9E3779B97F4A7C15ull + uint64_t(gParams.seed)
    );

    // The blue-noise mask, keyed on the PIXEL and the TICK.
    //
    // The tick and not the accumulation index, for exactly the reason the rng
    // seed above uses it: while the camera moves the film restarts every frame,
    // and an index that keeps returning to zero would freeze the mask into a
    // fixed dither -- the one failure mode a blue-noise pattern has, and a far
    // uglier one than the white noise it replaced.
    const BlueNoise bn = BlueNoise.make(pix, gParams.tick, uint(gParams.blueNoise));

    // The jitter is a whole-frame offset from a Halton sequence, not a per-pixel
    // random one. It is what antialiases the image as samples accumulate: a
    // low-discrepancy sequence covers the pixel evenly in a few dozen frames,
    // where white noise leaves parts of it unvisited for runs at a time.
    const float px = float(pix.x) + 0.5f + gParams.jitter.x;
    const float py = float(pix.y) + 0.5f + gParams.jitter.y;

    const V6Camera c = gParams.cam;
    const float sx = (2.0f * px / float(gParams.dim.x) - 1.0f) * c.halfW;
    const float sy = (1.0f - 2.0f * py / float(gParams.dim.y)) * c.halfH;

    float3 o = c.pos;
    float3 d = normalize(c.w + c.u * sx + c.v * sy);
    if (c.aperture > 0.0f)
    {
        // Everything on the focal plane stays put; only the origin moves, which
        // is what puts the plane in focus and blurs by distance from it.
        const float3 focal = o + d * (c.focusDist / dot(d, c.w));
        // THE JITTER ABOVE IS DELIBERATELY LEFT ALONE. It is one offset for the
        // whole frame, which is what DLSS is told it is; making it per-pixel
        // would be a blue-noise pattern the upscaler is actively compensating
        // for in the wrong direction. The lens is a different matter -- it is a
        // genuine per-pixel 2D sample and bokeh noise is exactly the kind the
        // mask disperses well.
        const float2 l = sampleConcentricDisk(bn.next2D(kBnDimLens, rng));
        o = o + c.u * (l.x * c.aperture * 0.5f) + c.v * (l.y * c.aperture * 0.5f);
        d = normalize(focal - o);
    }

    const float3 primaryDir = d;

    float3 L = float3(0.0f), beta = float3(1.0f);

    // -- PHASE B: the same radiance, kept in three parts ---------------------
    //
    // WHAT wDiff IS. Past the primary vertex nobody tracks lobes any more: the
    // path carries one throughput and the light that comes back down it is
    // whatever it is. But that light was let through the primary surface BY a
    // lobe, and which one decides whether the albedo or the Fresnel term is the
    // factor to divide out. sampleOpaque draws a direction from one lobe and
    // then evaluates BOTH -- one-sample MIS over the lobes -- so the honest
    // answer is not "diffuse" or "specular" but the fraction each contributed
    // at the sampled direction. That fraction is wDiff, computed once at depth
    // 0, and every later contribution is split by it.
    //
    // Set to 1 up front so a path that never gets a primary bounce -- the ray
    // escapes, or the BSDF is black -- puts what it has in the diffuse channel
    // rather than nowhere.
    float3 Ldiff = float3(0.0f), Lspec = float3(0.0f), Lemit = float3(0.0f);
    float wDiff = 1.0f;
    float3 demodAlbedo = float3(0.0f);

    // The guides, filled in from the primary hit below. Held here rather than
    // written where they are found so there is exactly one store per texture
    // per pixel, on a path that also has to handle the ray escaping.
    float3 gAlbedo = float3(0.0f), gSpecular = float3(0.0f), gNormal = -primaryDir;
    float gRough = 1.0f, gViewZ = 0.0f;
    bool specularBounce = true; // the camera ray itself carries no light pdf
    bool viewChain = true;      // no diffuse bounce yet: what this segment shows is the EYE's (the shafts below)
    gSharpUnderwater = true;    // (each path starts as the eye -- see TraceRadiance)
    gGroundLite = false;
    gViewWaterRay = false;
    float bsdfPdf = 1.0f;
    // The pdf the DOME sampler would have had for the direction this path is
    // currently travelling, carried forward from the vertex that chose it so
    // the escape branch can weight the two strategies against each other.
    // Zero means "no light sampler could have produced this direction", which
    // is the truth for the camera ray, for a specular bounce, and for every
    // frame where sky NEE is switched off.
    float skyPdfPrev = 0.0f;
    // STARTS TRUE IF THE EYE IS ALREADY UNDER. `inWater` could only ever be set
    // by CROSSING the surface, so swimming looked like standing in air until you
    // surfaced and dived again. gParams.waterY sits far below the world where
    // the band has no water, so this is false everywhere it should be.
    bool inWater = c.pos.y < gParams.waterY;
    // WHERE THIS PATH LAST CROSSED A WATER SURFACE. Seeded with the frame's
    // global for a camera that starts submerged -- it never crossed one, so
    // there is nothing better to say -- and replaced by the real quad's y the
    // first time the path refracts through one. See Hit::waterTop.
    float waterEntryY = gParams.waterY;
    // ...AND UNDER THE STREAMED GROUND'S LAKES (2026-10-11): their water is the clipmap's,
    // not the global line (which is unset there), so a camera under Lake Tahoe started "in
    // air" -- no absorption, no blue, the bed bright white sand. Asked of the column itself.
    {
        float wTopCam;
        if (!inWater && groundEyeUnderWater(c.pos, wTopCam))   // (the waves at the eye, not the still line -- gEyeUnder)
        {
            inWater = true;
            waterEntryY = wTopCam;
        }
    }
    const bool camUnder = inWater;   // (the camera's own segment is under a lake: kUnderwaterSigmaMul below)
    float primaryDist = -1.0f;
    float4 cloudRefl = float4(0.0f, 0.0f, 0.0f, -1.0f);   // the water's reflected ray for the clouds -- see gCloudRefl
    float starVis = 0.0f;   // the stars' clear sight down this pixel -- see gStarVis
    // Whether the primary vertex is the tool in the player's hand. Read once,
    // by the motion vector -- see the note where it is used.
    bool heldPrimary = false;
    // ...and, for the same reader, how far the thing under this pixel moved
    // since the last frame. Zero unless the primary ray landed on a flyer.
    float3 primaryMoved = float3(0.0f);
    // THE THING SEEN THROUGH THE WATER (user 2026-12-01: "when moving, the crabs, and seashells/pebbles are glitching out",
    // "THE FISH ARE GLITCHING NOW TOO"): a pixel whose primary is the water's surface handed DLSS / frame generation the
    // SURFACE's motion -- but what the eye reads there is the bed and its life, 0.5-2 m deeper, which moves across the
    // screen with its own parallax. Ray reconstruction blended it with the wrong history and the generated frames (5 of
    // 6 at earth.bat's 16 rendered/s) put every pebble, shell, crab and fish in the wrong place while the camera moved.
    // The water is clear and its mirror capped (kWaterReflect), so the first hit past a refracting primary IS what is
    // seen: its point and its own motion go to the guide instead (refraction's small bend left out)
    bool waterRefracted = false;   // (the primary was the water's surface, and the path went on under it)
    bool seenThroughWater = false;
    float3 seenP = float3(0.0f), seenMoved = float3(0.0f);

    // Beer-Lambert extinction under water, from the per-metre transmittance the
    // material carries. Hoisted out of the loop: it is three logs of constants.
    // v1's RATIO, which is the whole of "make the water more blue".
    //
    // What was here -- -log(0.42/0.62/0.55) -- absorbed BLUE harder than green
    // and was tuned when no lake in this engine was ever visible, so nothing
    // ever showed it up. Real water, and v1's, kills red first and lets blue
    // carry: v1 uses (0.24, 0.092, 0.0416) per 10 cm voxel, i.e. (2.4, 0.92,
    // 0.416) per metre, a 5.8:1 spread from red to blue against the 1.45:1 this
    // had -- in the wrong direction.
    //
    // SCALED TO HALF, AND ONLY THE SCALE. v1's lakes average 2.5 m deep and
    // these reach 9.4, where v1's coefficients leave 2% of blue and the water
    // reads as ink. Every channel is halved so the RATIO -- the colour -- is
    // exactly v1's while the water stays see-through at the depths this world
    // actually has: at 5 m, red 0.2%, green 10%, blue 35%.
    //
    // ...EXCEPT IN THE SWAMP (2026-09-28), whose water is BLACKWATER: tannins
    // leached from the cypress and its litter absorb blue hardest, so it goes
    // tea-brown and swallows the bed within a metre -- the dark mirror the
    // cypress stand in. The in-scatter goes olive-brown with it. Set per water
    // segment from where it is, see waterMediumAt; this is the lakes' value.
    float3 waterSigma = float3(1.20f, 0.46f, 0.208f);
    float3 waterScat = float3(0.018f, 0.070f, 0.092f);
    // the camera's view has just gone under a surface: its next segment takes the tint floor
    // (all water the lakes' blue, 2026-10-11 -- see the in-water segment)
    bool viewWaterSeg = false;
    const float kWaterTintM = 6.0f;   // (6, restored 2026-10-14 after an evening at 3 and 1.5: "restore the color the water")
    // (the creeks' own deep-lake navy, kRiverTintM, went 2026-10-11: inland water is the lake's -- see
    //  the in-water segment)

    // -- the neural radiance cache: is this a training path? -----------------
    //
    // HASHED, NOT DRAWN FROM rng. Taking a number out of the pixel's PCG stream
    // would shift every random number after it, so switching the cache on would
    // change the image even in the frames where it predicts nothing. This has to
    // be a decision the renderer can make without disturbing anything else.
    // The primary vertex, kept for ReSTIR: resampling shades x1 using a sample
    // point that may have been found by a different pixel, so it needs to
    // re-evaluate the geometry from HERE rather than reuse the throughput the
    // path happened to carry.
    float3 primaryPos = float3(0.0f), primaryNormal = float3(0.0f, 1.0f, 0.0f);
    bool havePrimary = false;

    // The first indirect vertex, which is the candidate ReSTIR resamples and
    // also the point the radiance cache is asked about. One record serves both.
    bool giHaveVertex = false;
    float3 giPos = float3(0.0f), giNormal = float3(0.0f, 1.0f, 0.0f);
    float3 giBeta = float3(1.0f), giLBefore = float3(0.0f);

#ifdef V2_NRCSDK
    // THE CACHE'S OWN VIEW OF THIS PATH, carried alongside v2's beta and L.
    //
    // NrcContext is per pixel and per sample; NrcPathState is per path and is
    // what every call below threads through. The random number seeds the
    // library's own decision about which vertices to keep for training, so it
    // has to come from the same stream the rest of the path uses or the two
    // disagree about what this pixel is doing.
    NrcBuffers nrcSdkBuffers;
    NrcContext nrcSdkCtx = NrcCreateContext(gNrcConstants, nrcSdkBuffers, pix);
    NrcSetSampleIndex(nrcSdkCtx, 0u);
    NrcPathState nrcSdkPath = NrcCreatePathState(gNrcConstants, rng.nextFloat());
    bool nrcSdkStopAfterDirect = false;
#endif

#ifdef V2_NRC
    const uint nrcHash = (uint(pixIndex) * 73856093u) ^ (uint(gParams.tick) * 19349663u);
    const bool nrcTraining =
        gParams.nrcMode != 0 && (nrcHash % uint(max(1, gParams.nrcTrainEvery))) == 0u;
    bool nrcHaveVertex = false;
    float3 nrcBeta = float3(1.0f), nrcLBefore = float3(0.0f);
    NrcQuery nrcQ;
#endif

    // -- THE E MENU'S GLASS ITEMS (V6Instance::fade, MASK_GLASS -- user 2026-10-25: "make the items 50% transparent on
    //    either side" -> "very noisy.. make them look more like glass" -> "very jittery ... 25% transparent") --------
    // Their own camera pass, into gHolo: the image the tone map lays over the picture AFTER the denoiser, as the build
    // hologram is. No camera trace of the world or the hand meets them (their mask is MASK_GLASS alone), so the path,
    // the guides and Ray Reconstruction's history are only ever what is behind them -- nothing to be noisy. And NOT
    // JITTERED: the frame's Halton offset is what the denoiser takes back out of the picture, and nothing takes it out of
    // gHolo -- the last cut, traced down the jittered ray, shook a fraction of a pixel every frame. Four fixed points of
    // the pixel instead (a rotated grid), averaged: the same every frame, with soft edges. Each face: its own colour lit
    // by the sun at (1 - fade), and a Fresnel rim and sheen toward the edges, as glass catches the light.
    if (gParams.glassOn != 0u && gItemGlassDim.x > 0u)
    {
        const float2 kGlassTap[4] = {float2(-0.125f, -0.375f), float2(0.375f, -0.125f), float2(0.125f, 0.375f),
                                     float2(-0.375f, 0.125f)};
        // the display pixels this render pixel stands for: those whose centres fall inside it -- every display pixel
        // exactly once, whatever the ratio (3 at ultra performance, 1.5 at performance, 1 at DLAA)
        const float2 k = float2(gItemGlassDim) / float2(gParams.dim);
        const int2 d0 = int2(ceil(float2(pix) * k - 0.5f));
        const int2 d1 = min(int2(ceil(float2(pix + 1u) * k - 0.5f)), int2(gItemGlassDim));
        // -- FIRST, IS THERE ANY GLASS HERE AT ALL (user 2026-11-07: "when I hit esc for the esc ui, it lags the game
        //    hard") -- the ESC menu's settings sliders turn this pass on, and it traced 4 rays for EVERY display pixel of
        //    the screen: ~30 million a frame at 3820x1990, more than the frame's own trace at ultra performance (1272x662),
        //    almost all of them missing. Now five probes per RENDER pixel -- its centre and four corners (a corner is
        //    shared with the neighbours, so an edge crossing between two pixels is seen by both) -- and only where one
        //    meets glass does it trace the display pixels below; elsewhere they are written clear. A glass piece smaller
        //    than a render pixel and touching none of its five points is missed; nothing on the menus is that small.
        // (ONE TRACE FOR THE PROBES AND THE TAPS -- 2026-11-23, the slimming, see "ONE CALL SITE" in the bounce loop: the
        //  two loops below were two pasted copies of traceRadiance. Ray s < 5 is a probe; past them, while glass is
        //  near, ray 5 + 4 k + t is display pixel k's tap t. The same rays in the same order)
        const float2 kProbe[5] = {float2(0.5f, 0.5f), float2(0.0f, 0.0f), float2(1.0f, 0.0f), float2(0.0f, 1.0f),
                                  float2(1.0f, 1.0f)};
        const int gw = max(d1.x - d0.x, 0), gh = max(d1.y - d0.y, 0);
        bool glassNear = false;
        float4 glass = float4(0.0f);
        [loop] for (int s = 0; s < 5 + 4 * gw * gh; ++s)
        {
            if (s >= 5 && !glassNear)
                break;
            const int k = (s - 5) >> 2, t = (s - 5) & 3;
            const int2 dp = int2(d0.x + (gw > 0 ? k % gw : 0), d0.y + (gw > 0 ? k / gw : 0));
            float3 gd;
            if (s < 5)
            {
                const float px = (2.0f * (float(pix.x) + kProbe[s].x) / float(gParams.dim.x) - 1.0f) * c.halfW;
                const float py = (1.0f - 2.0f * (float(pix.y) + kProbe[s].y) / float(gParams.dim.y)) * c.halfH;
                gd = normalize(c.w + c.u * px + c.v * py);
            }
            else
            {
                const float gx = (2.0f * (float(dp.x) + 0.5f + kGlassTap[t].x) / float(gItemGlassDim.x) - 1.0f) * c.halfW;
                const float gy = (1.0f - 2.0f * (float(dp.y) + 0.5f + kGlassTap[t].y) / float(gItemGlassDim.y)) * c.halfH;
                gd = normalize(c.w + c.u * gx + c.v * gy);
            }
            const Hit g = traceRadiance(c.pos, gd, MASK_GLASS);
            if (s < 5)
            {
                if (g.hit && g.fade > 0.0f)
                {
                    glassNear = true;
                    s = 4;   // (on to the taps)
                }
                continue;
            }
            if (g.hit && g.fade > 0.0f)
            {
                const float3 ng = dot(g.ns, gd) > 0.0f ? -g.ns : g.ns;   // (the side facing the camera)
                const float cv = saturate(dot(ng, -gd));
                const float fres = 0.04f + 0.96f * pow(1.0f - cv, 5.0f);   // Schlick, glass's F0
                const float lit = 0.45f + 0.55f * saturate(dot(ng, gParams.sky.sunDir));
                const float body = saturate(1.0f - g.fade);
                const float rim = saturate(0.55f * fres + 0.25f * pow(1.0f - cv, 2.0f));
                glass += float4(g.mat.albedo * lit * body * (1.0f - rim) + float3(0.85f, 0.9f, 1.0f) * lit * rim,
                                saturate(body * (1.0f - rim) + rim));   // premultiplied
            }
            if (t == 3)
            {
                gItemGlass[uint2(dp)] = glass * 0.25f;
                glass = float4(0.0f);
            }
        }
        if (!glassNear)
        {
            for (int dy = d0.y; dy < d1.y; ++dy)
                for (int dx = d0.x; dx < d1.x; ++dx)
                    gItemGlass[uint2(dx, dy)] = float4(0.0f);
        }
    }

    for (int depth = 0; depth < gParams.maxDepth; ++depth)
    {
        Hit h;
        bool heldWon = false;   // the camera ray found the hand or a 3D menu (MASK_HELD) -- nothing laid over it after
        // -- ONE CALL SITE FOR THIS VERTEX'S RAYS (user 2026-11-23, "start on this": slim the camera pass) ----------
        //    A compute shader has no real calls: every traceRadiance written here was pasted in whole -- the ground
        //    march, the water, the instance hit, ~7,500 statements each -- and this loop had four of them (the world's,
        //    the hand's, a bounce's, the see-through pane's re-trace), the pass seven in all: 172,497 DXIL instructions,
        //    the "no instruction" stall Nsight measured (the warps waiting on the instruction cache). Now ONE trace,
        //    run as many times as the vertex needs: stage 0 the world (or the bounce's ray), 1 the hand's mask, 2+ the
        //    ray carried on past a pane. The same rays as before, in the same order
        //    (THE WATER'S MIRROR RAY STAYS ITS OWN TRACE -- measured 2026-11-23: carried to the next vertex's trace here,
        //    the program shrank 92,934 -> 71,147 instructions but the camera pass went 16.6 -> 17.5 ms: its 13 values held
        //    across the whole loop cost more registers than the copy cost code.)
        Hit hwFirst;   // (stage 0's world hit while the hand's trace is still to come)
        float3 rayO = o;
        uint rayMask = depth == 0 ? MASK_WORLD : (0xFFu & ~MASK_SHADOW);
        bool rayGrid = depth == 0;   // (the bounces see the still water, not the surf's columns -- see below)
        int rayStage = 0;
        int wing = 0;              // (the panes passed -- the see-through block below)
        float skipped = 0.0f;      // (...and the distance to them, added back to h.t)
        [loop] for (;;)
        {
        const Hit rq = traceRadiance(rayO, d, rayMask, rayGrid);
        if (rayStage == 0 && depth == 0 && gParams.heldOn != 0)
        {
            hwFirst = rq;
            rayStage = 1;
            rayMask = MASK_HELD;
            rayGrid = true;
            continue;
        }
        if (rayStage >= 2)
            h = rq;   // (past a pane: the world behind it)
        else
        {
        if (depth == 0)
        {
            // -- THE TOOL WINS THE PIXEL, WHATEVER IS IN FRONT OF IT --------
            //
            // Two traces, one per mask, and the held one is taken whenever it
            // hit at all rather than when it is nearer. See the note on the
            // masks in Shared.slang: at ten centimetres from the lens the world
            // is routinely closer than a hand, and letting the nearest hit win
            // puts the axe inside every trunk you lean on.
            //
            // ONLY AT DEPTH 0. Every bounce past this one passes both masks, so
            // the tool shadows, occludes and bounces light exactly as the
            // geometry it is -- which is the entire reason it is in the
            // structure rather than drawn over the top.
            // (A bounding-sphere test to skip this second trace was measured
            //  2026-09-23 and bought nothing: the held mask culls every other
            //  instance at the top level almost for free -- +2% and -1% in two
            //  phases of the same run, inside the noise. Not worth a field.)
            // ONLY WHILE A TOOL IS DRAWN (2026-10-11 GPU Trace): with empty hands nothing
            // carries MASK_HELD and the query still walked the top level -- 0.26 ms a frame.
            // (both traces are the one above: stage 0 the world, stage 1 the hand's)
            const Hit hw = rayStage == 1 ? hwFirst : rq;
            Hit hh = rq;
            if (rayStage == 0)
                hh.hit = false;
            h = hh.hit ? hh : hw;
            heldWon = hh.hit;

            // -- AND THE BURIED TOOL DOES NOT GO BLACK --------------------
            //
            // The mask trick above wins the PIXEL for the tool; it does not
            // move the tool. Lean on a trunk and the axe is genuinely inside
            // it, so every ray cast from that surface -- the shadow ray to the
            // sun, every bounce -- starts inside wood and hits the inside of
            // wood. The answer comes back black, and it is not wrong: that is
            // what a surface buried in a tree is lit like.
            //
            // It is still not what should be drawn. A viewmodel intersecting
            // the world is an artefact of bolting an object to the camera, not
            // a situation the wood is in, and a black axe reads as a bug
            // because it is one.
            //
            // SO THE SHADING POINT COMES OUT, and only the point. The pixel is
            // still the tool's, the normal is still the tool's, the depth and
            // the motion vector are untouched -- what moves is where the
            // lighting is gathered FROM, to just in front of whatever the tool
            // is inside. That place is open air by construction, because the
            // ray reached it. The tool is then lit as though it were resting
            // against the trunk rather than inside it, which is exactly what it
            // looks like it is doing.
            //
            // Gated on the world being NEARER than the tool, which is the only
            // case this can fire in -- a tool standing in open shade is not
            // behind anything and keeps the shadow it is honestly in.
            if (hh.hit && hw.hit && hw.t < hh.t)
                h.p = o + d * max(0.0f, hw.t - 0.01f);
        }
        else
        {
            // THE BOUNCES SEE THE STILL WATER, NOT THE SURF'S COLUMNS (2026-10-06,
            // user: "can you optimize it, it runs terrible"): every bounce off the
            // beach or the bed that crossed the sea walked the voxel grid column
            // by column -- the grid was 1.7 ms of the camera trace at the beach.
            // A bounce only carries soft light; the meshed still surface
            // answers it as well.
            // ...AND NOT THE PLAYER'S OWN BODY (user 2026-10-14, a debug video: "the player is artifacting in the
            // water"): in first person the body is shadow-only (MASK_SHADOW) and stands at the camera -- a bounce or a
            // reflection off the water met its head and arm as a dark block by the crosshair and a tint on the drawn
            // arm. It still casts the sun's shadow (traceOccluded); the bounces leave it out.
            // (the trace above: rayMask 0xFF & ~MASK_SHADOW, rayGrid false)
            h = rq;
        }

#if V2_SER
#ifndef V2_SER_DEPTH
#define V2_SER_DEPTH 1
#endif
        // (FROM THE FIRST BOUNCE by default -- V2_SER_DEPTH: the camera's own rays are coherent already, neighbours
        //  hitting neighbours, and re-sorting them every frame measured slower, 32 -> 36-39 ms; 99 = never, the
        //  ray-generation pipeline alone)
        if (depth >= V2_SER_DEPTH)
        // -- RE-SORTED BY WHAT IT HIT (SER): the threads that hit the same kind of thing are regrouped into the same
        //    warps before the shading, so a warp runs one shading path instead of several in turn. The hint, 4 bits:
        //    the instance's kind (ground, water, tree, held, flyer, loose, ground LOD) + 1, 7 for the sky (a miss),
        //    and 8 for a grass blade (its own shading)
        {
            const uint serHint = h.hit ? (min(h.kind, 5u) + 1u) | (h.blade ? 8u : 0u) : 7u;
            // (NVAPI's own call, through import Utils.NVAPI: this Slang's ReorderThread names NvReorderThread in text,
            //  so the HLSL it hands DXC never declared it -- "use of undeclared identifier")
            NvReorderThread(serHint, 4u);
        }
#endif

        // THE BUILD HOLOGRAM, for the camera ray only: what the model would
        // look like standing there, lit by the sun but casting nothing. Its own
        // image, not this path's radiance -- see gHolo.
        // (A NEGATIVE ALPHA IS THE WIRE OUTLINE -- /bench's hovered hammer or blueprint, buildOutline -- white at -alpha)
        // ...NOT JITTERED, AND FOUR POINTS OF THE PIXEL AVERAGED (user 2026-11-29: "the wire outlines are very noisy fix
        // it"): gHolo goes over the picture after the denoiser, so nothing takes the frame's Halton offset back out of it
        // -- a one-pixel line traced down the jittered ray shook a fraction of a pixel every frame and flickered on and
        // off. The glass items' lesson (above): a fixed rotated grid, the same every frame, its average a soft edge
        if (depth == 0 && gParams.buildOn != 0u && gParams.buildAlpha < 0.0f)
        {
            const float2 kWireTap[4] = {float2(-0.125f, -0.375f), float2(0.375f, -0.125f), float2(0.125f, 0.375f),
                                        float2(-0.375f, 0.125f)};
            const V6Camera wc = gParams.cam;
            float cover = 0.0f;
            [unroll] for (int k = 0; k < 4; ++k)
            {
                const float wx = (2.0f * (float(pix.x) + 0.5f + kWireTap[k].x) / float(gParams.dim.x) - 1.0f) * wc.halfW;
                const float wy = (1.0f - 2.0f * (float(pix.y) + 0.5f + kWireTap[k].y) / float(gParams.dim.y)) * wc.halfH;
                const float3 wd = normalize(wc.w + wc.u * wx + wc.v * wy);
                float tw;
                if (buildOutline(wc.pos, wd, h.hit ? h.t + 0.08f : 1e30f, tw)) cover += 0.25f;
            }
            if (cover > 0.0f)
            {
                const float a = -gParams.buildAlpha * cover;
                gHolo[pix] = float4(a, a, a, a);   // premultiplied white
            }
        }
        else if (depth == 0 && gParams.buildOn != 0u)
        {
            float tb;
            float3 nb;
            uint idb;
            if (buildMarch(o, d, h.hit ? h.t : 1e30f, tb, nb, idb))
            {
                const float3 alb = gMaterials[gParams.buildMatBase + idb].albedo;
                const float lit = 0.45f + 0.55f * saturate(dot(nb, gParams.sky.sunDir));
                gHolo[pix] = float4(alb * lit * gParams.buildAlpha, gParams.buildAlpha);   // premultiplied
            }
        }

        // -- ...AND A SNOWFLAKE IN FRONT OF IT ---------------------------
        //
        // THE WEATHER IS SPLICED INTO THE HIT, not drawn over the picture --
        // see flakeNearest. Everything below this line goes on as though the
        // ray had struck a small white surface in mid air, which is what it
        // did: the BSDF shades it, the sun ray shadows it, the sky lights it,
        // the fog fogs it at its own depth and the guides carry its normal so
        // the denoiser does not smear it across the trees behind.
        //
        // PRIMARY ONLY. A bounce ray that could hit a flake would have snow
        // shadowing the wood and lighting it back, which is a metre-scale
        // effect from something a tenth of a metre across -- and it would put
        // this march on every ray in the frame. v1 draws flakes in the
        // primary trace for the same two reasons.
        //
        // NOT THROUGH GLASS OR WATER either: `through` above is the refracted
        // segment and a flake found on it would be snow INSIDE the lake.
        // (not over the hand or a menu -- user 2026-10-28: "the environment seems to block the menus and UIs ... make them
        //  display at all times": a flake nearer than a menu's item took its pixel)
        if (depth == 0 && gParams.snowFall > 0.0f && !inWater && !heldWon)
        {
            const FlakeHit fh = flakeNearest(o, d, h.hit ? h.t : kFlakeRangeM);
            if (fh.hit)
            {
                h.hit = true;
                h.t = fh.t;
                h.p = fh.p;
                h.ng = fh.n;
                h.ns = fh.n;
                // -- AND ITS SURFACE, WHICH IS THE FIELD THAT SHADES ------
                //
                // h.mtl IS NOT THE MATERIAL. It is the neural cache's
                // discrete surface identity and nothing else reads it; what
                // every BSDF, every guide and every light sample asks is
                // Hit::mat. Setting the id alone left `mat` as the SKY ray's
                // zeroed struct -- albedo 0, specular 0 -- and a black body
                // lit by a noon sun is still black. The flakes drew as a
                // field of black blobs against the clouds, which is exactly
                // what an albedo of zero looks like and nothing to do with
                // the march that found them.
                const V6Material sm = gMaterials[gParams.matBase + kSnow0];
                h.mtl = kSnow0;
                h.mat.type = MAT_OPAQUE;
                h.mat.albedo = sm.albedo;
                h.mat.roughness = sm.roughness;
                h.mat.specular = sm.specular;
                // -- THE MATERIAL'S OWN, WITH NOTHING ADDED -------------
                //
                // (user 2026-09-20: "put the snow under the same lighting
                //  pass as everything else.")
                //
                // A translucency of 0.55 was invented here on the argument
                // that one crystal is lit from behind where a metre of lying
                // snow is not. That may be true of real snow and it made the
                // flakes brighter than any other white in the frame, which
                // reads as a second lighting model rather than as a material.
                // The entry is mat::SNOW_0 either way; now it is that entry
                // and nothing else, shaded by the one path every surface in
                // this world goes through.
                h.mat.translucency = sm.translucency;
                h.mat.alpha = 1.0f;
                h.mat.ior = 0.0f;
                h.waterTop = 0.0f;
                h.foam = 0.0f;
                h.held = false;
                h.kind = KIND_FLYER;   // (a falling flake: no snow lies on it)
                h.blade = false;
                h.voxP = h.p;
                h.voxTop = h.p;
                h.shelter = 1.0f;
                h.hurt = 0.0f;
                h.fade = 0.0f;
                // -- ...AND HOW FAR IT MOVED SINCE LAST FRAME ------------
                //
                // (user 2026-09-20: "stop making the snow flicker.")
                //
                // THIS WAS ZERO AND THAT IS THE FLICKER. `moved` is what the
                // motion vector is built from, and zero means "this surface
                // is part of the static world" -- so Ray Reconstruction
                // looked up last frame's colour at the pixel a STATIONARY
                // point would have been at, found the wood behind the flake,
                // and fought with itself every frame. A tenth of a metre
                // across and falling nearly two metres a second is the worst
                // possible case for that.
                //
                // The fall and the wind are both exact functions of the
                // clock, so where the flake WAS is not an estimate: it is the
                // same arithmetic one snowStep earlier.
                h.moved = flakeMoved();
            }
        }

        // -- ...AND THE [\] SNOW'S FLAKES, THE SAME WAY (snowFlake, above) ---
        //
        // (user 2026-10-19: "I want the full pass on the snow flakes")
        //
        // They were lit by a lighting model of their own -- the sky straight
        // up, the sun with its shadow, written as emission and the path ended
        // -- so a flake under the crowns was as bright as one in the open, no
        // moon or campfire lit one, and nothing bounced onto it. Now a flake
        // the camera's ray meets IS that ray's surface, spliced into the hit
        // before anything shades it, exactly as the overlay's above: the BSDF
        // shades it, the sun, the moon and every light are sampled at it, its
        // path bounces on from it, the fog fogs it at its own depth, and the
        // guides carry its depth, its face and how it moved. Its material is
        // the snow's own entry (mat::SNOW_0), nothing added. PRIMARY ONLY and
        // never in the water, for the overlay's reasons.
        if (depth == 0 && gParams.snowInfo.x > 0.5f && !inWater && !heldWon)
        {
            float3 sn, smoved;
            const float ts = snowFlake(o, d, min(h.hit ? h.t : 1e30f, kSnowRangeM), sn, smoved);
            if (ts > 0.0f)
            {
                const V6Material fm = gMaterials[gParams.matBase + kSnow0];
                h.hit = true;
                h.t = ts;
                h.p = o + d * ts;
                h.ng = sn;
                h.ns = sn;
                h.mtl = kSnow0;
                h.privateColour = false;
                h.noEmit = true;          // (a flake is never a lamp)
                h.mat.type = MAT_OPAQUE;
                h.mat.albedo = fm.albedo;
                h.mat.roughness = fm.roughness;
                h.mat.specular = fm.specular;
                h.mat.translucency = fm.translucency;
                h.mat.alpha = 1.0f;
                h.mat.ior = 0.0f;
                h.waterTop = 0.0f;
                h.foam = 0.0f;
                h.held = false;
                h.kind = KIND_FLYER;      // (a falling flake: nothing lies on it)
                h.blade = false;
                h.voxP = h.p;
                h.voxTop = h.p;
                h.shelter = 1.0f;
                h.hurt = 0.0f;
                h.fade = 0.0f;
                h.moved = smoved;         // (the guides' motion -- its fall and its drift, exact)
            }
        }

        // -- A SURFACE YOU CAN SEE THROUGH ---------------------------------
        //
        // "Make their wings 50% transparent." A fly's wing is the only material
        // in this world with alpha under 1, and this is the whole mechanism:
        // with probability 1 - alpha the ray simply CARRIES ON as though the
        // surface were not there, and we trace again from just past it.
        //
        // -- AND AS OF 2026-09-14 NOTHING IN THE WORLD SETS alpha BELOW 1 ----
        //
        // "can you just make the fly wings a solid white voxel. just like
        // everything else in the world." The wing was this block's only
        // subject, through two designs -- a flat 50% pass-through and then a
        // Fresnel dielectric -- and it is now an ordinary opaque white voxel
        // with no material of its own at all.
        //
        // So this is dead until something wants it again. It is kept rather
        // than cut because it costs exactly one compare on a ray that hit
        // something, and because the mechanism is sound and was not the
        // problem; what was wrong was having it at all. If nothing has claimed
        // it by the next time somebody reads this, delete it.
        //
        // STOCHASTIC RATHER THAN BLENDED, and in a path tracer that is not a
        // compromise -- it is the cheaper and more correct of the two. A blend
        // needs the surface behind the wing, which means tracing it anyway, and
        // then has to decide what a half-wing does to a motion vector and to
        // the denoiser's guides. Passing through means the pixel is EITHER the
        // wing or what is behind it, every guide it writes is that surface's
        // own, and the average over the samples the accumulator and Ray
        // Reconstruction already take is the blend.
        //
        // IT DOES NOT SPEND A BOUNCE. This sits before `depth` is used for
        // anything, so a ray that slips through three wings still has its full
        // path length -- a wing is not an interaction, it is a gap.
        //
        // AND THE DISTANCE IS KEPT. h.t comes back measured from the new
        // origin, so the skipped run is added on: primaryDist, the motion
        // vector and gViewZ all read h.t, and a wing three centimetres thick
        // would otherwise pull the whole surface behind it that much nearer.
        //
        // THE CAP IS THREE. Two wings and a margin; past that the ray takes the
        // surface whatever its alpha, which is invisible at any thickness a
        // wing has and bounds the worst case.

        }   // (the first hit's stage: the hand, the hologram, the flakes -- once a vertex, before any pane)
        // (THE PANES ARE A STEP OF THE ONE TRACE ABOVE, not a second copy of it -- see "ONE CALL SITE")
        // (SIX: a window pane is one too -- a look through a house crosses two, through the car four)
        {
            {
                if (!h.hit || h.mat.alpha >= 1.0f || wing >= 6) break;
                // CLEAR GLASS IS NOT DICED (user 2026-11-17: "theres alot of noise on the glass. fix the noise"): the
                // windows' alpha is 0.12 (World: behaviourMtl 6), and a ray in eight stopping at the pane at random was a
                // field of grey specks over whatever stood behind it. Every ray goes through a pane (alpha <= 0.2) and
                // carries its tint -- the same answer every frame; only a wing still rolls
                if (h.mat.alpha <= 0.2f)
                {
                    // ...BUT SEEN, NOT INVISIBLE (user 2026-11-17: "fix the glass on the car it looks invisible" -- it let
                    // 90-95% of everything through and reflected nothing): a window is SMOKED and it MIRRORS THE SKY, as a
                    // windshield does -- Schlick's Fresnel at the pane (8% head on, rising toward the edge-on), the sky in
                    // the mirror direction added through what has come this far, the rest going on through a smoked
                    // grey-green. Still one answer every frame (no dice: no noise). The houses' windows are this glass too
                    const float3 gn = dot(d, h.ng) > 0.0f ? -h.ng : h.ng;
                    const float cosT = saturate(-dot(d, gn));
                    // (...A DARKER GREY, NOT WHITE -- the same evening, "make the cars tint a darker grey, not white": the
                    //  sky in it read as a white sheet; less of it (4% head on, half strength) and a deep neutral grey tint)
                    const float F = 0.04f + 0.96f * pow(1.0f - cosT, 5.0f);
                    const float3 rd = reflect(d, gn);
                    L += beta * F * 0.45f * skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, normalize(float3(rd.x, max(rd.y, 0.02f), rd.z)));
                    beta *= (1.0f - F) * float3(0.30f, 0.31f, 0.32f);
                }
                else if (wing >= 3 || rng.nextFloat() < h.mat.alpha)
                    break;   // this one stopped it
                // Past the face, not on it: a ray restarted exactly at the hit
                // finds the same triangle again.
                const float3 through = h.p + d * 0.004f;
                skipped += h.t + 0.004f;
                // WORLD ONLY. The held tool has already won or lost the pixel
                // in the branch above, and re-running that argument here would
                // let an axe reappear behind a wing it was never in front of.
                // (the loop's one trace, from just past the pane; the default water grid, as this re-trace always had)
                rayO = through;
                rayMask = depth == 0 ? MASK_WORLD : (0xFFu & ~MASK_SHADOW);
                rayGrid = true;
                rayStage = 2;
                ++wing;
            }
        }
        }   // (the one trace's loop)
        h.t += skipped;

        // -- AND A LABEL IN FRONT OF ALL OF IT TAKES THE PIXEL FROM BOTH ----
        //
        // The words over the pause room's buttons -- see holoNearest above, and
        // V2Holo in Shared.slang. They are not in the acceleration structure, so
        // they are tested here against whatever the structure found and win when
        // they are nearer.
        //
        // IT IS A SURFACE, NOT A SPRITE, and the four lines of guide below are
        // the whole reason that distinction is worth anything. A label written
        // over the finished image would have to be reprojected by the DEPTH OF
        // THE WALL BEHIND IT, because that is what the motion vector under it
        // says -- and the plane stands 25 cm proud of that wall, so every step
        // sideways would drag a ghost of the word across it under Ray
        // Reconstruction. Handing over the plane's own depth, its own normal and
        // its own hit point makes the reprojection exact, and it costs four
        // assignments because the path simply ENDS here.
        //
        // IT ENDS HERE BECAUSE IT IS OPAQUE, which is the one place this departs
        // from what a hologram usually means. An additive, see-through word is
        // the obvious reading of the brief and it is unreadable in THIS room:
        // the walls are white at 226 lit to a mean of 180, and adding light to a
        // surface that is already near the top of the range moves it almost
        // nowhere. A saturated emitter that owes the room nothing is the only
        // thing that stays legible against it -- and it is still light rather
        // than paint, because it is brighter than the wall and blooms.
        //
        // NO ALBEDO AND NO SPECULAR IN THE GUIDES. The denoiser demodulates by
        // albedo and a light has none worth dividing out; this is the same entry
        // the bulb makes a few lines below, and for the same reason.
        // -- ...AND NOW THEY ARE NOT TRACED AT ALL (2026-10-07, user: "removing the
        //    ghost from the numbers ... I want clean numbers when they change"). A
        //    word drawn here went through Ray Reconstruction, whose history faded the
        //    old number out under the new one. The tone map draws the words now,
        //    after the denoiser and at display resolution, against this pass's
        //    depth -- see gTextCB in Tonemap.cs.slang. holoNearest stays for any
        //    caller that wants a word IN the light transport; none does.

        if (inWater)
        {
            // -----------------------------------------------------------------
            // ABSORPTION *AND* IN-SCATTER, and the second half is not optional.
            //
            // Beer-Lambert alone is a FILTER: it can only ever darken what is
            // behind it, so over a shaded lakebed it makes black water, which is
            // exactly what "still not blue" was. The blue of real water is not
            // mostly the bed seen through a blue filter -- it is light scattered
            // back out of the water column itself, and a lake over dark mud is
            // still blue because of it. v1 says the same thing in one line:
            // "Beer-Lambert with no in-scatter is a black lake, and in-scatter
            // with no absorption is fog over a perfectly clear one."
            //
            // So the segment gets both, in the right order: what the water adds
            // over this distance is deposited BEFORE beta is attenuated by it,
            // because the light scattered towards the eye is not itself absorbed
            // over the same length.
            //
            // The colour is v1's scatC (0.018, 0.070, 0.092) -- blue-green,
            // dimmer than any surface, and scaled by the sun because a lake at
            // night does not glow.
            waterMediumAt(o.x, waterSigma, waterScat);
#if V2_SMOOTH_WATER
            // DIABLO LAKE'S OWN WATER under WaveWorks (user 2026-11-14, "do all 3": new water shading): a glacial lake -- the
            // rock flour the Thunder Creek and Skagit glaciers grind out hangs in it and scatters the light back, so it is a
            // milky turquoise-jade, not a clear blue, and you see 4-6 m into it, not 20. Red still goes first (the water's
            // own absorption); green and blue are scattered back nearly alike (the flour is white) -- the in-scatter over
            // the extinction comes out about (0.07, 1.5, 1.45): jade-cyan, about as bright as the old blue
            // ...CLEARER (user 2026-11-17: "can you make the water more transparent. I cant see the fish underwater"): the
            // same jade -- the in-scatter over the extinction kept -- at ~40% of both, so you see ~12-15 m into it, not 4-6
            if (gClip34.w > 0.5f)
            {
                waterSigma = float3(0.30f, 0.088f, 0.096f);
                waterScat = float3(0.022f, 0.132f, 0.140f);
            }
#endif
            // ...AND THE SAME WATER WITHOUT WaveWorks (water.bat's pond, user 2026-11-28: "make the color of the water more
            // cyan like north cascades"): the NEW WATER ([L] -> V6Params::waterGlacial, or V2_GLACIAL_WATER=1 compiled in)
            // gives every water this glacial jade-cyan whatever the wave model -- the smooth FFT water's pond was the swamp's
            // tea brown (V2_BLACKWATER) before
#ifndef V2_REFL_TRACE
#define V2_REFL_TRACE 1   // (0: the water's mirror ray compiled out -- a measuring switch, tracer.cpp)
#endif
#ifndef V2_GLACIAL_WATER
#define V2_GLACIAL_WATER 0   // (a program compiled without the tracer's defines -- the cache updates)
#endif
            if (V2_GLACIAL_WATER != 0 || gParams.waterGlacial > 0.5f)
            {
                waterSigma = float3(0.30f, 0.088f, 0.096f);
                waterScat = float3(0.022f, 0.132f, 0.140f);
            }
            // ...A QUARTER CLEARER (user 2026-10-26: "make the water 25% more transparent. then let me toggle between the old
            // water and the new water with \"): V6Params::waterClear scales the absorption and the in-scatter alike -- the
            // same colour, seen a third further; 1 is the old water
            waterSigma *= gParams.waterClear;
            waterScat *= gParams.waterClear;
            // THE WATER AS IT IS, before the view's tint thickens it below -- the SUN reaches the bed (and the seaweed on
            // it) through this, not through the tint (user 2026-10-14: "I cant even see the seaweed underwater": lit
            // through the thickened water and then seen through it, seaweed 5 m down kept ~2% of its colour)
            const float3 sunSigma = waterSigma;
            // THE WATER'S COLOUR BY DEPTH (kWFDepthTint -- user 2026-12-01's underwater pass, #3): one teal haze at every depth
            // before; now the segment's middle depth under its surface tints what it scatters back -- greener and brighter in the
            // top metres where the sun is full, bluer and darker past ~15 m where the red and green are spent. The sun's own
            // path to the bed (sunSigma, above) is left as it was
            if (waterOn(kWFDepthTint))
            {
                const float midY = o.y + d.y * 0.5f * (h.hit ? min(h.t, 60.0f) : 30.0f);
                const float dep = max(0.0f, waterEntryY - midY);
                const float tD = smoothstep(1.5f, 18.0f, dep);
                // (the deep end lighter -- user 2026-12-01: "the underwater is too dark ... the shallow areas are fine, but the
                //  deeper areas are too dark": was (0.55, 0.72, 1.05) scattered back and 1.15x absorbed -- a gentle blue now)
                waterScat *= lerp(float3(0.95f, 1.18f, 1.02f), float3(0.88f, 0.98f, 1.12f), tD);
                waterSigma *= lerp(float3(1.0f, 0.92f, 1.0f), float3(1.03f, 0.98f, 0.95f), tD);
            }
            // A DIVER'S VIEW ENDS WITHIN THE CAMERA'S REACH (user 2026-10-14: "the underwater is still very laggy"): the
            // camera's own segment under a lake is thickened so it fades to the water's colour inside kUnderwaterViewM
            // (traceRadiance's cut) -- the clearest blue under 1% by ~55 m, Tahoe's real sight is ~25-30 m -- so the cut
            // is never seen, and every pixel's ray stops at 60 m instead of walking 150 m of columns. Scattering and
            // absorption scaled alike: the same colour, nearer.
            // (1.4 since 2026-11-17, "I cant see the fish underwater" -- 2.3 drew a diver's own view to a wall of jade at a
            //  few metres; still under 1% well inside the 60 m cut)
            if (depth == 0 && camUnder) { waterSigma *= 1.4f; waterScat *= 1.4f; }
            const float wDist = h.hit ? h.t : 60.0f;
            // ALL WATER THE LAKES' BLUE (user 2026-10-11: "you have areas in the pine forest where the
            // water isnt blue but grey or green looking. make all water on the map all the same blue
            // color. like the lakes currently are"): the clear lake medium only colours with LENGTH, so
            // a pond under a metre deep showed its pale bed through near-colourless water. The view's
            // own segment under the surface is coloured as if at least kWaterTintM long -- its
            // absorption, its in-scatter and the bed's sun path all scaled together -- so shallow water
            // reads as the lakes' blue; water deeper than that is exactly as it was.
            // ...AND THE RIVERS THE DEEP LAKE'S BLUE (same day, user: "make the river water a darker
            // blue actually" -> "the same color as the deep lake water"): water with dry ground on BOTH
            // sides is a creek or a pond, not a lake. Eight probes kRiverProbeM round where the view
            // went under: a lake's straight shore has ~3 of them dry (the landward side), a creek ~6. A narrow water's tint floor runs on to kRiverTintM -- the segment coloured as that
            // much water, every term scaled alike, which IS a deep column: its bed hidden, its colour
            // the deep lake's -- blended over 3..5 dry probes, so a lake's coves and shallows keep the
            // lakes' turquoise.
            // ...AND INLAND WATER IS THE LAKE'S (user 2026-10-11: "fix the water thats located within land:
            // just make it match the lake water"): the creek test -- eight probes round the entry, water
            // with dry ground on both sides tinted as 60 m of it -- went: it painted ponds a navy the lake
            // never wears at their depth, in patches where the probes disagreed. Every water takes the
            // lake's floor now (kWFNoTint still turns even that off, the A/B).
            if (viewWaterSeg && (gParams.waterFlags & kWFNoTint) != 0u) viewWaterSeg = false;   // the A/B
            // ...AND DEEP BLUES IN ALL OF IT (user 2026-10-13: "can you add deep blues to all water" -- a screenshot of a
            // pond one flat turquoise beside the lake going navy in its depths): the colour now GROWS with the depth the
            // view goes through, kWaterDepthGain times as fast -- a pond's middle reaches the deep lake's blue, its rim
            // keeps the turquoise floor -- every term scaled alike, as the floor's are
            if (viewWaterSeg)
            {
                viewWaterSeg = false;
                // (12 -> 6, user 2026-10-14: "make the water 25% transparent" -> "it still isnt reading as transparent":
                //  the 25% off the medium itself barely showed under this x12 -- the view's water is half as thick now)
                const float kWaterDepthGain = 12.0f;   // (12, restored 2026-10-14 after an evening at 6 and 3: the lakes' colour)
                waterSigma *= max(kWaterDepthGain, kWaterTintM / max(wDist, 0.05f));
            }
            float3 wTr = exp(waterSigma * -wDist);
            const float3 wTr0 = wTr;
            float diverFade = 0.0f;
            // A DIVER'S VIEW ENDS IN THE WATER'S OWN COLOUR (user 2026-11-17, a photo from under the lake: a strip of sky and
            // shore between the surface's underside and the depths -- "when under water there is this rendering error"):
            // the clearer water (same day) no longer hid what the thick one did, the rays leaving through the surface far
            // off at a grazing angle (there it should be a mirror) and the 60 m cut. Under the surface the camera's own
            // ray is clear to kDiverClearM, then fades to the water's in-scatter, wholly by kDiverFadeM
            if (depth == 0 && camUnder) {
                const float kDiverClearM = 20.0f, kDiverFadeM = 45.0f;
                diverFade = smoothstep(kDiverClearM, kDiverFadeM, wDist);
                wTr *= 1.0f - diverFade;
            }
            const float wSun = saturate(0.25f + gParams.sky.sunDir.y * 2.0f);
            // (A FOG UNDER THE WATER was here 2026-10-18 -- added, halved, then removed the same evening, user:
            // "remove the fog entirely from the water")
            if (waterOn(kWFScatter))
            {
                // -------------------------------------------------------------
                // GOD RAYS -- THE IN-SCATTER IS MARCHED, NOT INTEGRATED.
                //
                // (user 2026-09-18: "can you add god rays to underwater like v1
                // had.")
                //
                // WHY THE CLOSED FORM COULD NEVER HAVE SHOWN THEM. What was
                // here was scatC * (1 - wTr): the exact analytic integral of
                // in-scatter through a HOMOGENEOUS medium. It is the right
                // answer to the question it asks, and that question has no
                // position in it -- every point along the segment contributes
                // the same thing, so the water can only ever come out as an
                // even wash. A shaft is the opposite: it is the in-scatter
                // being BRIGHTER in some places than others.
                //
                // WHAT MAKES THE SHAFTS is the same thing that makes the webs on
                // the bed. Sunlight is focused by the surface before it ever
                // reaches the water below, so the volume is lit through the very
                // same caustic pattern -- v1 projects each sample UP the sun
                // direction onto the surface and reads the caustic there, which
                // is exactly where that sample's light came through. The webs on
                // the bed and the shafts in the water are one phenomenon seen
                // two ways, and they line up because they share waterCaustic.
                //
                // IT IS THE SAME BRIGHTNESS IT WAS. The step weight is
                // waterSigma * dt * exp(-waterSigma * t), which sums to exactly
                // (1 - wTr) over the segment -- so with the caustic flat this is
                // the old term to floating-point noise. v1's modulation is
                // 0.45 + 1.75 * caust, whose mean is 1.0 for the same reason:
                // this adds structure without moving the exposure.
                //
                // FOUR STEPS, JITTERED. v1 uses four and says why -- the
                // estimator is unbiased, so the accumulator and Ray
                // Reconstruction converge on the same image a finer march would
                // give, and only the per-frame noise rises. Unjittered, four
                // steps would band into four visible shells.
                const int kWSteps = 4;
                const float dtW = wDist / float(kWSteps);
                const float3 scatC = waterScat;
                // Floored for the same reason the bed's slant path is: a sun on
                // the horizon would otherwise divide the downward path to
                // infinity and black the whole column out in one frame.
                const float sinEl = max(gParams.sky.sunDir.y, 0.08f);
                // (their own switch since 2026-12-01; and ONLY WHILE THE CAMERA IS UNDER -- user the same day: "can you turn the light
                //  shafts off from above the water. but keep them while underwater")
                const bool shafts = waterOn(kWFShafts) && camUnder && gParams.sky.sunDir.y > 0.0f;
                // ...THE EYE'S OWN SEGMENTS ONLY (the 10-14 perf pass: 0.5 ms of the shore's trace): a segment after a
                // diffuse bounce is indirect light, where no shaft can be told apart -- it takes the web's MEAN weight
                // (0.45 + 1.75 * E[waterCaustic] = 0.72, measured over the noise), the same exposure without 8 noises
                const bool shaftsHere = shafts && viewChain;
                const float kShaftMeanW = 0.72f;
                float tw = dtW * rng.nextFloat();
                float3 acc = float3(0.0f);
                [unroll] for (int ws = 0; ws < kWSteps; ++ws)
                {
                    const float3 p = o + d * tw;
                    // HOW DEEP THIS SAMPLE IS, measured from the surface the
                    // path actually came in through. waterEntryY rather than
                    // gParams.waterY for the reason the bed's note gives: the
                    // global is the CAMERA band's line and this segment may be
                    // under a pond in another one.
                    const float dBelow = max(0.0f, waterEntryY - p.y);
                    // The sun's own loss on the way down to here. This is what
                    // makes a shaft fade with depth rather than running to the
                    // bed at full strength.
                    const float3 lightT = exp(waterSigma * -(dBelow / sinEl));
                    float caW = shafts ? kShaftMeanW : 1.0f;
                    if (shaftsHere)
                    {
                        // Up the sun to the surface: that is where this sample's
                        // light came through, so that is where to read the web.
                        const float2 up = float2(p.x, p.z) +
                                          float2(gParams.sky.sunDir.x, gParams.sky.sunDir.z) *
                                              (dBelow / sinEl);
                        // (on the bed's 10 cm grid, as the bed's own -- "pixelate the caustics", 2026-10-25)
                        caW = 0.45f + 1.75f * waterCaustic((floor(up / kVoxelM) + 0.5f) * kVoxelM, cauClock(),
                                                           1.11f / featureSizeM(tw, 1.11f));
                    }
                    acc += scatC * wSun * caW * lightT * exp(waterSigma * -tw) *
                           (waterSigma * dtW);
                    tw += dtW;
                }
                L += beta * acc;
                // (...and what the faded far water would have glowed with in its place: the in-scatter of an endless
                //  column from here -- the marched integral's own limit -- so the view ends in the lake's colour, not dark)
                if (diverFade > 0.0f)
                    L += beta * diverFade * wTr0 * scatC * wSun * (shafts ? kShaftMeanW : 1.0f) *
                         exp(waterSigma * -(max(0.0f, waterEntryY - o.y) / sinEl));
                // FLOATING PARTICLES (user 2026-10-14) -- 10 cm voxels (waterParticleVoxel), the camera's own segment
                // only: the nearest one in front of what the view meets is a small pale cube lit by the sun through the
                // water above it, and it hides what is behind it
                if (depth == 0)
                {
                    const float4 pv = waterParticleVoxel(o, d, min(wDist, 10.0f), gParams.waterTime);
                    if (pv.w > 0.0f)
                    {
                        const float3 pp = o + d * pv.w;
                        const float dDown = max(0.0f, waterEntryY - pp.y) / max(gParams.sky.sunDir.y, 0.08f);
                        const float ndl = max(dot(pv.xyz, gParams.sky.sunDir), 0.0f);
                        const float3 lit = float3(0.62f, 0.66f, 0.56f) *
                                           (INV_PI * gParams.sky.sunRadiance * kSunSolidAngle * (0.15f + 0.85f * ndl) *
                                                exp(waterSigma * -dDown) * wSun +
                                            waterScat * 1.5f * wSun * exp(waterSigma * -(0.5f * dDown)));   // (the fill fades with depth too)
                        L += beta * lit * exp(waterSigma * -pv.w);
                        beta = float3(0.0f);
                    }
                }
            }
            if (waterOn(kWFAbsorb)) beta *= wTr;

            // -----------------------------------------------------------------
            // CAUSTICS -- the webs a lake's surface focuses onto its bed.
            //
            // NOT TRACED, AND DELIBERATELY. A path tracer finds these honestly,
            // through specular-to-diffuse paths, and at the sample counts a
            // moving camera has they arrive as salt-and-pepper fireflies rather
            // than as webs. v1 draws them instead; waterCaustic is v1's.
            //
            // THE GATE IS `inWater`, AND THE FIRST VERSION GOT THIS WRONG. It
            // asked whether the hit was below gParams.waterY, which is true of
            // every hillside under 33 m whether or not there is a drop of water
            // above it -- so the webs appeared across dry ground in the open
            // wood. Being INSIDE the water is the real question, and it is the
            // one the path already answers: this segment is under the surface,
            // so whatever it lands on is being seen through water by definition.
            //
            // AND IT NEEDS THE SUN, because caustics are focused SUNLIGHT. Faded
            // rather than switched, or the webs vanish on a single frame.
            if (h.hit && h.mat.type == MAT_OPAQUE)
            {
                // -------------------------------------------------------------
                // THE OTHER HALF OF BEER-LAMBERT, AND IT IS NOT OPTIONAL NOW.
                //
                // With water no longer casting a shadow (see traceOccluded) the
                // sun reaches the bed at FULL strength, and only the EYE path
                // is attenuated. Sand under a metre of water then comes out as
                // bright as the dry beach beside it -- v4's note calls the
                // result "a swimming pool", and it is the exact artifact you
                // trade for the black bed if you fix one without the other.
                //
                // Light is absorbed on the way DOWN too. Marching that is a
                // second trace per shaded point, so it is analytic instead:
                // the surface is the plane at gParams.waterY, the slant path
                // through it is depth / sin(elevation), and the bed's albedo
                // carries the loss. v4 does exactly this.
                //
                // FREE SIDE EFFECT, and a wanted one: the caustics below fade
                // with depth, because they multiply an albedo this has already
                // darkened. A deep lake stops wearing its shallows' webs.
                if (waterOn(kWFSunPath))
                {
                    // THE SURFACE THE PATH CAME IN THROUGH. Same correction as
                    // the crest exit and for the same reason -- gParams.waterY
                    // is the camera band's line and this bed may be under a
                    // pond in the other band. waterEntryY is recorded where the
                    // path last crossed a surface; it falls back to the global
                    // for a submerged camera that never crossed one.
                    const float depth = max(0.0f, waterEntryY - h.p.y);
                    // Floored so a sun on the horizon does not divide the slant
                    // path to infinity and take the bed to black in one frame.
                    // ...THE KEY LIGHT'S HEIGHT, NOT THE SUN'S (user 2026-12-09, a night shot under a lake: "extend the light
                    // further down in to the water"): at night the sun is under the horizon, so this sat on its 0.08 floor
                    // and every metre of depth was 12.5 m of water on the way down -- the bed went black a metre under. The
                    // moon lights the night (keyDir), so its height sets the slant
                    const float sinEl = max(keyDir(gParams.sky).y, 0.08f);
                    // ...THE BED THROUGH THE VIEW'S WATER, as ever (its colour IS the lakes' -- turquoise at the rim, deep
                    // blue in the middle); A PLANT OR A STONE IN IT (a model's colour, id >= mat::TREE_BASE 84) through the
                    // water as it is: the seaweed lit through the tint and seen through it again kept ~2% -- black strands
                    // ...AND THE LIGHT GOES TWICE AS DEEP (same request): the way DOWN absorbs at kLightDownMul of the view's
                    // rate -- the colour (the ratio) kept, the bed at 6 m lit as it was at 3 m; the eye's own path untouched
                    const float kLightDownMul = 0.5f;
                    h.mat.albedo *= exp(-(h.mtl >= 84u ? sunSigma : waterSigma) * (kLightDownMul * depth / sinEl));
                }

                const float sun = waterOn(kWFCaustic)
                                      ? saturate(gParams.sky.sunDir.y * 8.0f)
                                      : 0.0f;
                // PIXELATED (user 2026-10-25: "can you pixelate the caustics in the water"): read once per 10 cm voxel
                // cell -- its middle -- so every voxel's top wears one flat brightness of the web, blocky as the world is
                // ...AND IN HARD STEPS, AS THE VOXEL FOAM IS (user 2026-11-14: "pixelize the caustics as well"): each cell
                // one of four flat levels -- dark, dim, lit, bright -- not a smooth ramp between cells, so the web reads
                // as blocks; the cell grows with range as the foam's (featureSizeM), so far off it never shimmers
                const float cauCell = featureSizeM(h.t, kVoxelM);
                const float2 cauP = (floor(h.p.xz / cauCell) + 0.5f) * cauCell;
                if (sun > 0.0f)
                {
                    // The webs are about 1.1 m across as authored; held to
                    // kFeaturePx pixels so they do not wash out at range.
                    // ...ON A STEPPED CLOCK (user 2026-11-17: "make the causitcs pixelated in the water. I thought we did this
                    // already. but do it again"): the blocks WERE there, but they changed every frame, and the lake is seen
                    // through a surface the denoiser is told is a mirror (gAlbedo 0 on MAT_DIELECTRIC) -- so Ray
                    // Reconstruction's history averaged the hard steps into a soft moving web. Each block now holds its
                    // level for 1/8 s, pixel-art animation: long enough for the history to settle ON the block
                    const float web = waterCaustic(cauP, cauClock(), 1.11f / featureSizeM(h.t, 1.11f));
                    const float webQ = floor(saturate(web) * 3.0f + 0.5f) / 3.0f;
                    // (HALF AS STRONG, user 2026-12-01: "make the caustics on the shore 50% more transparent" -- was 1.6)
                    h.mat.albedo *= 1.0f + 0.8f * sun * webQ;
                }
            }
        }

        // (THE SNOW THAT LAY AS PAINT IS GONE -- user 2026-10-19: "it seems like you are recoloring the tree voxels to
        //  white. DO NOT RECOLOR VOXELS TO WHITE". Snow is only ever voxels of its own now: the ground's piles
        //  (snowPileRows in TraceGround.slang) and the pines' snow-dressed copies (TreeStream::setWorldSnow).)

        if (!h.hit)
        {
#ifdef V2_NRCSDK
            // The path left the world. The cache needs to know, because a
            // path that escaped is a COMPLETE observation -- the radiance
            // along it is final and can be trained on, where a path that was
            // merely cut short cannot.
            NrcUpdateOnMiss(nrcSdkPath);
#endif
            // NOT THE SKY FROM UNDER THE WATER (user 2026-12-01, earth.bat under the lake: "notice the water artifacting at a
            // distance... it seems to be transparent"): a ray still IN the water that hits nothing went out past the drawn
            // surface's reach -- a white band of sky along the horizon. From below, a shallow ray at the surface is turned
            // back (total internal reflection) and the far water is only more water: the medium's in-scatter above has
            // already given this segment its colour, and nothing past it is seen
            if (inWater) break;
            // Escaped: the sky. The dome is never light-sampled, so it always
            // arrives at full weight; the disk may have been, so it is weighted
            // against the cone pdf that could have found it.
            //
            // BELOW THE HORIZON THE CAMERA SEES SKY, MIRRORED. skyDome's own
            // answer there is a dim ground fade, which from any height read as
            // a flat grey-brown floor cut hard against the haze. Folding d.y
            // keeps it continuous at the horizon. depth == 0 only: a bounce
            // that escapes downward still gets the ground fade, so no lighting
            // changes -- only what the eye sees past the edge of the world.
            float3 sky = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp,
                                 depth == 0 ? float3(d.x, abs(d.y), d.z) : d);
            // THE DOME IS NOW REACHABLE TWO WAYS, so it can no longer arrive at
            // full weight. Before sky NEE existed this was correct because
            // continuing the path was the only strategy that could find the
            // dome; now sampleSkySplit finds it too, and a pair of strategies
            // that both pay in full is the textbook double count -- it would
            // show up as the whole sky getting brighter, not as an error.
            //
            // Guarded on skyPdfPrev rather than on the toggle so that turning
            // sky NEE off restores the old weight exactly, with no second place
            // to keep in step.
            if (!specularBounce && skyPdfPrev > 0.0f)
                sky *= powerHeuristic(1.0f, bsdfPdf, 1.0f, skyPdfPrev);
            // The moon rides in the same slot as the sun disk: same cone size,
            // same MIS weight, and exactly one of them is ever non-zero
            // because they sit at opposite points of the sky.
            const float3 disk = skyDisk(gParams.sky, d) + moonDisk(gParams.sky, d, gMoonTex, gMoonSamp);
            if (!isBlack(disk))
            {
                const float lightPdf = uniformConePdf(keyCosR(gParams.sky));
                const float w = specularBounce ? 1.0f : powerHeuristic(1.0f, bsdfPdf, 1.0f, lightPdf);
                sky += disk * w;
            }
            // -- SHOOTING STARS, down the PRIMARY ray and at night -----------
            //
            // Ahead of the deck, so a cloud drawn over them hides one -- which
            // is what a cloud does. Emissive and added rather than composited:
            // a meteor is a light in the sky, not a surface in front of it.
            //
            // depth == 0 for the same reason the deck is: a meteor is worth
            // nothing to an indirect bounce that escaped, and eight slots of
            // arithmetic on every one of those would be paid millions of times
            // a frame to change no pixel.
            if (depth == 0)
            {
                // NIGHT, from the sun's own elevation, smoothed across the
                // last few degrees so nothing switches on at a hard edge. The
                // meteors are gone entirely by the time the sun is up, which
                // is one compare on a value that is exactly 0 all day.
                const float ny = saturate((0.02f - gParams.sky.sunDir.y) * 8.3333f);
                sky += meteors(d, gParams.skyTime, ny * ny * (3.0f - 2.0f * ny));
                // ...and the stars: the tone map draws them at DISPLAY
                // resolution, through what of this sky the clouds and the
                // haze leave clear (gStarVis -- see Stars.slang)
                starVis = 1.0f;
            }

            // -- THE DECK, over the sky and only down the PRIMARY ray --------
            //
            // Composited as a surface with alpha rather than blended against
            // the raw sky, so an opaque cloud hides the sun DISK completely
            // instead of letting a fifth of a very bright disk through as a
            // crisp circle. The brightness still arrives -- as the deck
            // scattering the sun, which is what the phase function and the
            // light march are for, so a cloud in front of the sun glows.
            //
            // depth == 0 ONLY. A miss at depth > 0 is an indirect bounce that
            // escaped, and putting a 28-step march with a 4-step light march
            // inside it on every one of those would cost more than the entire
            // path trace. The sky those bounces see is the clear-sky dome, which
            // is the same approximation every other cache in here already makes.
            if (depth == 0 && gParams.clouds != 0)
            {
                // THE UNBOOSTED DISC, THEN THE DECK'S OWN NIGHT KEY. Taking
                // keyRadiance here took moonKey with it -- 300, calibrated for
                // surfaces lit through NEE -- while ambC below comes from the
                // dome with no boost at all. sunC 1.62 against ambC 0.003 is
                // the white deck over the black sky: the moon's surface
                // calibration leaking into a consumer that never wanted it.
                const float3 sunC = keyDiscRadiance(gParams.sky) *
                                    keySolidAngle(gParams.sky) * gParams.cloudSun *
                                    (gParams.sky.sunDir.y > 0.0f ? 1.0f : gParams.cloudMoonKey);
                const float3 ambC =
                    skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(0.0f, 1.0f, 0.0f)) * gParams.cloudAmb;
                // The colour a far cloud fades INTO: the dome just above the
                // horizon, with no sun disk in it. Taking the disk here would
                // let a distant cloud fade toward the brightness of the sun
                // itself, which is the hole-in-the-cloud the alpha composite
                // exists to prevent.
                const float3 hazeC =
                    skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, normalize(float3(d.x, max(d.y, 0.02f), d.z)));
                // (gCloudDeck.y: 1 the Cumulus port -- Cumulus.slang, user 2026-11-17 "port the cumulus library to our engine
                //  to replace our clouds"; 0 the old deck, V2_CLOUDS_OLD=1)
                // (the Cumulus port is NOT marched here: one call after the fog serves the sky and the ground alike --
                //  2026-11-17, a second inlined copy of its loop in this megakernel took the first frame's compile to 271 s)
                const float4 deck = gCloudDeck.y > 0.5f
                    ? float4(0.0f, 0.0f, 0.0f, 0.0f)
                    : cloudMarch(gCloudVol, gCloudSamp, gParams.cam.pos, d, keyDir(gParams.sky),
                               sunC, ambC, hazeC, gParams.cloudWindT,
                               cgIGN(float2(pix), gParams.tick));
                sky = sky * (1.0f - deck.a) + deck.rgb;
                starVis *= 1.0f - deck.a;
            }
            // THE SNOW'S OVERCAST (snowVel.w, 0..1 -- user 2026-10-19: "make the sky dark and cloudy when it snows"): the
            // deck alone keeps blue between its cells however thick it is set, so the sky itself goes to a cold grey --
            // seen, and as the light it gives everything it falls on (a bounce that escapes reads it here too)
            if (gParams.snowVel.w > 0.0f)
                sky = lerp(sky, dot(sky, float3(0.2126f, 0.7152f, 0.0722f)) * float3(0.86f, 0.89f, 0.94f), 0.85f * gParams.snowVel.w);
            L += beta * sky;
            // The sky down the PRIMARY ray is modulated by no surface at all,
            // so it is emission. Deeper than that it arrived through the
            // primary lobe like everything else and splits with it.
            if (depth == 0)
            {
                Lemit += beta * sky;
                primaryDist = 1e5f;
            }
            else
            {
                const float3 c = beta * sky;
                Ldiff += c * wDiff;
                Lspec += c * (1.0f - wDiff);
            }
            break;
        }

        headsetTexture(h);   // (the vr showcase's headset only -- see headsetTexture; nothing anywhere else)
        lensMatte(h);        // (...and its eye lenses matte: the video, no reflections over it)
        floorFade(h);        // (...and its floor into the sky -- see floorFadeW)
        if (depth == 1 && waterRefracted && !seenThroughWater)   // (what the water shows -- see seenThroughWater)
        {
            seenThroughWater = true;
            seenP = h.p;
            seenMoved = h.moved;
        }
        if (depth == 0)
        {
            primaryDist = h.t;
            heldPrimary = h.held;
            primaryMoved = h.moved;

            // -- the guides ---------------------------------------------------
            // Split into the two albedos the denoiser demodulates by. It is
            // reconstructing LIGHTING, so anything that is really surface
            // colour has to be handed over separately or it gets smoothed away
            // with the noise -- which on a voxel wood means the needles.
            gViewZ = dot(h.p - c.pos, c.w);
            gNormal = h.ns;
            if (h.mat.type == MAT_DIELECTRIC)
            {
                // Water reflects and refracts and has no albedo of its own.
                // Telling the denoiser it is a smooth mirror is what stops it
                // trying to average a reflection across the surface.
                gAlbedo = float3(0.0f);
                gSpecular = float3(1.0f);
                gRough = 0.0f;
                // Water has no albedo to divide out, and everything it returns
                // came off a delta specular lobe -- so the diffuse channel is
                // empty and its divisor never gets used. One, not zero, so a
                // demodulate pass that divides unconditionally stays finite.
                demodAlbedo = float3(1.0f);
                wDiff = 0.0f;
            }
            else
            {
                const float kt = h.mat.translucency;
                // The same split sampleOpaque makes: what is left of the
                // diffuse lobe after the part that passes through.
                gAlbedo = h.mat.albedo * (1.0f - kt);
                gSpecular = float3(schlick(h.mat.specular, saturate(dot(h.ns, -d))));
                gRough = h.mat.roughness;
                // The plain albedo -- see the note on gDemodAlbedo at the top.
                demodAlbedo = h.mat.albedo;
            }
        }

        // -- THE BULB ITSELF, WHICH IS THE ONE SURFACE THAT GIVES LIGHT -----
        //
        // ONE COMPARE AGAINST THE RESOLVED MATERIAL INDEX. h.mtl is what
        // groundShade returned, and for a colour a model brought with it that
        // is the palette entry itself -- so this is exact, and it separates the
        // glass from the flex touching the top of it, which a distance test
        // cannot.
        //
        // ONLY DOWN THE PRIMARY RAY. A bounce that lands on the bulb has
        // already had the bulb's light delivered to it by the estimator above,
        // so paying again here would count it twice -- as a room that gets
        // brighter with maxDepth. Deeper paths simply end on it, which is what
        // an opaque surface does to a path that has already been paid.
        //
        // INTO Lemit, beside the sky. DLSS-RR demodulates by albedo, and the
        // bulb has no albedo worth dividing out -- it is a light, and filing it
        // as diffuse radiance would have the denoiser try to average a 60 nit
        // surface across its neighbours.
        // ...AND THE FIREFLY, on the same branch and for the same reason: it
        // is a light rather than a surface, so it must not be demodulated by an
        // albedo it does not have. What is different is that nothing samples
        // it -- see V6Params::glowMtl.
        // -- THE HIT FLASH EMITS, so a wound reads under a canopy ---------
        //
        // AT THE PRIMARY HIT ONLY, and added rather than returned: unlike a
        // spark or a firefly this is a SURFACE that also glows -- the animal
        // goes on taking the sun, the sky and its own shadow, and the red is
        // laid over that. Returning here instead would flatten a dying animal
        // into a silhouette.
        // =====================================================================
        // EVERY EMITTER BELOW PAYS OUT ON A DELTA PATH TOO, NOT ONLY AT DEPTH 0.
        //
        // (user 2026-09-19: "in the water, sparks are black. fix this.")
        //
        // THEY WERE BLACK, NOT DIM, AND THIS WAS THE WHOLE OF IT. `depth == 0`
        // is the standard guard against double counting -- an emitter reached
        // by an ordinary bounce has already been paid for by the light sampler
        // at the vertex before it, so adding it again would count it twice.
        // What that guard forgets is the case where NO light sampler ran.
        //
        // WATER IS A DELTA SURFACE AND SAYS SO: the refraction branch sets
        // specularBounce and zeroes skyPdfPrev precisely because "no light
        // sampler drew this". So a spark under the surface -- or seen through
        // it from above -- is reached at depth 1 with nothing having sampled
        // it, the branch pays nothing, and the path terminates on a light
        // carrying zero radiance. Black, at the one moment the effect is
        // supposed to be at its most dramatic.
        //
        // THE SKY ALREADY HAD THIS RIGHT and is the model for the fix: its MIS
        // weight is 1 when specularBounce, which is the same statement in the
        // other direction. `emissiveHere` is that rule once, for all four.
        //
        // It is not only water. A spark seen in a reflection, or through any
        // future glass, was equally black and for the same reason.
        // =====================================================================
        const bool emissiveHere = (depth == 0) || specularBounce;
        if (h.hurt > 0.0f && emissiveHere)
        {
            const float3 he = kHurtRed * (kHurtNits * h.hurt);
            L += beta * he;
            Lemit += beta * he;
        }
        // THE CLIFFS' GLOWING MOSS (user 2026-11-12: "add moss to the cliffs ... with lights, like the cave"): a NEGATIVE
        // hurt is the ground's glow (TraceGround.slang's cliff moss) -- its own colour, seen; the lights by it are bulbs
        // (ForestApp::publishCliffMossLights)
        if (h.hurt < 0.0f && emissiveHere)
        {
            const float3 me = float3(1.0f, 0.59f, 0.16f) * (4.0f * -h.hurt);   // (the cave's golden glow berries -- was green)
            L += beta * me;
            Lemit += beta * me;
        }
        // THE OLD 40 km EDGE, A GLOWING BLUE LINE ON THE GROUND (user 2026-10-24: "put the blue lines in the actual world
        // and on the map" -> "just do the glowing ground line"): the minimap's blue square, where it is in the world --
        // light added over the surface, a soft core and a wider glow, the minimap's own blue
        // ...AND THE OLD 60 km EDGE BESIDE IT (user 2026-10-26: "create another blue line for 60km"): gClip11.w, the same
        // line round the 60 km map's square (0: none)
        if (gClip11.x > 0.0f && emissiveHere)
        {
            const float2 pw = h.p.xz + gClip10.xy;
            const float wl = gClip11.y;
            const float2 a = abs(pw);
            float d = 1e30f;
            [unroll] for (int e2 = 0; e2 < 2; ++e2)
            {
                const float half = e2 == 0 ? gClip11.x : gClip11.w;
                if (half <= 0.0f)
                    continue;
                if (a.y <= half + wl) d = min(d, abs(a.x - half));
                if (a.x <= half + wl) d = min(d, abs(a.y - half));
            }
            if (d < 4.0f * wl)
            {
                const float core = saturate(1.0f - d / wl), glow = saturate(1.0f - d / (4.0f * wl));
                const float3 edge = float3(0.24f, 0.63f, 1.0f) * (gClip11.z * (core * core + 0.25f * glow * glow));
                L += beta * edge;
                Lemit += beta * edge;
            }
        }
        if (!h.noEmit && h.mtl == gParams.glowMtl && gParams.glowMtl != kNoBulb)
        {
            if (emissiveHere)
            {
                L += beta * gParams.glowRadiance;
                Lemit += beta * gParams.glowRadiance;
            }
            break;
        }
        // ...AND THE SPARKS, on the same branch and for the third time the same
        // reason: a burning fleck is a light rather than a surface, so it must
        // not be demodulated by an albedo it does not have. See
        // V6Params::emitters -- the table is packed from 0, so this stops at
        // the first empty slot and a world with no sparks pays one compare.
        // THE VR SHOWCASE'S FRONT PANEL GLOWS AND STAYS GLASS: its LEDs added here, and the path goes on, so the black
        // glass still reflects (the page's clearcoat over its emissive map)
        if (emissiveHere && gClip20.w > 0.0f)
        {
            const float3 pe = panelGlow(h.p, h.mtl);
            L += beta * pe;
            Lemit += beta * pe;
        }
        // ...AND ITS SKY, seen or met by any bounce (no light sampling stands in for it -- see skyGlow)
        {
            const float3 se = skyGlow(h.p, h.mtl);
            L += beta * se;
            Lemit += beta * se;
        }
        bool emitHit = false;
        for (int em = 0; em < kEmitSlots; ++em)
        {
            if (gParams.emitters[em].w < 0.0f) break;
            // (w 1000 + the material: an emitter that LIGHTS BY EVERY BOUNCE -- one no light sampling stands in for, so
            //  a diffuse bounce that meets it is its only way to light anything; the vr showcase's ear rings, user
            //  2026-11-06: "they should be using the same ray traced light as everything else". The sparks keep the
            //  rule above: their bulbs light by sampling, and counting both would double them.)
            // (w 3000 + the material: a level's ANIMATED SCREEN -- screenGlow; it lights by every bounce too, so the street
            //  under a billboard takes its colours)
            const bool screen = gParams.emitters[em].w >= 3000.0f;
            const bool everyBounce = !screen && gParams.emitters[em].w >= 1000.0f;
            const float wBase = screen ? 3000.0f : (everyBounce ? 1000.0f : 0.0f);
            if (h.mtl != (uint)(gParams.emitters[em].w - wBase + 0.5f)) continue;
            // (a screen is the LEVEL's own geometry -- scenery, which noEmit keeps dark for every other emitter; it glows
            //  as the level's lamps do, by its material alone, never off a model's private colours)
            if (screen ? h.privateColour : h.noEmit) continue;
            if (screen)
            {
                const float3 sg = screenGlow(h.p, h.ng, gParams.waterTime) * gParams.emitters[em].xyz;
                L += beta * sg;
                Lemit += beta * sg;
                emitHit = true;
                break;
            }
            const float chase = ringChase(h.p, h.mtl);
            if (everyBounce && !(chase > 0.0f)) continue;   // (the ring's byte off the ring: an animal's own colour, unlit)
            if (emissiveHere || everyBounce)
            {
                const float3 er = gParams.emitters[em].xyz * chase;   // (the ear rings' chase)
                L += beta * er;
                Lemit += beta * er;
            }
            emitHit = true;
            break;
        }
        if (emitHit) break;
        if (!h.privateColour && h.mtl == gParams.bulbMtl && gParams.bulbMtl != kNoBulb)
        {
            if (emissiveHere)
            {
                L += beta * gParams.bulbRadiance;
                Lemit += beta * gParams.bulbRadiance;
            }
            break;
        }

        // -- water: a delta surface, so no light sampling here at all ---------
        if (h.mat.type == MAT_DIELECTRIC)
        {
            // -------------------------------------------------------------
            // THE GLINT, PORTED FROM v1 (its pixelGlisten on water).
            //
            // A sharp specular column toward the sun, broken into per-voxel
            // CELLS that twinkle out of phase. Not a broad highlight: one cell
            // is one 10 cm voxel, and only about half of them participate, so
            // the effect is a scatter of hard sparks rather than a sheet of
            // sheen. That discreteness is what makes it read as voxel water.
            //
            // AS EMISSION, because v2's water is BSDF-sampled and there is no
            // shaded `col` here to mix into the way v1 has. Adding it to L at
            // the vertex is the same light by another route.
            //
            // THE DUTY CYCLE IS v1'S SECOND ATTEMPT AND THE NOTE MATTERS. Its
            // window was smoothstep(0.82, 1.0), which lit a cell for 28% of
            // its cycle and left barely 5% of the water sparkling at any
            // instant -- the user reported it as the pattern "removing itself,
            // then changing again", which is just a very low duty cycle seen
            // as blinking. Widened to 0.30-0.85: lit 63% of the time, fading
            // in and out instead of snapping.
            // -------------------------------------------------------------
            {
                // OFF (user 2026-09-12: "turn off the shiny white reflections
                // on the water"). This is v1's pixelGlisten -- a scatter of
                // hard white sparks where the surface points at the sun, one
                // per voxel cell, about half the cells taking part.
                //
                // Kept rather than deleted, and kept whole: the duty window,
                // the per-cell phase and the cell size are all tuned numbers
                // that took measuring, and v1's first attempt at the window
                // read as blinking. `kGlintStrength` is the one thing to move
                // if it is ever wanted back; 0 folds the block away entirely.
                const float gk = (waterOn(kWFGlint) ? kGlintStrength : 0.0f) *
                                 saturate(smoothstep(-0.02f, 0.10f, gParams.sky.sunDir.y));
                if (gk > 0.01f)
                {
                    const float3 refl = reflect(d, h.ns);
                    // THE SMOOTH WATER'S GLINT (2026-10-11): no voxel cells -- the sun in a tight
                    // lobe off the waves' own normal, so the glitter runs along the real facets
#if V2_SMOOTH_WATER
                    const bool smoothGlint = gClip9.x > 0.5f;
#else
                    const bool smoothGlint = false;
#endif
                    // ...AND UNDER WAVEWORKS, GLITTER (user 2026-11-14, "do all 3"): a far tighter lobe, far brighter -- the
                    // sun's image broken into pin-points by the ripples' facets, a path of sparks toward the sun, not a sheen
#if V2_SMOOTH_WATER
                    const bool wwGlitter = gClip34.w > 0.5f;
#else
                    const bool wwGlitter = false;
#endif
                    const float column = pow(max(dot(refl, gParams.sky.sunDir), 0.0f), wwGlitter ? 2200.0f : smoothGlint ? 400.0f : 26.0f);
                    if (column > 1e-4f)
                    {
                        // ONE CELL IS ONE VOXEL UNTIL A VOXEL IS TOO SMALL TO
                        // SEE. Past that the cell grows with range so the
                        // sparkle stays a scatter of hard points instead of
                        // integrating away into a sheet -- see featureSizeM.
                        const float cellM = featureSizeM(h.t, kVoxelM);
                        const float2 cell = floor(float2(h.p.x, h.p.z) / cellM);
                        const float ph =
                            frac(sin(cell.x * 91.7f + cell.y * 47.3f) * 4321.7f) * 6.2831853f;
                        const float tw = sin(gParams.waterTime * 1.6f + ph) * 0.5f + 0.5f;
                        // ~half the cells take part -- scattered, not a sheet.
                        const float pick =
                            step(0.5f, frac(sin(cell.x * 12.9898f + cell.y * 78.233f) *
                                            43758.5453f));
                        const float spark = wwGlitter ? 14.0f : smoothGlint ? 2.5f : smoothstep(0.30f, 0.85f, tw) * pick;
                        L += beta * float3(1.35f, 1.25f, 1.0f) * (spark * column * gk * 0.85f);
                    }
                }
            }

            // -------------------------------------------------------------
            // THE CHURN TAKES ITS SHARE FIRST.
            //
            // Foam floats ON the water: it throws light straight back and hides
            // what is under it, in proportion. So it is paid out of beta BEFORE
            // the Fresnel split below -- taken after, it would be foam seen
            // through the surface rather than riding on it, and the reflection
            // would be laid over the top of it.
            //
            // SUN PLUS SKY, THE SAME FORM THE TRACED REFLECTION USES BELOW --
            // and the first version of this got it wrong in a way worth
            // recording. It lit the foam with skyDome(up) alone, which at noon
            // is the BLUEST light in the scene, so the band came out a faint
            // violet smear: measured against the same frame with the term off,
            // 0.77% of pixels touched at a maximum delta of 56/255. It was in
            // exactly the right place and did not read as foam at all.
            //
            // Whitecaps are white because they are lit by the SUN. So the band
            // is shaded as what it is -- a white Lambertian cap lying flat on
            // the water, normal straight up -- and it then sits in the same
            // light as the sand a metre away, which is the comparison the eye
            // actually makes. It reddens at dusk and greys in shade for free.
            //
            // ONE SHADOW RAY, and only where h.foam > 0: the band is about a
            // per cent of the frame, so this is a per-shore cost, not a
            // per-water-pixel one. passWater is TRUE -- foam floats ON the
            // lake, and the lake's own surface must not be allowed to shadow
            // it.
            //
            // waterOn(kWFFoam) is applied where h.foam is SET, not here, so
            // there is one gate rather than two that can disagree.
            // -------------------------------------------------------------
            if (h.foam > 0.0f)
            {
                const float3 up = float3(0.0f, 1.0f, 0.0f);
                // A Lambertian under a dome of radiance L scatters back albedo*L,
                // so the coefficient is 1 in principle; 0.8 pays for the trees
                // and the bank that take a bite out of the shore's sky.
                // THE SKY'S BRIGHTNESS, NOT ITS BLUE (2026-10-06, "I dont see any
                // foam at all"): in the shade of a bank the band was lit by the
                // blue dome alone and read as pale blue water, not foam
                const float3 skyUp = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, up);
                float3 lit = float3(dot(skyUp, float3(0.2126f, 0.7152f, 0.0722f))) * 0.9f;
                const float ndl = max(gParams.sky.sunDir.y, 0.0f);
                if (ndl > 0.0f && !isBlack(gParams.sky.sunRadiance) &&
                    !traceOccluded(offsetRay(h.p, up, gParams.sky.sunDir), gParams.sky.sunDir,
                                   INF, true))
                    lit += INV_PI * gParams.sky.sunRadiance * ndl * kSunSolidAngle;
                L += beta * h.foam * kFoamColour * lit;
                beta *= (1.0f - h.foam);
            }

            // IN OR OUT BY THE SURFACE, NOT BY THE WAVE ON IT (user 2026-10-14: "the water artifact is still there.
            // investigate further"): this asked the SHADING normal, and on a wave's back slope -- the face tilted away
            // from the eye, the smooth water's steep chop seen at a slant -- that normal faces away from the ray, so a
            // ray going INTO the lake was taken for one leaving it: inWater false, no medium, the sunlit bed seen
            // bare -- turquoise blots shaped like the back slopes. The geometric normal says which side the ray is on;
            // the wave's own normal, bent to face the ray, still bends it (wn below).
            // A DIVER'S RAY ONLY EVER LEAVES (user 2026-11-18, under the lake: a white band of sky with the shore's weeds in
            // silhouette between the surface's underside and the depths -- "underwater is still artifacting"): seen from
            // below at a grazing angle, a wave's facet on the underside can face back toward the eye, and the facet's
            // normal called the hit ENTERING -- refracted down, with the mirror traced up into the shore and sky. The
            // camera's own ray under the surface is in the water, so its surface hit is the way OUT: past the critical
            // angle that is total internal reflection, the water's own colour (selfR), as a real view from under a lake
            const bool entering = dot(d, h.ng) < 0.0f && !(depth == 0 && camUnder);
            // A STEP'S SIDE, FROM INSIDE, IS NOT A WAY OUT (user 2026-11-30, under water.bat's water: "the water is artifacting
            // at the surface and I can see through it" -- bands of sky and cloud across the underside): where one column's
            // water stands a voxel over the next, the higher one's side face is the only thing between its top 10 cm and the
            // air over the lower one. A diver's ray met it nearly head-on -- far inside the critical angle -- refracted out
            // level and drew the horizon in a strip along every step. Real water has no such wall: leaving through a near-
            // vertical water face is total internal reflection, the water's own colour, the ray turned back down
            const bool riserOut = !entering && abs(h.ng.y) < 0.5f;
            float3 wn = entering ? h.ns : -h.ns;
            {
                const float fc = dot(-d, wn);
                if (fc < 0.05f) wn = normalize(wn + (-d) * (0.05f - fc));
            }

            // -------------------------------------------------------------
            // DETERMINISTIC, THE WAY v1 DOES IT -- AND THIS IS WHY v1'S WATER
            // LOOKS SETTLED AND v2'S DID NOT.
            //
            // v1 is a raymarcher: at every water pixel it traces the
            // refraction, shades the bed, and blends the result against the
            // reflection by Fresnel. Every pixel gets BOTH, every frame, with
            // no noise in the split:
            //
            //     col = mix(refrC, reflC, clamp(fres * 0.45, 0.0, 1.0));
            //
            // v2 is a path tracer and was sampling ONE lobe --
            // `rng.nextFloat() < F` -- so at one sample a pixel was either a
            // mirror or a window, never the mix. The blend only existed as an
            // average over samples, and Ray Reconstruction had to invent the
            // rest of it. Every still I rendered looked fine because an
            // offline --out accumulates until it converges; in motion at 1 spp
            // it cannot.
            //
            // So the split is taken ANALYTICALLY: the reflection is added here
            // weighted by F, and the path continues through the refraction
            // weighted by (1 - F). No random choice, no variance, nothing for
            // the denoiser to guess at.
            //
            // THE REFLECTION IS THE SKY, NOT A TRACED BOUNCE. A second traced
            // path per water pixel is what the loop cannot do without a stack,
            // and the sky is what a lake mostly reflects. The cost is one
            // texture fetch against a whole extra path.
            // -------------------------------------------------------------
            {
                const float3 nF = wn;
                const float cosI = saturate(dot(-d, nF));
                float Fr;
                {
                    const float eta = entering ? (1.0f / h.mat.ior) : h.mat.ior;
                    const float s2t = eta * eta * (1.0f - cosI * cosI);
                    if (s2t >= 1.0f) { Fr = 1.0f; }
                    else
                    {
                        const float cT = sqrt(1.0f - s2t);
                        const float rs = (cosI - h.mat.ior * cT) / (cosI + h.mat.ior * cT);
                        const float rp = (h.mat.ior * cosI - cT) / (h.mat.ior * cosI + cT);
                        Fr = 0.5f * (rs * rs + rp * rp);
                    }
                    if (entering) Fr *= kWaterReflect;   // v1's 0.45 cap
                    if (riserOut) Fr = 1.0f;             // (a step's side from inside: all reflected -- see riserOut)
                }
                const float3 rdir = reflect(d, nF);
                // LIFTED TO THE HORIZON RATHER THAN DROPPED.
                //
                // A wave's STEP SIDE has a near-horizontal normal, so its
                // reflection points sideways or down. Skipping those -- which
                // is what `if (rdir.y > 0)` did -- left every step face with no
                // reflection at all and nothing but absorbed refraction behind
                // it, i.e. BLACK. It drew hard dark bands along the swell,
                // precisely on the faces that most need a highlight.
                //
                // A downward reflection off a lake really shows the far bank,
                // which there is no second path to trace here; horizon sky is
                // the closest thing that is free and is never black.
                // ...BUT THE HORIZON IS THE BRIGHTEST BAND OF THE SKY, and a
                // wave STEP FACE is horizontal, so lifting every downward
                // reflection to the horizon lit every step face with the
                // brightest thing available. The swell came out as bright
                // stripes and the water ended up brighter than the dry sand
                // beside it, which is backwards: a lake reflects at most 45%
                // here and absorbs on the way through.
                //
                // What a downward reflection really sees is the far bank and
                // more water -- dark. With no second path to trace, the
                // water's own in-scatter colour is the honest stand-in, and it
                // is the same constant the absorption below uses. Upward
                // reflections still get real sky.
                const float3 rs = normalize(float3(rdir.x, max(rdir.y, 0.02f), rdir.z));
                float3 skyR = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, rs);
                // the stars in the still water (the camera's own reflection only)
                if (depth == 0)
                {
                    const float nyR = saturate((0.02f - gParams.sky.sunDir.y) * 8.3333f);
                    skyR += starLight(rs, 2.0f * gParams.cam.halfH / float(max(gParams.dim.y, 1u)), gParams.skyTime,
                                      gParams.waterTime, nyR * nyR * (3.0f - 2.0f * nyR));
                }
                // -- THE GLARE ON THE WATER -- see kWFSunGlare ----------------
                //
                // (user 2026-09-18: "turn off the suns glare ... its mixed in
                // with the pixel glint on the water. I need you to seperate
                // it", then "the sun glare checkmark does nothing".)
                //
                // AND IT DID NOTHING, BECAUSE THE FIRST ATTEMPT GUESSED. That
                // one withheld the sun's DISC from a ray that reached the sky by
                // a specular bounce off water -- and water in this engine never
                // makes such a ray. The branch below REFRACTS deterministically
                // (`refract(d, nF, eta)`, with the mirror direction kept only
                // for total internal reflection), so a ray meeting a lake from
                // above goes DOWN into it and the sky-miss code never sees it.
                // The flag was unreachable; the A/B rendered byte-identical
                // images with it on and off, which is what proved it.
                //
                // THE WASH IS THIS LINE. The surface's reflected radiance is the
                // sky sampled in the MIRROR direction, weighted by Fresnel --
                // and skyDome excludes the sun's disc but not the blazing
                // circumsolar sky around it. Aimed near the sun and multiplied
                // by a grazing Fresnel, that aureole is the broad hazy sheen.
                // It is not a sparkle and it is not the disc: it is the bright
                // part of the sky, in a mirror.
                //
                // OFF means the reflection is held to the ambient dome's
                // brightness -- the sky straight up, which has no aureole in it
                // -- so the water still reflects a sky of the right colour and
                // simply stops carrying the hot spot. Scaled rather than
                // replaced, so the directional tint survives. One extra dome
                // sample, and only when the flag is off.
                if (!waterOn(kWFSunGlare))
                {
                    const float3 amb =
                        skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(0.0f, 1.0f, 0.0f));
                    const float lr = luminance(skyR), la = luminance(amb);
                    if (lr > la && lr > 1e-6f) skyR *= la / lr;
                }
                const float wSunR = saturate(0.25f + gParams.sky.sunDir.y * 2.0f);
                const float3 selfR = float3(0.018f, 0.070f, 0.092f) * wSunR;
                // FROM BELOW, ONLY EVER THE WATER (user 2026-11-20, under the lake again: "underwater theres a glitch in the
                // display" -- a white band of sky, the shore in black spikes across it, between the surface's underside and
                // the depths): a ray leaving the lake past the critical angle is turned back by total internal reflection,
                // so its mirror is the water's own colour. But a wave's facet tilts the mirror direction, and at a graze it
                // tipped UP -- rdir.y > 0 picked the sky (the white), and the path followed it up through the surface into
                // the shore (the spikes). From below the mirror is the water, always, and it goes down (see the TIR below)
                float3 reflR = entering ? lerp(selfR, skyR, saturate(rdir.y * 4.0f)) : selfR;

                // -------------------------------------------------------------
                // THE REFLECTION IS THE WORLD NOW, NOT JUST THE SKY -- AND THIS
                // IS WHY DISTANT WATER LOOKED DEAD.
                //
                // "The effects on the water go away at a distance." Nothing
                // gates on range: rendered at --no-dlss --spf 16 the glint and
                // the swell are still being computed out there. What changes
                // with distance is the ANGLE. Close to a lake you look down
                // into it, Fresnel is small, and most of what you see is the
                // refraction -- the lit bed, the caustics, the colour of the
                // water itself. Far away you see it at a graze, Fresnel goes to
                // one, and almost all of what you see is the reflection.
                //
                // And the reflection was the sky DOME alone, which over a lake
                // is a smooth gradient with nothing in it. So far water was a
                // flat sheet of one colour -- not because its effects had been
                // switched off, but because the one effect that survives a
                // grazing view had nothing to show.
                //
                // One traced ray fixes it: the treeline, the bank and the
                // shore come back into the water. Shaded cheaply -- a lambert
                // against the sun plus a sky term, the same form ProbeTrace
                // uses -- because this is a reflection in moving water and
                // nobody is going to read the detail in it.
                //
                // DEPTH 0 ONLY. It costs one trace and one shadow ray per
                // water pixel, and a reflection seen IN a reflection is not
                // worth a second round of that.
                // -------------------------------------------------------------
                // ...ONLY A MIRROR THAT LOOKS UP, AND ONLY WHAT STANDS ABOVE THE WATER (user 2026-11-28, water.bat with the
                // reflection on: "the reflection in the water is creating a white band thats reflecting off the water"): a
                // wave face tilted away sends the mirror DOWN -- traced, it went into the pond and met its own shallow sand
                // bed, shaded at full sun with no water in the way: a hazy white band across the lake where the waves tip
                // that far. A downward mirror keeps reflR (the water's own colour, above), and a hit under the surface
                // (the bed, or the next wave's underside) is not a reflection either.
                bool reflHitWorld = false;
                if (V2_REFL_TRACE != 0 && waterOn(kWFReflect) && depth == 0 && entering && rdir.y > 0.01f)
                {
                    gReflectTrace = true;   // (no smoke in the mirror -- MASK_CAMONLY)
                    // (V2_REFL_TRACE 2, the default since 2026-12-02 -- user: "the fps drops hard when near water": traced as a
                    //  BOUNCE is -- the ground mesh, no camera-grade terrain march, no surf grid, not the hand -- measured, the
                    //  camera-grade mirror ray was ~10 of the camera pass's 24.6 ms at Gorge Lake. 1: the old camera-grade ray)
                    const uint reflMask = V2_REFL_TRACE == 2 ? (0xFFu & ~MASK_SHADOW & ~MASK_HELD) : MASK_WORLD;
                    const Hit rh = traceRadiance(offsetRay(h.p, nF, rdir), rdir, reflMask, V2_REFL_TRACE != 2);
                    gReflectTrace = false;
                    if (rh.hit && rh.p.y > h.p.y + 0.05f)
                    {
                        reflHitWorld = true;
                        float3 lit = float3(0.0f);
                        const float ndl = max(dot(rh.ns, gParams.sky.sunDir), 0.0f);
                        if (ndl > 0.0f && !isBlack(gParams.sky.sunRadiance) &&
                            !traceOccluded(offsetRay(rh.p, rh.ng, gParams.sky.sunDir),
                                           gParams.sky.sunDir, INF, false))
                            lit += rh.mat.albedo * INV_PI * gParams.sky.sunRadiance * ndl *
                                   kSunSolidAngle;
                        // The sky it sits under, as a flat ambient. A hemisphere
                        // integral here would cost another trace for something
                        // this blurred.
                        lit += rh.mat.albedo *
                               skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp,
                                       float3(0.0f, 1.0f, 0.0f)) *
                               0.35f;
                        reflR = lit;
                    }
                }
                // (the camera's own water: its reflected ray, for the clouds' pass -- see gCloudRefl. Only what goes up at the
                //  sky; a ray that met the bank sees the bank)
                // (...ITS LENGTH THE SURFACE'S DISTANCE -- user 2026-11-28, a screenshot: "remove the pixelated reflection from
                //  the clouds": the clouds' pass marched from gCloudRay's point, the camera's FIRST SOLID hit -- under water that
                //  is the bed, so each bed voxel's depth printed into the reflection as blocks. It starts at the surface now)
                // (...ON THE [L] PANEL'S REFLECTION ROW -- user 2026-11-28: "put these cloud reflections on the reflection toggle":
                //  kWFReflect off, no clouds in the water either)
                if (V2_WATER_CLOUDS != 0 && waterOn(kWFReflect) && depth == 0 && entering && !reflHitWorld)
                {   // (...OFF THE SMOOTH SURFACE, not the glare's 10 cm facets -- gWaterSmoothN: the facets made the clouds a mosaic)
                    const float3 nS = (dot(gWaterSmoothN, gWaterSmoothN) > 0.5f && gWaterSmoothN.y > 0.0f) ? gWaterSmoothN : nF;
                    const float3 rS = reflect(d, nS);
                    const float FrS = Fr * saturate(schlick(0.02f, saturate(dot(-d, nS))) / max(schlick(0.02f, cosI), 1e-4f));
                    if (rS.y > 0.0f) cloudRefl = float4(rS * max(length(h.p - gParams.cam.pos), 0.01f), FrS);
                }
                L += beta * Fr * reflR;
                beta *= (1.0f - Fr);

                // WHERE THE PATH WENT UNDER, kept for the bed's sun path --
                // see Hit::waterTop. The quad's own y, not the frame's global.
                if (entering && h.waterTop != 0.0f) waterEntryY = h.waterTop;
                // ...AND THE VIEW'S OWN SEGMENT TAKES THE TINT FLOOR (see kWaterTintM)
                if (entering && depth == 0) viewWaterSeg = true;
                gViewWaterRay = entering && depth == 0 && !camUnder;   // (see TraceRadiance: it ends where the tint has it all)

                // Refract deterministically; total internal reflection keeps
                // the ray inside, which is the one case that must still bend.
                const float eta = entering ? (1.0f / h.mat.ior) : h.mat.ior;
                float3 wi = riserOut ? float3(0.0f, 0.0f, 0.0f) : refract(d, nF, eta);
                if (dot(wi, wi) < 1e-6f) {   // TIR: follow the mirror -- DOWN, from below (a wave's tilt tipped it up and out)
                    wi = rdir;
                    if (!entering && wi.y > -0.02f) wi = normalize(float3(wi.x, -max(abs(wi.y), 0.02f), wi.z));
                }
                else {
                    inWater = entering;
                    if (depth == 0 && entering) waterRefracted = true;   // (see seenThroughWater)
                }

                // ---------------------------------------------------------
                // A CREST IS NOT IN THE ACCELERATION STRUCTURE, SO THE RAY
                // LEAVING IT WOULD MEET THE WATER ALL OVER AGAIN.
                //
                // marchWaterVoxels finds crests standing ABOVE the meshed
                // surface, in air the ray has already crossed -- that is how
                // v1 gets a swell with no lid. But the meshed quad is still
                // down there at the waterline, so a ray refracting DOWN from a
                // crest hits it, takes a second dielectric interface, flips
                // inWater back, and loses most of its energy. It drew as dark
                // blocky patches all over the lake, and it is v4's "a ray
                // inside the water refracted at every voxel face" wearing
                // different clothes.
                //
                // There is ONE interface. Having entered at the crest, the ray
                // is in water from there down, so it is pushed past the quad
                // rather than being allowed to meet it.
                // ---------------------------------------------------------
                float3 ori = h.p;
                //
                // THIS SURFACE'S OWN LEVEL, NOT THE FRAME'S. See Hit::waterTop:
                // pushing to the camera band's waterline drove the ray metres
                // into (or clean through) any pond whose line differs, and drew
                // the lattice of black blobs in the debug video.
                const float stillY = (h.waterTop != 0.0f) ? h.waterTop : gParams.waterY;
                // ...3 cm UNDER IT, crest or trough (2026-10-14, the seaweed): the ground mesh's lid lies at about the still
                // line (its DEM, not the 10 cm columns), and a ray starting over it met the lid first -- everything under
                // the lid (the seaweed) went unreported
                if (entering && wi.y < -1e-4f && ori.y > stillY - 0.03f)
                    ori += wi * ((stillY - 0.03f - ori.y) / wi.y);

                o = offsetRay(ori, h.ng, wi);
                d = wi;
                specularBounce = true;
                gSharpUnderwater = true;   // (the view goes on into the water: the bed sharp)
                gGroundLite = false;
                skyPdfPrev = 0.0f;  // a delta surface: no light sampler drew this
                continue;
            }
        }

        // -- the neural radiance cache ---------------------------------------
        //
        // PLACED HERE because this is the first point where the vertex is fully
        // known -- position, shading normal, and the material's albedo and
        // roughness -- and still before any of the light gathered at it has been
        // added. Both halves need exactly that state.
        //
        // A training path REMEMBERS the vertex and keeps going: its job is to
        // find out what the cache should have said, which is the radiance the
        // rest of the path gathers from here. A querying path asks the network
        // and stops, which is the entire saving.
        // The primary vertex, captured once. Everything ReSTIR does at shading
        // time is measured from here.
        if (depth == 0 && !havePrimary) {
            primaryPos = h.p;
            primaryNormal = h.ns;
            havePrimary = true;
        }

        // The first indirect vertex: the candidate ReSTIR will resample. Taken
        // at depth 1 -- the point the camera ray's bounce landed on -- because
        // that is the vertex whose choice is responsible for the noise, and the
        // one a neighbouring pixel could plausibly have found too.
        if (depth == 1 && !giHaveVertex) {
            giHaveVertex = true;
            giPos = h.p;
            giNormal = h.ns;
            giBeta = beta;
            giLBefore = L;
        }

#ifdef V2_NRC
        if (gParams.nrcMode != 0 && depth >= gParams.nrcQueryDepth && !nrcHaveVertex)
        {
            nrcQ.pos = (h.p - gParams.nrcOrigin) * gParams.nrcInvExtent;
            nrcQ.dir = -d;
            nrcQ.normal = h.ns;
            nrcQ.albedo = h.mat.albedo;
            nrcQ.roughness = h.mat.roughness;
            // The voxel half. h.ng and not h.ns: the face is a property of the
            // geometry, and water's shading normal is a ripple that would send
            // neighbouring queries to different faces of the same flat surface.
            nrcQ.world = h.p;
            nrcQ.normal = h.ng;
            nrcQ.mtl = h.mtl;
            nrcQ.sun = keyDir(gParams.sky);

            if (nrcTraining)
            {
                nrcHaveVertex = true;
                nrcBeta = beta;
                nrcLBefore = L;
            }
            else if (gParams.nrcMode == 2)
            {
                // Evaluated ONCE. The split channels have to be fed as well or
                // the demodulated route loses this energy entirely, but that is
                // the same radiance divided two ways -- not a second query.
                const float3 c = beta * nrcEval(gNrcWeights, nrcQ);
                L += c;
                Ldiff += c * wDiff;
                Lspec += c * (1.0f - wDiff);
                break;
            }
        }
#endif

#if V2_SHARC_QUERY
        // -- the hash cache ---------------------------------------------------
        //
        // Same placement and the same argument as the probe query below: what
        // comes back is the radiance LEAVING this point, everything included,
        // so the path is finished and this vertex's own next event estimation
        // must not also run.
        //
        // Radiance, not irradiance -- so unlike the probe lookup there is no
        // albedo and no 1/pi here. The update pass stored what left the surface,
        // not what arrived at it.
        //
        // THE SEGMENT LENGTH TEST IS NOT OPTIONAL. A cache entry covers a whole
        // voxel of the hash grid, so a path segment shorter than that voxel
        // lands several neighbouring shading points in one cell and hands them
        // all the same answer. That is the blocky look SHaRC is blamed for, and
        // it is avoidable by simply carrying on tracing until the segment is
        // long enough to be filed honestly.
#if V2_SHARC_VOXEL_KEY
        // BOTH GATES, AND KEEPING THE SECOND ONE WAS A MEASUREMENT RATHER THAN
        // A GUESS. The first is the obvious one: an entry names a face of a
        // block, so the segment has to clear the block. The expectation was
        // that it replaced the old distance-dependent test outright, since that
        // test existed to keep a segment longer than a hash cell and there are
        // no hash cells any more.
        //
        // Dropping it made the picture WORSE -- against a 4000-frame reference,
        // RMSE 0.00727 with the one-voxel test alone against 0.00633 with both,
        // and nearly half again the energy bias. The old test turns out not to
        // be about cell size at all. It is a CONFIDENCE gate: it scales with
        // distance from the camera, and distance from the camera is exactly how
        // few update samples a face has had. An exact key removes the
        // uncertainty about WHERE a sample was filed; it does nothing about how
        // many samples are in there. So the two gates answer different
        // questions and the cache wants both.
        const bool sharcFilable = voxelSegmentLongEnough(h.t) && sharcSegmentLongEnough(h.p, h.t);
#else
        const bool sharcFilable = sharcSegmentLongEnough(h.p, h.t);
#endif
        if ((V2_TRACE_GI < 0 || V2_TRACE_GI == 2) && gParams.giMode == 2 && depth >= gParams.giDepth && sharcFilable)
        {
            SharcHitData hd;
            hd.positionWorld = h.p;
            hd.normalWorld = h.ng;

            float3 cached;
#if V2_SHARC_VOXEL_KEY
            if (sharcVoxelGetCachedRadiance(sharcParams(), hd, cached, false))
#else
            if (SharcGetCachedRadiance(sharcParams(), hd, cached, false))
#endif
            {
                const float3 cs = beta * cached * gParams.giStrength;
                L += cs;
                Ldiff += cs * wDiff;
                Lspec += cs * (1.0f - wDiff);
                break;
            }
        }
#endif

        // -- the irradiance cache ---------------------------------------------
        //
        // PLACED HERE, ABOVE THIS VERTEX'S NEXT EVENT ESTIMATION, and the
        // placement IS the correctness argument.
        //
        // A probe holds the TOTAL irradiance arriving at a point: the sun it
        // can see, the sky it can see, and every bounce that ever reached it.
        // So the cache does not supplement this vertex's direct lighting, it
        // REPLACES it -- query it and the path is finished, because everything
        // the path would have gone on to gather is already inside the number.
        //
        // Run the sun and sky NEE below as well and the direct light is counted
        // twice: once sharply from the shadow ray and once smeared across a
        // six-metre probe grid. That does not look like an error, it looks like
        // a wood that gets brighter the more of it is cached -- which is the
        // hardest kind of bug to attribute, so the structure rules it out
        // instead. This sits above the NEE block and ends in a break, exactly
        // where the neural cache sits and for exactly the same reason.
        //
        // Dielectrics never reach here: that branch continues above.
        if ((V2_TRACE_GI < 0 || V2_TRACE_GI == 1) && gParams.giMode == 1 && depth >= gParams.giDepth)
        {
            const float3 E = ddgiSampleIrradiance(h.p, h.ns, -d, gDdgiConsts,
                                                  gDdgiIrradiance, gDdgiDistance,
                                                  gDdgiProbeData, gDdgiSampler);
            // Lambert: a diffuse surface under an irradiance E leaves with
            // albedo/pi * E. The specular lobe goes with the rest of the path.
            // A probe grid holds no directional detail to give a mirror, and
            // pretending it does is what makes cached reflections read as fog.
            const float3 c = beta * h.mat.albedo * INV_PI * E * gParams.giStrength;
            L += c;
            Ldiff += c * wDiff;
            Lspec += c * (1.0f - wDiff);
            break;
        }

#ifdef V2_NRCSDK
        // -- HAND THE VERTEX TO THE CACHE ------------------------------
        //
        // Placed after the sky, the water and the probe early-outs, so what
        // reaches here is an opaque surface the path is actually going to
        // shade -- which is the only kind of vertex the cache has any use
        // for.
        //
        // beta AND L GO IN BY REFERENCE, and that is the whole mechanism
        // rather than a calling convention. When the library decides this
        // path has gone far enough it writes a query record here, folds the
        // predicted tail into L, and returns Terminate -- so the path stops
        // and the cache supplies the rest. v2's own numbers are what it
        // reads and what it rewrites.
        {
            const NrcSurfaceAttributes nrcSa = nrcSdkSurface(h, d);
            const NrcProgressState nrcPs =
                NrcUpdateOnHit(nrcSdkCtx, nrcSdkPath, nrcSa, h.t, uint(depth), beta, L);
            if (nrcPs == NrcProgressState::TerminateImmediately)
                break;
            // TerminateAfterDirectLighting is the other stopping answer: the
            // vertex is cached, but the direct light at it is not, so it has
            // to be paid before leaving. The flag is carried down to the end
            // of the iteration rather than acted on here.
            nrcSdkStopAfterDirect = (nrcPs == NrcProgressState::TerminateAfterDirectLighting);
        }
#endif

        const Frame fr = Frame.make(h.ns);
        const float3 wo = fr.toLocal(-d);
        if (wo.z > 0.0f)
        {
            // At the primary vertex the two lobes are wanted apart, and this is
            // the one place the BSDF can still tell them apart for free -- it is
            // being evaluated anyway. Deeper down the split is inherited from
            // wDiff, so the cheaper composited form is used.
            // ONE SET OF LIGHT SAMPLES FOR EVERY DEPTH (2026-11-23, the slimming -- see "ONE CALL SITE"): the
            // primary vertex's split calls and the bounces' composite ones were two pasted copies of the sun's, the
            // sky's and the lamps' sampling, each with its own shadow rays. Now the split ones serve both: a bounce
            // takes the unjittered blue noise its composite wrapper gave it (BlueNoise.make(0,0,0)), and its sum
            // is weighed by wDiff as before
            {
                const BlueNoise bnV = depth == 0 ? bn : BlueNoise.make(uint2(0u, 0u), 0u, 0u);
                float3 neeD, neeS, skyD = float3(0.0f), skyS = float3(0.0f);
                // (V2_SKY_NEE_DEPTH, gClip6.x: deeper than that, the dome is left to the
                // bounces that escape to it -- the 2026-10-10 Kebler gate's measuring knob)
                // The dome, sampled as its own light. Summed into the sun's
                // channels rather than kept apart: they are the same two lobes
                // of the same surface, and everything downstream -- the
                // demodulated split, ReSTIR, the denoiser guides -- asks about
                // the lobe, not about which light it came from.
                // (the sun's and the sky's samples in one loop, one shadow ray between them -- sampleSunSkySplit)
                sampleSunSkySplit(h, fr, wo, rng, bnV, depth, inWater, depth == 0 || float(depth) <= gClip6.x,
                                  neeD, neeS, skyD, skyS);
                neeD += skyD;
                neeS += skyS;
                // ...and the bulb, into the same two channels and for the same
                // reason: downstream asks which LOBE a photon left by, never
                // which lamp it came from.
                float3 bulbD, bulbS;
                sampleBulbSplit(h, fr, wo, rng, inWater, bulbD, bulbS);
                neeD += bulbD;
                neeS += bulbS;
                if (depth == 0)
                {   // At the primary vertex the two lobes are kept apart
                    L += beta * (neeD + neeS);
                    Ldiff += beta * neeD;
                    Lspec += beta * neeS;
                }
                else
                {   // ...deeper, the split is inherited from wDiff
                    const float3 c = beta * (neeD + neeS);
                    L += c;
                    Ldiff += c * wDiff;
                    Lspec += c * (1.0f - wDiff);
                }
            }
        }

#ifdef V2_NRCSDK
        // The cache took this vertex and only wanted its direct light. That
        // has now been added, so the path ends here rather than sampling a
        // direction it would never trace.
        if (nrcSdkStopAfterDirect)
            break;
#endif

        // THE TWO DRAWS ARE SEQUENCED BY HAND, not left as two arguments to one
        // call. Argument evaluation order is unspecified, and these two are not
        // interchangeable: the first picks the lobe and the second the direction
        // within it, so a compiler free to swap them would silently produce a
        // different image on a different driver.
        BsdfSample bs;
        if (depth == 0)
        {
            const float uLobe = rng.nextFloat();
            const float2 uDir = bn.next2D(kBnDimBsdf, rng);
            bs = sampleOpaqueU(h.mat, wo, uLobe, uDir);
        }
        else
        {
            bs = sampleOpaque(h.mat, wo, rng);
        }
        if (bs.pdf <= 0.0f || isBlack(bs.f))
            break;

#ifdef V2_NRCSDK
        // The pdf the cache reasons about when it decides how much this
        // vertex is worth training on. Set AFTER the sample is known good --
        // a rejected sample never became a path segment.
        NrcSetBrdfPdf(nrcSdkPath, bs.pdf);
#endif

        // WHICH LOBE LET THIS PATH THROUGH, as a fraction rather than a choice.
        // Weighted by luminance because the split has to be one scalar for a
        // three-channel radiance, and luminance is what the eye -- and every
        // denoiser downstream -- weights by.
        if (depth == 0)
        {
            float3 fD, fS;
            float dummyPdf;
            evalOpaqueSplit(h.mat, wo, bs.wi, fD, fS, dummyPdf);
            const float lD = luminance(fD), lS = luminance(fS);
            wDiff = (lD + lS > 1e-9f) ? (lD / (lD + lS)) : 1.0f;
        }

        const float3 contrib = bs.f * (abs(bs.wi.z) / bs.pdf);
        if (!allFinite(contrib))
            break;
        beta *= contrib;
        bsdfPdf = bs.pdf;
        specularBounce = bs.specular;
        if (!bs.specular) viewChain = false;
        gSharpUnderwater = bs.specular;   // (a diffuse bounce walks a lake coarse -- see TraceRadiance)
        gGroundLite = !bs.specular;   // (...and takes the ground's plain colour: TraceGround's groundHit)
        gViewWaterRay = false;

        const float3 wi = fr.toWorld(bs.wi);
        o = offsetRayHit(h, wi);   // (far ground lifted off its stair -- TraceSurface.slang)
        d = wi;

        // What the dome sampler would have thought of this direction, recorded
        // here because this is the one place both the shading normal and the
        // chosen direction are in hand. A specular lobe gets zero: a delta
        // direction is not one any light sampler could have drawn, so the
        // escape branch must pay it in full.
        skyPdfPrev =   // (only where this vertex DID sample the sky -- V2_SKY_NEE_DEPTH, gClip6.x)
            (!bs.specular && float(depth) <= gClip6.x && (gParams.skyRays > 0 || depth <= kCavePortalDepth))
                ? skyDomePdf(h.p, h.ng, h.ns, wi) : 0.0f;   // (0 with the dome's sampling off, but in a cave's air -- its mouth)

        // -- A FAR PIXEL STOPS AFTER ONE BOUNCE (2026-09-27) ----------------
        //
        // (user: "the performance dropped. can you investigate that".)
        //
        // MEASURED: the far ring turned pixels that were sky -- one lookup --
        // into terrain and forest traced with the full path, and from a summit
        // that took the GPU from 9.7 to 16.6 ms. What a far pixel gets out of
        // the second bounce onward is a few per cent of fill in shadows 300 m
        // off, under haze, at a pixel covering a dozen voxels -- and roulette
        // had already ended most of those paths anyway. The sun, the sky and
        // one bounce of indirect stay; the tail is cut.
        if (depth >= 1 && primaryDist > kFarPathM)
            break;

        // (A DISTANCE ROULETTE on the far pixels' one bounce -- taken with a chance falling to 1/4 by 1.5 km, weighed up --
        //  was tried 2026-11-12 night and MEASURED NO GAIN, interleaved A/B x2: 16.6 / 17.1 ms with, 16.7 / 16.1 without.
        //  A ray dropped from a warp does not shorten the warp. Taken out.)

        // -- UNDER A LAKE THE PATH ENDS AT THE BED (2026-10-11, the smooth water's perf pass,
        //    user: "can you optimize the smooth wave water. runs terrible") ---------------------
        // Measured over Emerald Bay from 200 m: ~36 fps against ~55 over land. With the water
        // clear, every water pixel walked the columns twice more -- the refracted ray down to the
        // bed, then the bed's own bounce, under water again -- for light that has crossed metres of
        // water twice and lands on more bed: a few per cent. The bed keeps its sun, its sky, its
        // caustics and the water's in-scatter; the bounce after it is cut.
        if (inWater && depth >= 1 && h.hit && h.mat.type == MAT_OPAQUE)
            break;

        // Russian roulette on throughput, from the SECOND bounce. Starting it
        // late is the textbook advice and it is wrong here: a conifer canopy is
        // dark -- foliage albedo about 0.19 -- so a ray that enters one carries
        // almost nothing, and a late rrStart guarantees it several full bounces
        // of tree geometry first. It is unbiased either way; what changes is
        // variance per unit time, and early roulette wins that comfortably.
        if (depth >= gParams.rrStart)
        {
            // ...AND HARDER (2026-11-12 night, the same pass: --depth 2 traced in 12.8 ms, --depth 3 in 15.8 -- the second
            // bounce on was 3 ms for the last few per cent of fill): the chance is kRrScale of the throughput, the
            // survivor weighed up by the same -- unbiased as ever, about half the deep rays
            const float kRrScale = gClip30.w > 0.5f ? 1.0f : 0.55f;   // (gClip30.w 1: V2_NO_RR_SCALE, a measuring switch)
            const float q = min(0.95f, maxComp(beta)) * kRrScale;
            if (rng.nextFloat() > q)
                break;
            beta /= q;
        }
        if (maxComp(beta) <= 0.0f)
            break;
    }

#ifdef V2_NRCSDK
    // -- CLOSE THE PATH OUT TO THE CACHE ---------------------------------
    //
    // Written once per path, however the loop above ended -- escaped, cached,
    // rouletted or run out of bounces. This is what turns everything the path
    // accumulated into the training record the library fits against, so a path
    // that returns without it is one the cache never learns from.
    NrcWriteFinalPathInfo(nrcSdkCtx, nrcSdkPath, beta, L);
#endif

    if (!allFinite(L))
        L = float3(0.0f);
    if (primaryDist > 0.0f)
    {
        float T;
        float3 inscatter;
        fogTerms((float2(pix) + 0.5f) / float2(gParams.dim), primaryDir, primaryDist, T,
                 inscatter);
        // ...AND THE LAMPS AND THE EMBERS, WHICH DO NOT GO THROUGH THE FOG.
        // pointLightGlow is its own medium and its own integral precisely so
        // that it still works where fogTerms returns nothing -- indoors, and
        // in air too clear to march. Added to the in-scatter because that is
        // exactly what it is: light that never touched the surface.
        inscatter += pointLightGlow(gParams.cam.pos, primaryDir, primaryDist);
        L = L * T + inscatter;
        // The haze dims what the surface sent and adds light of its own. The
        // dimming is a property of the path, so it scales both lobes; the added
        // light never touched the surface, so it is emission.
        Ldiff *= T;
        Lspec *= T;
        Lemit = Lemit * T + inscatter;
        starVis *= T;
        // CLOUDS IN FRONT OF THE GROUND (the Cumulus port, 2026-11-17): the deck was only ever drawn on rays that hit
        // nothing -- from a plane over it, or at a peak inside it, the clouds were simply not there. The march runs to
        // the surface and the cloud goes over it as the fog does: the surface dimmed by what the cloud hides, the
        // cloud's own light added as emission. (Free where the camera and the hit are both under the deck.)
    }
    // (THE CLOUDS go over this in their own pass -- CumulusComposite.cs.slang -- marched to here: the sky's 1e5 is the
    //  sky, anything nearer the surface they stand in front of)
    gCloudRefl[pix] = (gParams.clouds != 0 && gCloudDeck.y > 0.5f && primaryDist > 0.0f) ? cloudRefl : float4(0.0f, 0.0f, 0.0f, -1.0f);
    gCloudRay[pix] = (gParams.clouds != 0 && gCloudDeck.y > 0.5f && primaryDist > 0.0f)
                         ? float4(primaryDir, primaryDist >= 99999.0f ? 1e30f : primaryDist)
                         : float4(0.0f, 0.0f, 0.0f, -1.0f);
    gStarVis[pix] = allFinite(float3(starVis)) ? saturate(starVis) : 0.0f;

    if (!allFinite(Ldiff)) Ldiff = float3(0.0f);
    if (!allFinite(Lspec)) Lspec = float3(0.0f);
    if (!allFinite(Lemit)) Lemit = float3(0.0f);

    // -----------------------------------------------------------------------
    // The guides.
    //
    // THE MOTION VECTOR IS EXACT, and it is exact for a reason that is specific
    // to this world: nothing in it moves. Only the camera does. So where a
    // surface was on screen last frame is not something anyone has to store or
    // interpolate -- it is this frame's hit point projected through last
    // frame's camera, and that is a closed-form answer with no reprojection
    // error in it at all. A rasteriser has to carry a previous transform per
    // object to get the same thing approximately.
    //
    // BOTH ENDS ARE UNJITTERED, AND GETTING THAT WRONG IS WHAT GHOSTED.
    //
    // The previous end is unjittered for free: prevCam is a camera basis and
    // carries no sub-pixel offset, so projecting through it lands where a
    // jitter-free renderer would have drawn the surface. The current end is
    // NOT the pixel centre. This tracer builds the camera ray through
    // pix + 0.5 + jitter, so the surface's unjittered screen position IS
    // pix + 0.5 + jitter -- the jitter is already baked into which surface the
    // pixel found, and subtracting a bare centre leaves it in the vector.
    //
    // THE TEST THAT SETTLES IT: stand still. With the camera not moving,
    // prevCam == cam, so prevPix comes back as pix + 0.5 + jitter and the
    // motion vector must be exactly zero. Against a bare centre it came back
    // as the frame's jitter instead -- up to half a pixel of whole-screen
    // wobble, re-rolled from the Halton sequence every frame, handed to a
    // reconstruction that was standing perfectly still.
    //
    // WHY THE CANOPY WORE IT AND THE GROUND DID NOT. Half a pixel of history
    // offset costs nothing where the neighbouring pixel looks the same -- bark,
    // moss, a fogged ridge. A pine needle is one voxel wide against the sky, so
    // half a pixel is a FULL-CONTRAST error, and Ray Reconstruction cannot tell
    // a misregistered needle from a moving one: it blends, and the blend is the
    // trail. Worse, the error IS the jitter, which is the very quantity DLSS
    // uses to place the incoming sample -- so the sub-pixel accumulation that
    // makes reconstruction work was being fed offsets it had already been told.
    //
    // DLSS is told the vectors are jitter-free (the MVJittered flag is not set,
    // and Streamline is given motionVectorsJittered = eFalse); this is what
    // makes that claim true. The jitter still reaches DLSS on its own, with the
    // sign flip that converts this tracer's convention to a rasteriser's -- see
    // in.jitterX in tracer.h.
    // -----------------------------------------------------------------------
    // -- hand the cache what this path actually found ------------------------
    //
    // THE TARGET IS THE RADIANCE PER UNIT THROUGHPUT AT THAT VERTEX, which is
    // what the cache is defined to return. L - nrcLBefore is everything gathered
    // after the vertex, and it arrived multiplied by the throughput the path
    // carried into it, so dividing that back out is what makes the answer a
    // property of the VERTEX rather than of the path that happened to reach it.
    //
    // Clamped on the way in. One path through a specular caustic can carry a
    // value orders of magnitude above the batch, and in fp16 training that is
    // not an outlier, it is an inf that poisons the network permanently.
    // -- ReSTIR GI ------------------------------------------------------------
    //
    // THE CANDIDATE IS WHAT THIS PATH FOUND, expressed as a property of the
    // POINT rather than of the path: L - giLBefore is everything gathered after
    // the vertex, and it arrived scaled by the throughput the path carried into
    // it, so dividing that out gives the radiance leaving that point. Which is
    // the only form another pixel could use.
    if (V2_TRACE_RESTIR != 0 && gParams.restirMode != 0)
    {
        Reservoir cand = restirEmpty();
        if (giHaveVertex)
        {
            const float3 Ls = clamp((L - giLBefore) / max(giBeta, float3(1e-3f)),
                                    float3(0.0f), float3(64.0f));
            // The candidate's weight is its target over the pdf it was drawn
            // with. It was drawn by BSDF sampling and giBeta already carries
            // f*cos/pdf, so the balance has been paid; offering it at its own
            // target value is the unweighted-RIS form for a single candidate.
            const float pHat = luminance(Ls);
            cand.xs = giPos;
            cand.ns = giNormal;
            cand.Ls = Ls;
            cand.wSum = pHat;
            cand.W = 0.0f;
            cand.M = 1u;
        }
        gRestirCandidate[pixIndex] = cand;
        gPrimaryPos[pix] = float4(primaryPos, havePrimary ? 1.0f : 0.0f);

        // -- and shade from LAST frame's resampled reservoir ------------------
        //
        // ONLY THE DIFFUSE HALF. Specular indirect is not reusable between
        // pixels -- a mirror lobe from half a metre away is looking somewhere
        // else entirely -- so the split the tracer already computed is used to
        // route only the diffuse part through resampling and leave the rest as
        // it was traced. wDiff is that split; see the note where it is set.
        if (gParams.restirMode == 2 && havePrimary && giHaveVertex)
        {
            const Reservoir fr = gRestirFinal[pixIndex];
            const float3 toS = fr.xs - primaryPos;
            const float d2 = dot(toS, toS);
            const float3 wi = (d2 > 1e-8f) ? toS * rsqrt(d2) : primaryNormal;
            const bool usable = fr.M > 0u && fr.W > 0.0f && d2 > 1e-8f &&
                                dot(primaryNormal, wi) > 0.0f;

            // ONLY SWAP WHEN THERE IS SOMETHING TO SWAP IN.
            //
            // This is the bug that made the first version of this pass produce
            // a black wood. The subtraction was unconditional and the addition
            // was not, so every pixel whose reservoir was empty -- which is most
            // of them for the first few frames, and any pixel whose reprojection
            // and every spatial tap were rejected -- lost its indirect light
            // entirely and got nothing back. A pixel with no usable reservoir
            // must keep exactly what the path tracer gave it.
            if (usable)
            {
                // MATCHED TO THE FORM THE TRACER ALREADY PRODUCES, so that a
                // reservoir holding this pixel's own single candidate reproduces
                // the traced tail exactly and the estimator provably reduces to
                // the path tracer when there is no reuse.
                //
                // The tail is beta_v * Ls, and for a cosine-sampled diffuse
                // bounce beta_v is just the albedo -- the cosine and the 1/pi
                // cancel against the pdf. So the reused form is the same
                // product with the resampling weight carrying the aggregation.
                const float3 resampled =
                    clamp(gAlbedo * fr.Ls * fr.W, float3(0.0f), float3(32.0f));
                const float3 tail = L - giLBefore;
                L = L - tail * wDiff + resampled;
                Ldiff = Ldiff - tail * wDiff + resampled;
            }
        }
    }

#ifdef V2_NRC
    if (nrcHaveVertex)
    {
        NrcSample smp;
        smp.pos = nrcQ.pos;
        smp.dir = nrcQ.dir;
        smp.normal = nrcQ.normal;
        smp.albedo = nrcQ.albedo;
        smp.roughness = nrcQ.roughness;
        smp.world = nrcQ.world;
        smp.mtl = nrcQ.mtl;
        smp.target = clamp((L - nrcLBefore) / max(nrcBeta, float3(1e-3f)),
                           float3(0.0f), float3(64.0f));
        smp.valid = 1u;
        // Slots collide -- there are more pixels than slots -- and that is
        // harmless: a collision means one stochastic sample replaces another,
        // and both were equally valid. NrcTrain clears each slot as it consumes
        // it, so nothing here is ever trained on twice.
        gNrcSamples[uint(pixIndex) % kNrcSlots] = smp;
    }
#endif

    if (gParams.writeGuides != 0)
    {
        // An escaped ray has no surface, so the sky is given a point far down
        // its own direction. It reprojects correctly under rotation, which is
        // the only motion the sky has.
        const float3 worldP = (primaryDist > 0.0f && primaryDist < 1e4f)
                                  ? (c.pos + primaryDir * primaryDist)
                                  : (c.pos + primaryDir * 1e4f);

        // THE JITTER BELONGS IN curPix, and leaving it out was the ghost. The
        // ray for this pixel was built through pix + 0.5 + jitter, so that --
        // not the pixel centre -- is where this surface sits in the camera's
        // own unjittered screen space. projectToPixel is the exact inverse of
        // that construction, so putting the jitter back makes both ends of the
        // subtraction the same kind of quantity.
        const float2 curPix =
            float2(float(pix.x) + 0.5f, float(pix.y) + 0.5f) + gParams.jitter;
        float2 prevPix;
        // WHERE THIS SURFACE WAS, not where this point was. For the wood the
        // two are the same and primaryMoved is zero. For a butterfly they are
        // not: it flew, and reprojecting the point it is at NOW through the
        // last camera claims it was always there -- which hands Ray
        // Reconstruction a still animal on a moving one, and it believes it.
        const bool ok =
            projectToPixel(gParams.prevCam, worldP - primaryMoved, gParams.dim, prevPix);
        // ZERO ONLY WHEN THERE IS NOTHING BETTER, and for the held item that is
        // no longer the usual case. This used to read `heldPrimary ? 0`, which
        // was right about the problem and only half right as an answer: a
        // camera-locked surface really does land on the same pixel when the
        // eye moves, so zero beat reprojecting it as though it were a tree --
        // but the tool also bobs on the stride, swings, and pulls through a
        // bow's draw, and zero says none of that happened. A walking axe
        // ghosted for exactly that reason.
        //
        // primaryMoved now carries the tool's own pose change (see where it is
        // set), so the general formula is correct for it too and there is
        // nothing left to special-case here. The fallback survives for the
        // frames that have no previous pose to measure against -- a tool just
        // drawn, or one that was hidden -- which is where zero is still the
        // honest answer.
        const bool noHistory = heldPrimary && gParams.heldPrevValid == 0;
        gGuideMotion[pix] = (noHistory || !ok) ? float2(0.0f, 0.0f) : (prevPix - curPix);
        // ...UNDER CLEAR WATER, THE MOTION OF WHAT IS SEEN THROUGH IT (see seenThroughWater): the point's own move across
        // the screen, both ends projected (its unjittered place now -> where it was), so the bed and its life carry
        // their parallax and the fish / crabs their swim
        if (seenThroughWater)
        {
            float2 sNow, sPrev;
            if (projectToPixel(c, seenP, gParams.dim, sNow) && projectToPixel(gParams.prevCam, seenP - seenMoved, gParams.dim, sPrev))
                gGuideMotion[pix] = sPrev - sNow;
        }

        gGuideAlbedo[pix] = float4(gAlbedo, 0.0f);
        gGuideSpecular[pix] = float4(gSpecular, 0.0f);
        // Already unit: it is either a face normal (a unit axis, see above), a
        // normalised water ripple, or the negated primary direction. And the
        // texture is half precision, which cannot hold the last-bit difference
        // a re-normalise would make even if there were one.
        gGuideNormRough[pix] = float4(gNormal, gRough);
        gGuideDepth[pix] = (gViewZ > 0.0f)
                               ? ndcDepth(gViewZ, gParams.depthNear, gParams.depthFar)
                               : 1.0f;
    }

    // -----------------------------------------------------------------------
    // PHASE B, the half of it that belongs here: the SPLIT.
    //
    // Written still modulated -- albedo and Fresnel are left in. Dividing them
    // out is Demodulate.cs.slang's job, and keeping the two steps apart is what
    // makes the pass reusable: the same three channels feed a demodulating
    // denoiser and, summed, reproduce gColor exactly.
    //
    // THAT IDENTITY IS THE TEST. Ldiff + Lspec + Lemit == L, to floating point,
    // on every pixel -- run v2 with --check-demod and it is asserted on the
    // host against the composited buffer.
    // -----------------------------------------------------------------------
    if (V2_TRACE_DEMOD != 0 && gParams.demodulate != 0)
    {
        gDiffRadiance[pix] = float4(Ldiff, 1.0f);
        gSpecRadiance[pix] = float4(Lspec, 1.0f);
        gEmission[pix] = float4(Lemit, 1.0f);
        gDemodAlbedo[pix] = float4(demodAlbedo, 1.0f);
    }

    // -- accumulate ----------------------------------------------------------
    //
    // NOT ALWAYS. Under Ray Reconstruction at one sample a frame there is no
    // film at all: the reconstruction carries the history, the host throws the
    // accumulator away every frame, and `frame` is therefore always zero. The
    // sum of one sample is that sample. Reading and writing a full-resolution
    // RGBA32F surface to work that out is tens of megabytes a frame of pure
    // ceremony, so the host says when the film is real and it is skipped when
    // it is not.
    if (gParams.keepFilm == 0)
    {
        gColor[pix] = float4(L, 1.0f);
        return;
    }

    // frame 0 overwrites rather than adds, which is how an invalidation clears
    // the film without a separate clear dispatch.
    float4 acc = float4(L, 1.0f);
    if (gParams.frame > 0u)
    {
        const float4 p0 = gAccum[pix];
        acc = float4(p0.xyz + acc.xyz, p0.w + 1.0f);
    }

    // Roll the window forward once it is full. Scaling both parts together
    // keeps the mean exactly where it is; only the WEIGHT of what comes next
    // changes. This is what lets the film track a moving sun continuously
    // instead of being thrown away and restarted every time it shifts.
    if (gParams.maxAccum > 0u && acc.w > float(gParams.maxAccum))
    {
        const float k = float(gParams.maxAccum) / acc.w;
        acc *= k;
    }
    gAccum[pix] = acc;

    gColor[pix] = float4(acc.xyz / max(1.0f, acc.w), 1.0f);
}

#if V2_SHARC_UPDATE
// ---------------------------------------------------------------------------
// The SHaRC update pass: sparse paths whose only job is to fill the cache.
//
// A SECOND ENTRY POINT IN THIS FILE RATHER THAN A FILE OF ITS OWN, deliberately.
// The update has to shade exactly the way the camera path shades -- the same
// sun and sky next event estimation, the same BSDF, the same offsets -- or the
// cache is a record of a slightly different renderer and every path that
// terminates into it steps sideways into that other world. Sharing the file
// shares the helpers by construction; a separate file would share them by
// somebody remembering to.
//
// ONE PATH PER 5x5 BLOCK, which is 4 % of the pixels. The block's pixel is
// picked from the frame's hash, so successive frames walk over the whole screen
// and the cache ends up covering everything the camera can see rather than a
// fixed lattice of points.
//
// EVERY SEGMENT IS TREATED INDEPENDENTLY. This is the part of the algorithm
// that looks wrong and is not: the throughput is reset to one at every bounce
// and the radiance gathered is reset to zero, because what a cache entry stores
// is the radiance leaving THAT point -- a property of the point, not of the
// path that happened to arrive there. SharcSetThroughput is how the segment's
// throughput gets folded back in for the entries further up the path, and
// SharcUpdateHit is what propagates a vertex's radiance to the ones behind it.
// ---------------------------------------------------------------------------
[numthreads(8, 8, 1)]
void sharcUpdateMain(uint3 tid: SV_DispatchThreadID)
{
    const uint2 blocks = (gParams.dim + 4u) / 5u;
    if (tid.x >= blocks.x || tid.y >= blocks.y)
        return;

    const uint blockIndex = tid.y * blocks.x + tid.x;

    Rng rng;
    rng.init(uint64_t(blockIndex) + 1ull,
             uint64_t(gParams.tick) * 0x9E3779B97F4A7C15ull + uint64_t(gParams.seed) + 7919ull);

    // Somewhere in this block, different every frame.
    const uint2 pix = min(tid.xy * 5u + uint2(uint(rng.nextFloat() * 5.0f),
                                              uint(rng.nextFloat() * 5.0f)),
                          gParams.dim - 1u);

    const float px = float(pix.x) + rng.nextFloat();
    const float py = float(pix.y) + rng.nextFloat();

    const V6Camera c = gParams.cam;
    const float sx = (2.0f * px / float(gParams.dim.x) - 1.0f) * c.halfW;
    const float sy = (1.0f - 2.0f * py / float(gParams.dim.y)) * c.halfH;

    float3 o = c.pos;
    float3 d = normalize(c.w + c.u * sx + c.v * sy);

    const SharcParameters sp = sharcParams();
    SharcState state;
    SharcInit(state);

    // Reset at every vertex, not carried: see the note above.
    float3 throughput = float3(1.0f);

    for (int depth = 0; depth < gParams.maxDepth; ++depth)
    {
        const Hit h = traceRadiance(o, d);

        if (!h.hit)
        {
            // The sky closes the path and is written back along it. The disk is
            // included at full weight here because this path did not light
            // sample it on the way out -- there is no MIS partner to halve.
            SharcUpdateMiss(sp, state, skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, d) + skyDisk(gParams.sky, d));
            break;
        }

        // Water is a delta surface: it has no diffuse radiance to file under a
        // world position, so the path passes through without touching the cache.
        if (h.mat.type == MAT_DIELECTRIC)
        {
            const bool entering = dot(d, h.ng) < 0.0f;   // (by the surface -- see the camera's path above)
            float3 wn = entering ? h.ns : -h.ns;
            if (dot(-d, wn) < 0.05f) wn = normalize(wn + (-d) * (0.05f - dot(-d, wn)));
            const Frame wfr = Frame.make(wn);
            const BsdfSample ws = sampleDielectric(h.mat, wfr.toLocal(-d), entering, rng);
            if (ws.pdf <= 0.0f)
                break;
            const float3 wwi = wfr.toWorld(ws.wi);
            o = offsetRayHit(h, wwi);   // (far ground lifted -- TraceSurface.slang)
            d = wwi;
            continue;
        }

        const Frame fr = Frame.make(h.ns);
        const float3 wo = fr.toLocal(-d);
        if (wo.z <= 0.0f)
            break;

        // The direct term at this vertex, by the same two estimators the camera
        // path uses. Depth is passed as 0 so both spend their full sample count:
        // an update path is rare enough that its vertices are worth resolving
        // properly, and what it writes is shared by every later camera path that
        // lands in the same cell.
        const float3 direct = sampleSun(h, fr, wo, rng, 0, false) +
                              sampleSky(h, fr, wo, rng, 0, false) +
                              sampleBulb(h, fr, wo, rng, false);

        SharcHitData hd;
        hd.positionWorld = h.p;
        hd.normalWorld = h.ng;

        // Returns false when this vertex resolved from the cache and there is
        // nothing further to learn down this path.
#if V2_SHARC_VOXEL_KEY
        if (!sharcVoxelUpdateHit(sp, state, hd, direct, rng.nextFloat()))
#else
        if (!SharcUpdateHit(sp, state, hd, direct, rng.nextFloat()))
#endif
            break;

        const BsdfSample bs = sampleOpaque(h.mat, wo, rng);
        if (bs.pdf <= 0.0f || isBlack(bs.f))
            break;

        const float3 contrib = bs.f * (abs(bs.wi.z) / bs.pdf);
        if (!allFinite(contrib))
            break;
        throughput = contrib;

        const float3 wi = fr.toWorld(bs.wi);
        o = offsetRayHit(h, wi);   // (far ground lifted off its stair -- TraceSurface.slang)
        d = wi;

        // Hand the segment's throughput to the cache, then start the next one
        // from one again.
        SharcSetThroughput(state, throughput);
        throughput = float3(1.0f);

        // Roulette on the SEGMENT throughput. A cache-filling path wants to
        // reach further than a camera path -- the whole point is to record the
        // tail the camera path throws away -- so this starts later than
        // gParams.rrStart deliberately.
        if (depth >= max(gParams.rrStart, 3))
        {
            const float q = min(0.95f, maxComp(contrib));
            if (rng.nextFloat() > q)
                break;
        }
    }
}
#endif  // V2_SHARC_UPDATE
