// ---------------------------------------------------------------------------
// Tonemap.cs.slang -- linear HDR to the swapchain.
//
// The CPU engine in this lineage did this across a worker pool and measured
// 50 ms a frame at 1280x720 -- more than the path tracing it was displaying,
// because pow() per channel per pixel is a genuinely expensive thing to do a
// million times. It ended up behind an 8192-entry lookup table to make the
// viewer usable. On the GPU the honest version is free.
//
// The OUTPUT IS AN SRGB TARGET, so this writes LINEAR values and the hardware
// does the transfer function on the way out. v2 encoded sRGB by hand because it
// was writing bytes into a buffer it then blitted through OpenGL; here the
// swapchain format is BGRA8UnormSrgb and doing it in the shader as well would
// apply the curve twice and wash the frame out.
// ---------------------------------------------------------------------------

Texture2D<float4> gSrc;
RWTexture2D<float4> gDst;

// The guide depth, for the flare occlusion test only. 1.0 where the primary ray
// escaped, so it answers "is something solid in front of the sun" and nothing
// else. Sampled rather than loaded because it is at RENDER resolution while
// this pass runs at DISPLAY resolution.
Texture2D<float> gFlareDepth;
SamplerState gFlareSamp;

// -- what post.h computed, a moment before this dispatch ---------------------
//
// The bloom chain's level 0, at half this pass's resolution, already exposure
// scaled and already thresholded. Sampled with the flare's own sampler: it is
// linear and clamped, which is exactly what a half-resolution lookup wants, and
// a second identical sampler would only be another thing to bind.
//
// BOUND EVEN WHEN THERE IS NO BLOOM -- at a 1x1 placeholder -- because a
// declared resource must be bound whether or not the branch that reads it runs.
Texture2D<float4> gBloom;

// THE BUILD HOLOGRAM ([B]), as the trace saw it: colour in rgb, coverage in a
// (V6Params::buildAlpha where the model is, 0 elsewhere). At RENDER resolution,
// so it is sampled through gFlareSamp like the depth above. Blended here, after
// the denoiser and after exposure: a hologram that follows the aim would smear
// through Ray Reconstruction's history, and one at a fixed brightness reads as
// light at noon and at midnight alike.
Texture2D<float4> gHolo;
// THE E MENU'S GLASS ITEMS (user 2026-11-03: "the white squares ... a little fuzzy"): traced at DISPLAY resolution by
// the camera pass (Trace.cs.slang, gItemGlass) -- read here pixel for pixel, laid over after the hologram
Texture2D<float4> gItemGlass;

// THE STARS, drawn here at DISPLAY resolution -- see Stars.slang. gStarVis is
// the trace's word, at render resolution, for how much clear sky each pixel
// saw (0 on anything solid, under cloud and in thick haze).
#include "Stars.slang"
#include "Shared.slang"   // V2Holo and its constants -- the in-world text, below

// -- THE IN-WORLD TEXT, DRAWN HERE AND NOT IN THE TRACE (user 2026-10-07: "can you
//    work on removing the ghost from the numbers within the game. I want clean
//    numbers when they change numbers. this is also an issue of the stack counts")
//
// Traced, a word went through Ray Reconstruction, and RR carries every pixel's
// history: when "x2" became "x3" the 2 faded out over a few frames under the 3 --
// the ghost. Its per-pixel masks are ignored (310.7) and a history reset is
// screen-wide. So the words are drawn HERE, after the denoiser, at display
// resolution: the camera ray through each output pixel against each word's plane,
// the glyph cell looked up, 2x2 samples at a word's edge. A word changes in one
// frame and is sharper than a render-res one ever was. The SCENE still occludes
// it: the plane's view depth against the trace's own (gFlareDepth, decoded with
// the inverse of ndcDepth).
cbuffer gTextCB
{
    V2Holo gText[kHoloSlots];
    float3 gTextEye;   // the camera the trace used (Tracer::flareCam_)
    float gTextNear;   // ...and its depth mapping -- see ndcDepth
    float gTextFar;
    // HOW MANY OF gText ARE WORDS: the host packs the live slots to the front, so
    // a frame with no word on screen -- most of them -- costs one compare a pixel
    // (all nineteen tested at 4K was +0.7 ms, measured 2026-10-07)
    uint gTextCount;
    // THE 3D SETTINGS SLIDERS' GLASS (2026-10-07) -- see V2Glass. Packed to the front
    // like the words, gGlassCount of them; zero outside that menu.
    V2Glass gGlass[kGlassBoxes];
    uint gGlassCount;
    // WHICH OF THE PACKED WORDS ARE A 3D MENU'S (user 2026-10-18: "make it where that the 3D menus show at all times?
    // that the environments cant block it"): bit s set -- gText[s] is drawn whatever the scene has in front of it.
    // The rest (a dropped stack's count, cinema's names) stay behind what stands nearer. The host sets it.
    uint gTextOnTop;
    uint gTextOnTop2;   // ...the packed words 32..63 (2026-11-01: the chat log and the other players' names pushed past 32)
    // THE 3D SETTINGS' KEYBIND LIST (2026-10-07) -- kKeyRowsMax lines of kKeyRowChars
    // characters, a byte each in keybinds.h's kKeyCharset order, built by the host
    // every frame the menu is open (rebinding changes it). See keyText.
    uint4 gKeyText[64];
    // THE DOME (2026-10-09) -- xyz its centre in world metres, w its radius
    // (0: none). gDomeStyle: x the line spacing (m), y the lines' brightness in
    // EXPOSED units (so they read the same by day and by night), z opacity, w the
    // distance (m) the lines keep full strength to -- see domeCover's fade.
    float4 gDome;
    float4 gDomeStyle;
};
Texture2D<float> gStarVis;

// [1] is the auto-exposure multiplier. Read only when gUseAuto says the
// measuring pass actually ran this frame; stale otherwise, by design.
StructuredBuffer<float> gExposureState;

cbuffer gTonemapCB
{
    uint2 gDim;
    float gExposure;
    // The toe of the curve below -- how much of a shadow survives it. 0.03 is
    // Narkowicz's published constant; this engine opens at 0.10. See the note
    // on acesFilmic.
    float gToe;
    // The deep-shadow lift: how much, and how far up the range it reaches.
    float gDeepLift;
    float gDeepRange;

    // -- the sun flare. gFlare is the master strength; 0 disables the block --
    //
    // The camera basis comes in rather than a matrix because the flare needs
    // exactly three dot products to place the sun on screen, and gTanH with
    // gAspect is what turns those into NDC. Same tangent projection the tracer
    // builds its rays with, so the flare lands where the disc is drawn.
    float3 gSunDir;
    float gFlare;
    float3 gCamRight;
    float gTanH;
    float3 gCamUp;
    float gAspect;
    float3 gCamFwd;
    float gSunCosR;

    // -- AND THE SAME FOR THE MOON, at its own strength ----------------------
    //
    // "a slight glare like the sun. only slightly though." The flare below is
    // not really about the sun -- it is about a very bright small disc seen
    // through a lens -- so the moon wants the same function and a much smaller
    // number, not a second effect. gMoonFlare is that number and 0 disables it.
    float3 gMoonDir;
    float gMoonFlare;

    // The vignette. 0 is off, which is the default -- it is a look, not a fix.
    float gVignette;

    // The bloom's master strength; 0 skips the lookup entirely. Took two of the
    // three padding words this buffer was already carrying, so its size is
    // unchanged.
    float gBloomStrength;
    uint gUseAuto;
    // Took the last padding word this buffer was carrying, so its size is
    // unchanged -- the moon's own angular radius, which is not the sun's.
    float gMoonCosR;

    // -- THE TUBE GOING OUT --------------------------------------------------
    //
    // 0 is off and costs one compare; otherwise it is the progress of the CRT
    // power-off, 0 to 1. It lives HERE, in the tone map, and not in a pass of
    // its own for one reason that matters: the collapse has to resample the
    // image, so it has to happen where the image is still being read rather
    // than after it has been written. A pass that ran afterwards could only
    // darken pixels where they already were, which is a fade, not a tube.
    float gCrt;

    // the stars: the day clock that turns the sky, and the wall clock their
    // shimmer runs on (Tracer::skyTime, Tracer::waterTime)
    float gSkyTime;
    float gStarTime;

    // DYNAMIC RESOLUTION (2026-10-07): only the top-left subrect of the
    // render-sized textures (gFlareDepth, gStarVis, gHolo) was traced this
    // frame. xy scales a [0,1] uv into it; zw is the last texel centre a
    // bilinear tap may reach, so nothing past the subrect bleeds in.
    float4 gRenderUv;
    // the E menu's glass items (gItemGlass): its size, and whether it was traced this frame
    uint2 gItemGlassDim;
    uint gItemGlassOn;
};

float2 renderUv(float2 uv)
{
    return min(uv * gRenderUv.xy, gRenderUv.zw);
}

// ---------------------------------------------------------------------------
// A CATHODE RAY TUBE LOSING ITS DEFLECTION, IN THREE ACTS.
//
// What actually happens in the glass is that the vertical deflection coils
// give out first while the beam still has plenty of energy, so the raster
// folds into one very bright horizontal line; then the horizontal deflection
// goes and the line pulls into a dot; then the last of the charge bleeds off
// the dot. Those are three separate failures in a fixed order, which is why
// this is three overlapping ramps and not one curve.
//
// THE IMAGE IS SQUASHED, NOT CROPPED. A pixel inside the surviving band reads
// the source at p / s -- so the whole picture is still in there, compressed --
// which is the difference between a television switching off and a letterbox
// closing over one.
//
// AND IT GETS BRIGHTER AS IT GOES. The same light is arriving on a fraction of
// the area, and that concentration is most of what sells it; a collapse at
// constant brightness reads as a window blind.
// ---------------------------------------------------------------------------
struct Crt {
    float2 q;      // where to read the source, in -1..1
    float gain;    // what to multiply the result by
    float white;   // ...and how far to push it toward a bare phosphor glow
    bool lit;      // false: this pixel is outside the tube's remaining raster
};

Crt crtCollapse(float2 p, float t)
{
    const float a = saturate(t / 0.42f);                 // the vertical coils
    const float b = saturate((t - 0.42f) / 0.26f);       // ...then the horizontal
    const float c = saturate((t - 0.68f) / 0.32f);       // ...then the charge
    const float sa = a * a * (3.0f - 2.0f * a);
    const float sb = b * b * (3.0f - 2.0f * b);
    const float sc = c * c * (3.0f - 2.0f * c);

    Crt r;
    const float sy = lerp(1.0f, 0.0035f, sa);
    const float sx = lerp(1.0f, 0.0022f, sb);
    r.q = float2(p.x / sx, p.y / sy);
    r.lit = abs(r.q.x) <= 1.0f && abs(r.q.y) <= 1.0f;
    // MEASURED AND CUT BACK. Six times was the arithmetic answer -- it is
    // roughly what the vertical compression is worth by the time the line is
    // three thousandths of the screen -- and at a quarter of the way through it
    // turned a white room into a featureless white band. The picture has to
    // still be a picture while it is squashing; the glow belongs at the END,
    // when there is nothing left of it but a line.
    //
    // Hence the cube on the white push: it is nothing for most of the collapse
    // and arrives only as the raster folds shut.
    r.gain = (1.0f + 1.4f * sa) * (1.0f - sc);
    r.white = 0.45f * sa * sa * sa * (1.0f - sc);
    return r;
}

// The ACES filmic approximation (Narkowicz). Reinhard desaturates highlights
// toward white, which on a sunlit canopy turns every specular hit into a grey
// blob; this curve keeps the hue into the shoulder, so a bright needle stays
// green and a sun glint on water stays warm.
//
// THE TOE IS LIFTED, and that is the one departure from the published fit.
//
// Narkowicz's curve behaves like `c * b / e` near black, and with the original
// b = 0.03 that is a slope of 0.21: everything in shadow arrives at a FIFTH of
// its value before the display transfer function has even run. On a sunlit
// meadow nobody notices, because there is barely anything down there. In a
// conifer wood most of the frame is down there -- a grass blade's sides face
// sideways into its neighbours and see almost no sky -- and the whole floor
// came out as harsh near-black with the colour crushed out of it.
//
// b = 0.10 puts the slope at 0.71 and leaves the rest of the curve alone: the
// shoulder is set by the ratio of the QUADRATIC terms, which b is not one of,
// so highlights roll off exactly as before and a bright needle is still green.
// Measured over a frame of forest floor: the darkest fifth rises 43%, the
// brightest fifth 5%, and the part of the frame below 24/255 falls from 6.1%
// to 1.3%.
//
// THIS IS A TONE DECISION AND NOT A LIGHTING ONE, which is worth stating
// because the obvious suspect was the light transport. It is not: rendering
// the same frame with sixteen bounces instead of six gives bit-identical
// shadow radiance. The photons were always there; the curve was throwing them
// away on the way to the screen.
//
// Left on a slider because a toe is a matter of taste and this is the one
// setting whose effect you cannot judge from a number.
float acesFilmic(float c, float b)
{
    const float a = 2.51f, cc = 2.43f, d = 0.59f, e = 0.14f;
    return saturate((c * (a * c + b)) / (c * (cc * c + d) + e));
}

// The deep-shadow lift -- brighten the BOTTOM of the range and nothing else.
//
// WHY THE TOE IS NOT THIS. gToe above is a parameter of the tone curve, so it
// acts everywhere the curve does: raising it to lift the underside of a pine
// also raises the forest floor, the far haze and the midtones of every trunk.
// Measured over one frame, taking the toe from 0.14 to 0.30 lifts the darkest
// quarter by 81% -- and the median by 39%, which is the whole frame going
// milky. That is a different picture, not a better-lit one.
//
// This acts on luminance and falls to EXACTLY ZERO by gDeepRange, so there is a
// value above which it provably does nothing. The falloff is cubic rather than
// linear: linear still has slope at the top of its range and smears a visible
// amount of lift into the midtones, whereas a cube is flat there and lands the
// weight where the pixels actually are.
//
// MULTIPLICATIVE, NOT ADDITIVE. The conventional lift/gamma/gain "lift" is an
// add, and an add is neutral grey -- it desaturates exactly the pixels being
// worked on. Shadows in a wood are blue, lit by the sky dome and nothing else,
// and greying them out is the one thing that would make them look wrong. A
// scale multiplies every channel alike and leaves the hue where it was; the
// floor on the divisor is what stops a near-black pixel from being multiplied
// by infinity.
float3 deepShadowLift(float3 ldr, float amount, float range)
{
    if (amount <= 0.0f)
        return ldr;
    const float l = dot(ldr, float3(0.2126f, 0.7152f, 0.0722f));
    const float t = saturate(l / max(range, 1e-3f));
    const float w = (1.0f - t) * (1.0f - t) * (1.0f - t);
    return saturate(ldr * (1.0f + amount * w / max(l, 0.03f)));
}


// ---------------------------------------------------------------------------
// THE SUN'S GLARE AND ITS LENS FLARE, ported from the WebGPU game's blit.js.
//
// A LENS FLARE IS MADE AT THE LENS, NOT AT THE SUBJECT, which is why it is
// added to the tone-mapped image here rather than traced. Scattering it back
// through the tone curve would read as a smudge on the scene instead of an
// artefact of the glass.
//
// ---------------------------------------------------------------------------
// THE GLARE AND THE FLARE ARE THE SAME FOUR DISCS.
//
// That is the whole trick, and it is not obvious. The ghosts sit along the axis
// from the sun to the screen centre, at sunPix + axis * (1 + K). When the sun
// IS at the centre, axis collapses to zero and all four pile onto the sun --
// and that pile is what a glare looks like. So the same four discs, the same
// radii and the same tints are ALSO drawn centred on the sun at every angle,
// which makes the look you get staring straight at it available from any angle
// rather than an imitation of it.
//
// They are additive, deliberately: the axis train is a real lens artefact and
// is worth keeping when the sun is off to one side.
//
// EACH GHOST FADES AS IT LANDS ON THE SUN. Without that, a centred sun gets the
// four ghosts on top of the four sun-centred discs -- eight against four --
// which reads as the glare dying as you turn away rather than doubling as you
// turn toward.
// ---------------------------------------------------------------------------

// smoothstep with the edges reversed: 1 inside `lo`, 0 outside `hi`. HLSL does
// not define smoothstep for e0 > e1, which the source relied on.
float sstepDown(float hi, float lo, float x) { return 1.0f - smoothstep(lo, hi, x); }

// A BODY, NOT THE SUN. Everything below was written against gSunDir and gFlare
// directly, and none of it is actually about the sun: it is about a small very
// bright disc seen through a lens. Passing the body in lets the moon have the
// same glare at its own strength instead of growing a second copy of this that
// would drift out of step with it.
float3 bodyFlare(float2 fc, float2 dim, float3 bodyDir, float bodyCosR, float strength)
{
    if (strength <= 0.0f) return float3(0.0f);

    // Behind the camera, or below the horizon: nothing.
    const float sf = dot(bodyDir, gCamFwd);
    const float dayK = smoothstep(-0.03f, 0.05f, bodyDir.y);
    if (sf <= 0.05f || dayK <= 0.0f) return float3(0.0f);

    const float2 sunNDC = float2(dot(bodyDir, gCamRight) / (sf * gTanH * gAspect),
                                 dot(bodyDir, gCamUp) / (sf * gTanH));
    const float2 sunPix = float2((sunNDC.x * 0.5f + 0.5f) * dim.x,
                                 (0.5f - sunNDC.y * 0.5f) * dim.y);

    // THE FLARE IS SIZED OFF THE DISC, and it GROWS OFF-AXIS because the disc
    // does. A tangent projection magnifies away from centre -- radially by
    // 1/sf^2 and tangentially by 1/sf -- and the sky draws the disc by ANGLE so
    // it grows automatically. Pinning the flare to the centre-of-screen size
    // instead lets the disc outgrow its own glare past about 15 degrees off
    // axis, leaving a bare hard circle. 1.5 is the exponent between the two
    // magnifications. The max() guards 1/sf^1.5 from blowing up at the gate.
    const float sunPx = tan(acos(bodyCosR)) / gTanH * 0.5f * dim.y / pow(max(sf, 0.2f), 1.5f);
    const float2 ctr = dim * 0.5f;
    const float2 axis = ctr - sunPix;

    const float K[4] = {0.35f, 0.65f, 1.15f, 1.7f};
    const float3 TINT[4] = {float3(1.00f, 0.85f, 0.60f), float3(0.60f, 1.00f, 0.75f),
                            float3(0.65f, 0.75f, 1.00f), float3(1.00f, 0.70f, 0.85f)};

    float ghw[4];
    float sgw[4];
    float gAny = 0.0f;
    const float dSun = length(fc - sunPix);
    for (int i = 0; i < 4; ++i)
    {
        const float2 gp = sunPix + axis * (1.0f + K[i]);
        const float rr = sunPx * (0.65f + 1.15f * K[i]);
        const float sep = length(gp - sunPix) / max(rr, 1.0f);
        ghw[i] = sstepDown(rr, rr * 0.22f, length(fc - gp)) * smoothstep(0.6f, 1.6f, sep);
        sgw[i] = sstepDown(rr, rr * 0.22f, dSun);
        gAny += ghw[i] + sgw[i];
    }
    if (gAny <= 0.0f) return float3(0.0f);

    // ── IS SOMETHING SOLID IN FRONT OF THE SUN, and nothing else ────────────
    //
    // The guide depth is 1.0 where the primary ray escaped, so this asks the
    // one question an occlusion test should. It deliberately does NOT ask
    // whether the sun is still BRIGHT there: cloud is sky, so the sun keeps
    // behind a cloud the same halo it has in the open, while a trunk or a
    // ridge hides it because those clear the sky mask.
    //
    // ── THE PROBE IS THE DISC, NOT A FIXED LITTLE BOX ───────────────────────
    //
    // This used to be nine taps on a 6 px grid: an 18 px probe of a disc that
    // is 44 px across at the centre of the screen and half as much again off
    // axis. So it asked about a patch near the MIDDLE of the sun and called the
    // answer the whole sun -- and through a pine canopy that patch lands in the
    // gaps between needles often enough to report the sun mostly clear. The
    // flare then drew a bright soft blob straight over the tree, which is what
    // "I can see the sun through the tree" was.
    //
    // Rings scaled to sunPx instead, so the probe is the sun whatever the field
    // of view is and wherever on screen it has got to. Taps that fall outside
    // the frame are not counted rather than clamped to the edge: an edge texel
    // is not evidence about a part of the sky nobody rendered, and clamping let
    // one bright border pixel vote nine times.
    // ── ...AND "SKY" IS THE MISS VALUE, NOT A DISTANCE ──────────────────────
    //
    // (user 2026-09-20, reporting it a SECOND time: "I can can clearly see the
    //  sun through the tree".)
    //
    // This test was `d > 0.999f`, and that is not "did the ray escape" -- it is
    // a DISTANCE. The guide depth is the ordinary near-to-far mapping
    //
    //     d = (f / (f - n)) * (1 - n / z)      n = 0.05, f = 8000
    //
    // so d > 0.999 solves to z > n / 0.001 = FIFTY METRES. Every surface in the
    // world past 50 m therefore voted "clear sky", and a canopy on the far side
    // of a clearing is exactly that -- so the probe reported the sun fully
    // visible and drew the flare over the trees.
    //
    // THE PREVIOUS FIX WAS TO THE PROBE, not to this line: the rings above
    // replaced a nine-tap box for the same complaint. A better-shaped probe of
    // a test that calls everything beyond 50 m sky still says sky, which is why
    // it came back.
    //
    // gGuideDepth is R32Float and the miss path writes exactly 1.0, while a hit
    // at the 300 m view disc writes 0.99984 -- so the two are far apart in a
    // format that can hold the difference. The threshold below is ~5 km in
    // distance terms: past the world, inside the far plane, and tolerant of a
    // linear tap that straddles a leaf and the sky.
    const float kFlareSkyDepth = 0.99999f;
    // ── ...AND A FAR MOUNTAIN IS NOT SKY EITHER ─────────────────────────────
    //
    // (user 2026-11-18: "the sun is showing through the mountain".)
    //
    // "Past the world" stopped being true with the 50 km places: 0.99999 is in
    // fact z > ~3.1 km, and ndcDepth SATURATES, so a ridge past the 8 km far
    // plane writes exactly the miss value 1.0. Every mountain further than 3 km
    // voted clear sky and the glare drew over it -- the same mistake as the
    // 50 m one, three kilometres out. No depth threshold can fix it (at 8 km a
    // hit and a miss are the same number), so the tap must ALSO have escaped:
    // gStarVis is exactly 0 wherever the primary ray hit anything, and on a
    // miss it is what the haze and the clouds leave clear. The depth test stays
    // for what writes depth without being a hit (a near cloud).
    const float kFlareSkyVis = 1e-4f;
    float sv = 0.0f;
    float wsum = 0.0f;
    float lit = 0.0f;   // (the taps' light through what lies over them -- see THROUGH A SEE-THROUGH CLOUD)
    {
        // The middle of the disc counts for more than its rim, which is what
        // keeps a branch clipping the edge from behaving like a trunk.
        const float ringR[3] = {0.0f, 0.55f, 0.95f};
        const float ringW[3] = {2.0f, 1.0f, 0.55f};
        for (int ring = 0; ring < 3; ++ring)
        {
            const int taps = (ring == 0) ? 1 : 8;
            for (int t = 0; t < taps; ++t)
            {
                float2 o = float2(0.0f, 0.0f);
                if (ring > 0)
                {
                    // Half a step of rotation per ring so the two rings do not
                    // line up into eight spokes that can all sit in one gap.
                    const float ang = (float(t) + 0.5f * float(ring)) * (6.2831853f / 8.0f);
                    o = float2(cos(ang), sin(ang)) * (ringR[ring] * sunPx);
                }
                const float2 uv = (sunPix + o) / dim;
                if (ring > 0 && (any(uv < 0.0f) || any(uv > 1.0f))) continue;
                const float d = gFlareDepth.SampleLevel(gFlareSamp, renderUv(saturate(uv)), 0.0f);
                const float seen = gStarVis.SampleLevel(gFlareSamp, renderUv(saturate(uv)), 0.0f);
                // THROUGH A SEE-THROUGH CLOUD (user 2026-12-07: "the sun is much smaller then it should be when seen
                // through the clouds"): the blocky clouds are 25% see-through but write their depth, so the depth test
                // took the sun for hidden and the glare went -- the bare disc left. A tap the depth test fails still
                // counts when the sky's light gets through (gStarVis is exactly 0 on a hit -- not a cloud's): the glare
                // stays, dimmed by the root of what gets through (a quarter -> half)
                const bool clear = seen > kFlareSkyVis && d >= kFlareSkyDepth;
                const bool veiled = !clear && seen > 0.05f;
                sv += ringW[ring] * ((clear || veiled) ? 1.0f : 0.0f);
                lit += ringW[ring] * (clear ? 1.0f : veiled ? sqrt(saturate(seen)) : 0.0f);
                wsum += ringW[ring];
            }
        }
    }
    const float litK = sv > 0.0f ? lit / sv : 0.0f;   // (1 in clear sky)
    sv = wsum > 0.0f ? sv / wsum : 0.0f;

    // ── AND A DISC BROKEN UP BY FOLIAGE IS NOT A DIMMER SUN ─────────────────
    //
    // Scaling the flare linearly by the visible fraction is the wrong curve for
    // what a lens does. The ghosts come from the disc's light bouncing between
    // glass elements, and a disc chopped into slivers by needles throws far
    // less of that around than the fraction of it that survives -- the light is
    // there, but it no longer forms the coherent bright source the artefact
    // needs. Linearly, a sun 40 % hidden still drew 60 % of a full flare, and
    // over a canopy 60 % of a full flare is precisely the blob.
    //
    // Full strength in clear sky, gone by the time the sun is nominally half
    // visible. A thin bare branch across the sun killing the flare is not an
    // overshoot: that is what it does through a real lens too.
    sv = smoothstep(0.55f, 0.98f, sv);
    sv *= sv * litK;
    if (sv <= 0.002f) return float3(0.0f);

    // TWO WEIGHTS, not one: with the doubling gone the sun-centred stack has to
    // carry alone what eight discs used to, so it takes the larger share.
    // NO BUBBLES (user 2026-10-18: "remove the lens flare bubbles from the game"): the ghost train along the axis
    // (ghw -- the four tinted discs strung across the view from the sun) weighs nothing now; the glare stacked on the
    // sun itself (sgw) is kept, so looking at the sun still dazzles.
    constexpr float kGhostW = 0.0f;   // was 0.16
    float3 add = float3(0.0f);
    for (int i = 0; i < 4; ++i)
        add += TINT[i] * (ghw[i] * kGhostW + sgw[i] * 0.24f);
    return add * sv * dayK * strength;
}

// The two of them. Exactly one can ever contribute -- they sit at opposite
// points of the sky, so whichever is up the other is below the horizon and its
// own dayK gate returns black.
float3 sunFlare(float2 fc, float2 dim)
{
    return bodyFlare(fc, dim, gSunDir, gSunCosR, gFlare) +
           bodyFlare(fc, dim, gMoonDir, gMoonCosR, gMoonFlare);
}
// The camera ray through a display position (pixels, fractional), as the stars
// build theirs
float3 textRay(float2 px)
{
    const float2 uv = px / float2(gDim);
    return normalize(gCamFwd + gCamRight * ((uv.x * 2.0f - 1.0f) * gTanH * gAspect) +
                     gCamUp * ((1.0f - uv.y * 2.0f) * gTanH));
}

// -- THE DOME (user 2026-10-09: "create a gold gridlike dome that you created
//    before. just recreate it. you can make it 1000m x 1000m. the player cant
//    pass it") --
//
// DRAWN HERE, AFTER THE DENOISER, for the reason the words are: a line one
// pixel wide is exactly what Ray Reconstruction smears, and the dome is not
// light in the world, it is a boundary laid over it. One analytic sphere, one
// ray per display pixel: where the ray LEAVES the dome (from inside; enters,
// from outside) nearer than the scene, a grid of squares (see below). The lines are
// held at about 1.25 display pixels wide at any distance -- the footprint of a
// pixel at that range -- so the far wall reads as a fine net and the near one
// as thin bars, never as a solid sheet. Wherever the ground is nearer, it hides
// the dome, so the buried part never shows.
static const float kDomePi = 3.14159265358979323846f;   // (Tonemap has no Vecmath)

float domeCover(float3 d, float sceneDist)
{
    const float R = gDome.w;
    const float3 oc = gTextEye - gDome.xyz;
    const float b = dot(oc, d);
    const float cc = dot(oc, oc) - R * R;
    const float disc = b * b - cc;
    if (disc <= 0.0f)
        return 0.0f;
    const float sq = sqrt(disc);
    const float t = cc < 0.0f ? -b + sq : -b - sq;
    if (t <= 0.0f || t >= sceneDist)
        return 0.0f;
    const float3 p = gTextEye + d * t - gDome.xyz;
    // A GEODESIC DOME OF HEXAGONS (user 2026-10-09: "make the dome out of white
    // hexagone. make them glow a bit" -- after triangles "like the hunger games
    // dome", and rings of squares before that). The icosahedron's twenty faces,
    // each cut into an nTri lattice and pushed out onto the sphere (the point is
    // read on its face's PLANE along the ray from the dome's middle -- the
    // gnomonic map, so the lattice's lines are great circles). The HEXAGONS are
    // the lattice's honeycomb: each lattice point is a cell's middle and a cell's
    // edge is where the nearest and the next-nearest point are equally far --
    // and at the icosahedron's twelve corners, five meet: the pentagons every
    // geodesic hexagon dome has. A cell is a line spacing across.
    const float spacing = max(1.0f, gDomeStyle.x);
    const float3 q = p / R;
    float best = 1e9f;   // metres to the nearest strut
    {
        const float g = 1.61803399f;
        // the twelve corners (unnormalised: all the same length, sqrt(1 + g^2))
        const float3 V[12] = {float3(-1, g, 0), float3(1, g, 0),  float3(-1, -g, 0), float3(1, -g, 0),
                              float3(0, -1, g), float3(0, 1, g),  float3(0, -1, -g), float3(0, 1, -g),
                              float3(g, 0, -1), float3(g, 0, 1),  float3(-g, 0, -1), float3(-g, 0, 1)};
        const int F[60] = {0, 11, 5,  0, 5, 1,   0, 1, 7,   0, 7, 10,  0, 10, 11,
                           1, 5, 9,   5, 11, 4,  11, 10, 2, 10, 7, 6,  7, 1, 8,
                           3, 9, 4,   3, 4, 2,   3, 2, 6,   3, 6, 8,   3, 8, 9,
                           4, 9, 5,   2, 4, 11,  6, 2, 10,  8, 6, 7,   9, 8, 1};
        const float invLen = 1.0f / sqrt(1.0f + g * g);
        const float edge = 2.0f * invLen;   // a face's edge on the unit sphere's inscribed icosahedron (chord)
        const float nTri = max(1.0f, round(edge * R / spacing));   // triangles along an edge
        // THE ONE FACE THE POINT IS ON, FIRST (2026-10-10, the Kebler gate: the tone map
        // was ~1 ms at 4K with the dome up): an icosahedron's faces are the Voronoi cells
        // of their centres, so the face holding q is the one whose centre is nearest it --
        // twenty dot products, and the lattice is worked out on that face alone instead
        // of up to twenty times
        int fk = 0;
        {
            float fd = -1e9f;
            for (int k = 0; k < 20; ++k)
            {
                const float dd = dot(q, V[F[3 * k]] + V[F[3 * k + 1]] + V[F[3 * k + 2]]);
                if (dd > fd)
                {
                    fd = dd;   // (not a comma: Slang's E41024)
                    fk = k;
                }
            }
        }
        for (int k = fk; k <= fk; ++k)
        {
            const float3 a = V[F[3 * k]] * invLen, b = V[F[3 * k + 1]] * invLen, c = V[F[3 * k + 2]] * invLen;
            const float3 nrm = cross(b - a, c - a);
            const float dn = dot(q, nrm);
            if (dn <= 0.0f) continue;
            const float tp = dot(a, nrm) / dn;    // q * tp is on the face's plane
            const float3 P = q * tp;
            // barycentrics of P in (a, b, c)
            const float3 v0 = b - a, v1 = c - a, v2 = P - a;
            const float d00 = dot(v0, v0), d01 = dot(v0, v1), d11 = dot(v1, v1), d20 = dot(v2, v0), d21 = dot(v2, v1);
            const float den = d00 * d11 - d01 * d01;
            const float bv = (d11 * d20 - d01 * d21) / den, bw = (d00 * d21 - d01 * d20) / den;
            const float bu = 1.0f - bv - bw;
            if (bu < -1e-4f || bv < -1e-4f || bw < -1e-4f) continue;
            // THE LATTICE: P = a + x e1 + y e2, e1 = (b - a)/nTri and e2 = (c - a)/nTri,
            // 60 degrees apart and s long. The nearest two of the cell's four
            // corners, and the distance to the bisector between them -- the
            // hexagon's edge -- in the plane, then on the sphere (R / tp).
            const float x = bv * nTri, y = bw * nTri;
            const float s = edge / nTri;
            const float fx = floor(x), fy = floor(y);
            float d1 = 1e9f, d2 = 1e9f;
            for (int q = 0; q < 4; ++q)
            {
                const float ox = x - (fx + float(q & 1)), oy = y - (fy + float(q >> 1));
                const float dd = ox * ox + oy * oy + ox * oy;   // |.|^2 in s^2, a 60-degree lattice
                if (dd < d1) { d2 = d1; d1 = dd; }
                else if (dd < d2) d2 = dd;
            }
            // and the two corners across the cell's short diagonal's neighbours
            for (int q = 0; q < 2; ++q)
            {
                const float ox = x - (fx + (q == 0 ? 2.0f : -1.0f)), oy = y - (fy + (q == 0 ? -1.0f : 2.0f));
                const float dd = ox * ox + oy * oy + ox * oy;
                if (dd < d1) { d2 = d1; d1 = dd; }
                else if (dd < d2) d2 = dd;
            }
            best = 0.5f * (d2 - d1) * s * R / tp;   // neighbours are one s apart: (|p2|^2 - |p1|^2) / 2s
            break;
        }
    }
    const float du = best, dv = best;
    const float pix = t * 2.0f * gTanH / float(max(gDim.y, 1u));             // metres one display pixel covers there
    const float w = max(0.06f, 1.25f * pix);
    // ONE GOLD ALL THE WAY ROUND (user 2026-10-09: "the dont seem to be the
    // same color all the way around?"): no fade with distance -- a line is the
    // same line at 50 m and at 900 m
    // THE EDGE, and A GLOW ROUND IT: a soft halo four lines wide at a quarter
    // strength, so the white reads as light, not as paint
    const float dmin = min(du, dv);
    const float core = 1.0f - smoothstep(0.5f * w, w, dmin);
    const float halo = 1.0f - smoothstep(w, 5.0f * w, dmin);
    return max(core, 0.25f * halo);
}

// -- THE 3D SETTINGS' SWITCHES (user 2026-10-07: "put this icon underneath the
//    sliders on the left. show a red voxel when off and a green voxel when on",
//    then "add a fps, fullscreen, crosshair, extra info ... and a coords button")
// Six switches in a row, each an icon over its word over a voxel. The icons and the
// words never change, so they live HERE rather than in the slots: the whole row is
// three slots -- an icon strip (pad0 = 3), a word strip (pad0 = 4) and a voxel strip
// (pad0 = 2) -- where six icons alone would have taken twelve of the twenty-five.
// Item i is the cells [i * pitch, (i + 1) * pitch) along the strip (pitch = pad1,
// in the slot's own cells), its picture centred in that; bits[0].x is the item ids,
// four bits each; bits[0].y the items drawn in gold (the one under the crosshair).
// The icons are pixelarticons (MIT): compass and fullscreen (the user's own), speed-fast, plus,
// circle-info, map-pin -- row r is a word, bit c column c. The words are holotext.h's
// face, six rows of two words, kToggleWordW cells wide.
static const uint kToggleIcon[6 * 24] = {
    // compass -- the user's own SVG (2026-10-07: "use this for compass")
    0x000000u, 0x000000u, 0x03FFC0u, 0x03FFC0u, 0x0C0330u, 0x0C0330u, 0x30030Cu, 0x30030Cu,
    0x3C3C0Cu, 0x3C3C0Cu, 0x33C00Cu, 0x33C00Cu, 0x30003Cu, 0x30003Cu, 0x3F03CCu, 0x3F03CCu,
    0x30CC0Cu, 0x30CC0Cu, 0x0CCC30u, 0x0CCC30u, 0x03FFC0u, 0x03FFC0u, 0x000000u, 0x000000u,
    // speed-fast
    0x000000u, 0x000000u, 0x000000u, 0x000000u, 0x000000u, 0x007E00u, 0x007E00u, 0x0C01E0u,
    0x0C01E0u, 0x030018u, 0x030018u, 0x60C006u, 0x60C006u, 0x603C06u, 0x603C06u, 0x603C06u,
    0x603C06u, 0x180018u, 0x180018u, 0x000000u, 0x000000u, 0x000000u, 0x000000u, 0x000000u,
    // fullscreen -- the user's own SVG, a monitor (2026-10-07: "use this for full screen"; was expand)
    0x000000u, 0x000000u, 0x0FFFF0u, 0x0FFFF0u, 0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu,
    0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu, 0x30000Cu,
    0x0FFFF0u, 0x0FFFF0u, 0x001800u, 0x001800u, 0x00FF00u, 0x00FF00u, 0x000000u, 0x000000u,
    // plus -- the crosshair's (user 2026-10-07: "give me a cross icon for the cross hair voxel"; was target)
    0x000000u, 0x000000u, 0x000000u, 0x000000u, 0x001800u, 0x001800u, 0x001800u, 0x001800u,
    0x001800u, 0x001800u, 0x001800u, 0x0FFFF0u, 0x0FFFF0u, 0x001800u, 0x001800u, 0x001800u,
    0x001800u, 0x001800u, 0x001800u, 0x001800u, 0x000000u, 0x000000u, 0x000000u, 0x000000u,
    // circle-info
    0x000000u, 0x000000u, 0x03FFC0u, 0x03FFC0u, 0x0C0030u, 0x0C0030u, 0x30000Cu, 0x30180Cu,
    0x30180Cu, 0x30000Cu, 0x30000Cu, 0x30180Cu, 0x30180Cu, 0x30180Cu, 0x30180Cu, 0x30180Cu,
    0x30180Cu, 0x30000Cu, 0x0C0030u, 0x0C0030u, 0x03FFC0u, 0x03FFC0u, 0x000000u, 0x000000u,
    // map-pin
    0x000000u, 0x000000u, 0x01FF80u, 0x01FF80u, 0x060060u, 0x060060u, 0x183C18u, 0x183C18u,
    0x18C318u, 0x18C318u, 0x18C318u, 0x18C318u, 0x183C18u, 0x183C18u, 0x060060u, 0x060060u,
    0x060060u, 0x018180u, 0x018180u, 0x006600u, 0x006600u, 0x001800u, 0x001800u, 0x000000u,
};
static const uint kToggleWord[6 * 12] = {
    0x00000000u, 0x00000000u, 0x8E3DB38Eu, 0x000001E7u, 0xC9455441u, 0x00000030u, 0x093D5441u, 0x00000186u, 0xDE05538Eu, 0x000000F3u, 0x00040000u, 0x00000000u,   // compass
    0x0000000Cu, 0x00000000u, 0x0001E3C2u, 0x00000000u, 0x0000344Fu, 0x00000000u, 0x000183C2u, 0x00000000u, 0x0000F042u, 0x00000000u, 0x00000040u, 0x00000000u,   // fps
    0x0018600Cu, 0x00000000u, 0x9E104442u, 0x03CE38D3u, 0x4310444Fu, 0x045F7C30u, 0x58104442u, 0x04410410u, 0x8F38E782u, 0x044E3813u, 0x00000000u, 0x00000000u,   // fullscreen
    0x40000000u, 0x00001000u, 0x5E78E34Eu, 0x000D00E0u, 0xC30D10C1u, 0x00031093u, 0x58611041u, 0x00011094u, 0x4F3CE04Eu, 0x000111E4u, 0x00000000u, 0x00000000u,   // crosshair
    0x00002000u, 0x000C0040u, 0x0E34F24Eu, 0x03823C00u, 0x090C219Fu, 0x044F4440u, 0x09042181u, 0x04424440u, 0x1E04C24Eu, 0x03824440u, 0x00000000u, 0x00000000u,   // extra info
    0x10000000u, 0x00000000u, 0x9034E38Eu, 0x00000007u, 0xDE0D1441u, 0x00000000u, 0x11051441u, 0x00000006u, 0xDE04E38Eu, 0x00000003u, 0x00000000u, 0x00000000u,   // coords
};
static const uint kToggleWordW[6] = {41, 17, 59, 53, 59, 35};

// -- THE KEYBIND LIST (user 2026-10-07: "on the furthest right side I want you to
//    create a keybind list out of text. this is all taking place in the 3d menu",
//    then "let the player hover over the action text ... select the text, and type a
//    new button", and "seperate the dev keybinds from the player keybinds") --
// pad0 = 5: hg.count lines of gKeyText (the host writes them -- player keys, then the
// dev section), holotext's face, a line every pad1 cells, org the top-left. The key
// column is drawn in the menu's gold, the action in the tint. Line bits[0].z - 1 is
// LIFTED (2.5 cm up and 6 cm toward the viewer at asfloat(bits[0].w) = 1, the slider
// rows' hover), and line bits[1].x - 1 is all gold (hovered or waiting for a key).
// -- KEYLIST (generated by tools/keylist_table.py from keybinds.h -- rerun it, do not edit) --
static const int kKeyRowsMax = 32;
static const int kKeyRowChars = 32;
static const int kKeyCols = 15;   // the key column; the action follows
static const uint kKeyFont[45] = {   // _abcdefghijklmnopqrstuvwxyz0123456789+(),-.:=
    0x00000000u, 0x01E4A5C0u, 0x00F8BC21u, 0x00E085C0u, 0x01E8FA10u, 0x00E0FDC0u, 0x00213C4Cu, 0x1F0F47C0u,
    0x0118BC21u, 0x00421004u, 0x0C942008u, 0x00D19521u, 0x00E21086u, 0x015AD760u, 0x0118C5E0u, 0x00E8C5C0u,
    0x0217C5E0u, 0x210F47C0u, 0x00108DA0u, 0x00FC0FC0u, 0x00C109E2u, 0x01E8C620u, 0x00454620u, 0x00AAD620u,
    0x00931920u, 0x1F0F4620u, 0x01F123E0u, 0x00E9D72Eu, 0x00E210C4u, 0x01F1322Eu, 0x00F83A0Fu, 0x00847D29u,
    0x00F83C3Fu, 0x00E8BC2Eu, 0x0042221Fu, 0x00E8BA2Eu, 0x00E87A2Eu, 0x00023880u, 0x00821088u, 0x00221082u,
    0x04400000u, 0x000F8000u, 0x00400000u, 0x00400080u, 0x000F83E0u,
};
// -- KEYLIST END --
uint keyChar(int line, int c)
{
    const uint i = uint(line * kKeyRowChars + c);
    const uint4 q = gKeyText[i >> 4];
    const uint k = (i >> 2) & 3u;
    const uint w = (k == 0u) ? q.x : ((k == 1u) ? q.y : ((k == 2u) ? q.z : q.w));
    return (w >> (8u * (i & 3u))) & 255u;
}

// the list on the plane through `org`, at (u, v) in cells: line `only` alone if it
// is >= 0, every line but `skip` otherwise
bool keyAt(V2Holo hg, float3 org, float3 d, float tMax, int only, int skip)
{
    const float3 n = cross(hg.right, hg.up);
    const float dn = dot(d, n);
    if (abs(dn) < 1e-6f)
        return false;
    const float t = dot(org - gTextEye, n) / dn;
    if (t <= 1e-4f || t >= tMax)
        return false;
    const float3 lp = gTextEye + d * t - org;
    const float u = dot(lp, hg.right) / hg.cell;
    const float v = -dot(lp, hg.up) / hg.cell;
    if (u < 0.0f || v < 0.0f)
        return false;
    const int line = int(v / hg.pad1);
    if (line >= int(hg.count) || line >= kKeyRowsMax || (only >= 0 && line != only) || line == skip)
        return false;
    const int row = int(v - float(line) * hg.pad1);
    if (row >= kHoloRows)
        return false;
    const int cell = int(u);
    const int gi = cell / kHoloAdvance;
    if (gi >= kKeyRowChars)
        return false;
    const int cx = cell - gi * kHoloAdvance;
    if (cx >= kHoloCols)
        return false;
    return ((kKeyFont[keyChar(line, gi)] >> uint(row * kHoloCols + cx)) & 1u) != 0u;
}

bool keyText(V2Holo hg, float3 d, float tMax)
{
    const int lifted = int(hg.bits[0].z) - 1;
    if (lifted >= 0)
    {
        const float l = asfloat(hg.bits[0].w);
        const float3 up = hg.org + hg.up * (0.025f * l) + cross(hg.right, hg.up) * (0.06f * l);
        if (keyAt(hg, up, d, tMax, lifted, -1))
            return true;
    }
    return keyAt(hg, hg.org, d, tMax, -1, lifted);
}

// Which item of a strip (u, v) falls in (-1 none), and whether it is lit there.
bool stripCell(V2Holo hg, float u, float v, out int item)
{
    item = -1;
    if (u < 0.0f || v < 0.0f)
        return false;
    const int gi = int(u / hg.pad1);
    if (gi >= int(hg.count))
        return false;
    item = gi;
    const uint id = (hg.bits[0].x >> (4u * uint(gi))) & 15u;
    const float lu = u - float(gi) * hg.pad1;
    const bool icons = hg.pad0 < 3.5f;
    const float w = icons ? 24.0f : float(kToggleWordW[id]);
    const float x = floor(lu - 0.5f * (hg.pad1 - w));
    const int r = int(v);
    if (x < 0.0f || x >= w || r >= (icons ? 24 : kHoloRows))
        return false;
    const uint c = uint(x);
    if (icons)
        return ((kToggleIcon[id * 24u + uint(r)] >> c) & 1u) != 0u;
    const uint word = kToggleWord[id * 12u + uint(r) * 2u + (c >> 5)];
    return ((word >> (c & 31u)) & 1u) != 0u;
}

// Is word `s` lit at the end of this ray, nearer than tMax? (holoNearest's own
// cell arithmetic -- org is the TOP-LEFT corner, v counts down the rows.)
bool textCell(V2Holo hg, float3 d, float tMax)
{
    if (hg.pad0 > 4.5f)
        return keyText(hg, d, tMax);   // the keybind list: its own planes (one line may be lifted)
    const float3 n = cross(hg.right, hg.up);
    const float dn = dot(d, n);
    if (abs(dn) < 1e-6f)
        return false;
    const float t = dot(hg.org - gTextEye, n) / dn;
    if (t <= 1e-4f || t >= tMax)
        return false;
    const float3 lp = gTextEye + d * t - hg.org;
    const float u = dot(lp, hg.right) / hg.cell;
    const float v = -dot(lp, hg.up) / hg.cell;
    if (hg.pad0 > 2.5f)
    {
        int item;
        return stripCell(hg, u, v, item);
    }
    // A BITMAP (pad0 = 1): `count` columns by pad1 rows, bit (row * count + col)
    // running through all twelve words
    if (hg.pad0 > 0.5f)
    {
        if (v < 0.0f || v >= hg.pad1 || u < 0.0f || u >= float(hg.count))
            return false;
        const uint i = uint(v) * hg.count + uint(u);
        const uint4 bw = hg.bits[i >> 7];
        const uint bk = (i >> 5) & 3u;
        const uint b = (bk == 0u) ? bw.x : ((bk == 1u) ? bw.y : ((bk == 2u) ? bw.z : bw.w));
        return ((b >> (i & 31u)) & 1u) != 0u;
    }
    if (v < 0.0f || v >= float(kHoloRows) || u < 0.0f)
        return false;
    const int cell = int(u);
    const int gi = cell / kHoloAdvance;
    if (gi >= int(hg.count))
        return false;
    const int cx = cell - gi * kHoloAdvance;
    if (cx >= kHoloCols)
        return false;
    const uint4 w = hg.bits[gi >> 2];
    const int k = gi & 3;
    const uint bits = (k == 0) ? w.x : ((k == 1) ? w.y : ((k == 2) ? w.z : w.w));
    return ((bits >> uint(int(v) * kHoloCols + cx)) & 1u) != 0u;
}

// THE SWITCHES' VOXELS (pad0 = 2): `count` cubes `cell` on a side, the first
// centred on org and the rest pad1 metres apart along `right`. Green (the tint)
// where bits[0].x has the item's bit, else the colour in bits[1].xyz. The face a
// ray enters through is shaded -- top full, the sides less -- so each reads as a
// block and not a square. Returns the nearest hit's colour.
bool voxelCell(V2Holo hg, float3 d, float tMax, out float3 col)
{
    col = float3(0.0f);
    const float3 fw = cross(hg.right, hg.up);
    float3 rd = float3(dot(d, hg.right), dot(d, hg.up), dot(d, fw));
    rd.x = abs(rd.x) < 1e-7f ? 1e-7f : rd.x;
    rd.y = abs(rd.y) < 1e-7f ? 1e-7f : rd.y;
    rd.z = abs(rd.z) < 1e-7f ? 1e-7f : rd.z;
    const float3 h = float3(0.5f * hg.cell);
    const float3 off = asfloat(hg.bits[1].xyz);
    float best = tMax;
    bool hit = false;
    for (int i = 0; i < int(hg.count); ++i)
    {
        // ITS HOVER (user 2026-10-07: "make the single voxels hover as well when the
        // cursor is hovering"): 0..255 a byte, items 0-3 in bits[0].y and 4-7 in
        // bits[0].z, already eased -- 2.5 cm up and 6 cm toward you at full, the
        // slider rows' lift (fw is right x up, which points at the viewer)
        const uint lw = i < 4 ? hg.bits[0].y : hg.bits[0].z;
        const float lift = float((lw >> (8u * uint(i & 3))) & 255u) / 255.0f;
        const float3 o = gTextEye - (hg.org + hg.right * (hg.pad1 * float(i)) + hg.up * (0.025f * lift) +
                                     fw * (0.06f * lift));
        const float3 ro = float3(dot(o, hg.right), dot(o, hg.up), dot(o, fw));
        const float3 t0 = (-h - ro) / rd, t1 = (h - ro) / rd;
        const float3 tn = min(t0, t1), tf = max(t0, t1);
        const float tIn = max(max(tn.x, tn.y), tn.z), tOut = min(min(tf.x, tf.y), tf.z);
        if (tIn >= tOut || tIn <= 1e-4f || tIn >= best)
            continue;
        best = tIn;
        hit = true;
        const int ax = (tn.x >= tn.y && tn.x >= tn.z) ? 0 : (tn.y >= tn.z ? 1 : 2);
        const float shade = ax == 1 ? (rd.y < 0.0f ? 1.0f : 0.45f) : (ax == 0 ? 0.62f : 0.80f);
        col = (((hg.bits[0].x >> uint(i)) & 1u) != 0u ? hg.tint : off) * shade;
    }
    return hit;
}

// How much of display pixel `pix` the words cover (0..1), and in which tint. One
// ray at the centre finds a word that is near at all; only then the four.
float textCover(int2 pix, float sceneZ, out float3 tint)
{
    tint = float3(0.0f);
    const float2 c = float2(pix) + 0.5f;
    const float3 d0 = textRay(c);
    const float fz = max(1e-4f, dot(d0, gCamFwd));
    const float tScene = sceneZ / fz;   // the scene's distance along this ray
    float cover = 0.0f;
    for (int s = 0; s < int(gTextCount); ++s)
    {
        const V2Holo hg = gText[s];
        if (hg.pad0 > 5.5f)
            continue;   // the T console's pill -- drawn under the words by pillCover
        // a menu's words are in front of everything (gTextOnTop)
        const bool onTop = s < 32 ? ((gTextOnTop >> uint(s)) & 1u) != 0u : ((gTextOnTop2 >> uint(s - 32)) & 1u) != 0u;
        const float tMax = onTop ? 1e30f : tScene;
        if (hg.pad0 > 1.5f && hg.pad0 < 2.5f)
        {
            float vh = 0.0f;
            float3 vc = float3(0.0f), cq;
            [unroll]
            for (int q = 0; q < 4; ++q)
            {
                const float2 o = float2((q & 1) != 0 ? 0.25f : -0.25f, (q & 2) != 0 ? 0.25f : -0.25f);
                const float3 dq = textRay(c + o);
                if (voxelCell(hg, dq, onTop ? 1e30f : sceneZ / max(1e-4f, dot(dq, gCamFwd)), cq))
                {
                    vh += 0.25f;
                    vc += cq;
                }
            }
            if (vh > cover)
            {
                cover = vh;
                tint = vc / (4.0f * vh);
            }
            continue;
        }
        const bool keys = hg.pad0 > 4.5f;
        const bool strip = !keys && hg.pad0 > 2.5f;
        const bool bitmap = !keys && !strip && hg.pad0 > 0.5f;
        // NEAR THE WORD AT ALL? the centre ray's place on the plane, a cell of slack
        const float3 n = cross(hg.right, hg.up);
        const float dn = dot(d0, n);
        if (abs(dn) < 1e-6f)
            continue;
        const float t0 = dot(hg.org - gTextEye, n) / dn;
        if (t0 <= 1e-4f || t0 >= tMax * 1.02f)
            continue;
        const float3 lp = gTextEye + d0 * t0 - hg.org;
        const float u = dot(lp, hg.right) / hg.cell, v = -dot(lp, hg.up) / hg.cell;
        const float wCells = keys ? float(32 * kHoloAdvance)
                                  : (strip ? hg.pad1 * float(hg.count)
                                           : (bitmap ? float(hg.count) : float(hg.count * kHoloAdvance)));
        const float hCells = keys ? hg.pad1 * float(hg.count)
                                  : (strip ? (hg.pad0 < 3.5f ? 24.0f : float(kHoloRows))
                                           : (bitmap ? hg.pad1 : float(kHoloRows)));
        const float slack = keys ? 12.0f : 1.0f;   // a lifted list line stands off its plane
        if (u < -slack || v < -slack || v > hCells + slack || u > wCells + slack)
            continue;
        float hit = 0.0f;
        [unroll]
        for (int q = 0; q < 4; ++q)
        {
            const float2 o = float2((q & 1) != 0 ? 0.25f : -0.25f, (q & 2) != 0 ? 0.25f : -0.25f);
            if (textCell(hg, textRay(c + o), tMax))
                hit += 0.25f;
        }
        if (hit > cover)
        {
            cover = hit;
            tint = hg.tint;
            // the strip's item under the crosshair is drawn in the menu's gold
            if (strip)
            {
                const int gi = int(max(u, 0.0f) / hg.pad1);
                if (((hg.bits[0].y >> uint(gi)) & 1u) != 0u)
                    tint = max(hg.tint.r, max(hg.tint.g, hg.tint.b)) * float3(1.0f, 0.72f, 0.25f);
            }
            // the keybind list's KEY column in gold, its action in the tint
            // -- ...OR, WITH bits[1].y SET (the keybind list, user 2026-10-07: "make the
            //    left colum of text red and the [right] column green. match the colors to
            //    the quit and back colors"), the keys in quit's red and the actions in
            //    back's green -- World::kBtnRgb linearised and normalised on the brightest
            //    channel, as setRoomLabel does -- with the hovered line still gold
            const bool twoTone = keys && hg.bits[1].y != 0u;
            const bool keyCol = int(max(u, 0.0f)) / kHoloAdvance < kKeyCols;
            const float bright = max(hg.tint.r, max(hg.tint.g, hg.tint.b));
            // (at the labels' level: the list's tint is the gold ink, kept 20% under it)
            if (twoTone)
                tint = 1.25f * bright * (keyCol ? float3(1.0f, 0.063f, 0.063f) : float3(0.093f, 1.0f, 0.194f));
            // ...AND THE "=" BETWEEN THEM GREY (user 2026-10-18: "have a grey equals sign between the text on the
            // keybinds menu") -- its own column, two before the action (keybinds.h kKeyEqCol)
            if (twoTone && int(max(u, 0.0f)) / kHoloAdvance == kKeyCols - 2)
                tint = 0.55f * bright * float3(1.0f, 1.0f, 1.0f);
            // THE HOVERED LINE, asked on ITS OWN PLANE (user 2026-10-07: "the hover effect
            // on the keybind list is making half the text gold instead of all of it") --
            // it is the lifted one, stood up and toward you (keyText), so the flat
            // plane's v put only part of its rows on its line
            bool onHover = false;
            const int hov = int(hg.bits[1].x) - 1;
            if (keys && hov >= 0)
            {
                float3 ho = hg.org;
                if (hov == int(hg.bits[0].z) - 1)
                {
                    const float l = asfloat(hg.bits[0].w);
                    ho = hg.org + hg.up * (0.025f * l) + cross(hg.right, hg.up) * (0.06f * l);
                }
                [unroll]
                for (int q = 0; q < 4; ++q)
                {
                    const float2 o = float2((q & 1) != 0 ? 0.25f : -0.25f, (q & 2) != 0 ? 0.25f : -0.25f);
                    onHover = onHover || keyAt(hg, ho, textRay(c + o), tMax, hov, -1);
                }
            }
            if (keys && ((keyCol && !twoTone) || onHover))
                // THE MENU'S GOLD AT THE TINT'S BRIGHTNESS, not the tint times gold: a
                // gold tint (all the settings' text since 2026-10-07) times gold is orange
                tint = bright * float3(1.0f, 0.72f, 0.25f);
        }
    }
    return cover;
}

// THE GLASS -- see V2Glass. The camera ray against each run's box (a slab test in
// the run's own axes), the nearest one in front of the scene. What it shows there,
// already exposed: a dark grey body, a lighter line on every 10 cm voxel's seam so
// the run reads as voxels, and a Fresnel sheen that grows toward grazing -- the
// three things that make a dark pane read as glass. Returns its opacity, 0 or
// kGlassAlpha.
static const float kGlassVoxM = 0.1f;   // VOXEL_M
static const float kGlassAlpha = 0.5f;  // "50% transparent"
static const float3 kGlassBody = float3(0.030f, 0.031f, 0.034f);
static const float3 kGlassSeam = float3(0.10f, 0.10f, 0.11f);
static const float3 kGlassSheen = float3(0.55f, 0.57f, 0.60f);
// GOLD GLASS (2026-10-12, user: "make the boxes gold but still transparent") -- the crafting grid's cells: the
// menu text's gold hue (goldInk, 1 : 0.72 : 0.25) at the glass's own levels, as transparent as the grey.
// A box asks for it with a NEGATIVE nz (its depth is |nz|) -- V2Glass has no spare field, and a new one
// would change the constant buffer the live shader reload must keep.
static const float3 kGoldGlassBody = float3(0.50f, 0.33f, 0.07f);
static const float3 kGoldGlassSeam = float3(0.40f, 0.29f, 0.10f);
static const float3 kGoldGlassSheen = float3(0.70f, 0.55f, 0.24f);
// ...AND IT TINTS WHAT IS BEHIND IT, as coloured glass does: a 50% mix of a gold over the bright lake and sky
// came out pale cream, so the gold glass FILTERS the light through it (the blue taken out, the goldInk hue)
// and lays a thinner gold over that -- still clearly see-through
static const float3 kGoldGlassFilter = float3(1.0f, 0.58f, 0.12f);   // (0.70 green read lime over the cyan lake)
static const float kGoldGlassAlpha = 0.38f;
float glassCover(float3 d, float tMax, out float3 tint, out float3 filter)
{
    tint = float3(0.0f);
    filter = float3(1.0f);
    float best = tMax;
    float a = 0.0f;
    for (int s = 0; s < int(gGlassCount); ++s)
    {
        const V2Glass g = gGlass[s];
        const float3 fw = cross(g.right, g.up);
        const float3 o = gTextEye - g.c;
        const float3 ro = float3(dot(o, g.right), dot(o, g.up), dot(o, fw));
        float3 rd = float3(dot(d, g.right), dot(d, g.up), dot(d, fw));
        rd.x = abs(rd.x) < 1e-7f ? 1e-7f : rd.x;
        rd.y = abs(rd.y) < 1e-7f ? 1e-7f : rd.y;
        rd.z = abs(rd.z) < 1e-7f ? 1e-7f : rd.z;
        const bool gold = g.nz < 0.0f;
        const float3 h = float3(0.5f * g.n, 0.5f * max(g.ny, 1.0f), 0.5f * max(abs(g.nz), 1.0f)) * kGlassVoxM;
        const float3 t0 = (-h - ro) / rd, t1 = (h - ro) / rd;
        const float3 tn = min(t0, t1), tf = max(t0, t1);
        const float tIn = max(max(tn.x, tn.y), tn.z), tOut = min(min(tf.x, tf.y), tf.z);
        if (tIn >= tOut || tIn <= 1e-4f || tIn >= best)
            continue;
        best = tIn;
        // the face the ray came in through, and how far the point is from a seam on it
        const int ax = (tn.x >= tn.y && tn.x >= tn.z) ? 0 : (tn.y >= tn.z ? 1 : 2);
        const float3 f = frac((ro + rd * tIn + h) / kGlassVoxM);
        const float3 seamM = min(f, 1.0f - f) * kGlassVoxM;
        float seam = 1e9f;
        if (ax != 0)
            seam = min(seam, seamM.x);
        if (ax != 1)
            seam = min(seam, seamM.y);
        if (ax != 2)
            seam = min(seam, seamM.z);
        const float line = 1.0f - smoothstep(0.003f, 0.006f, seam);
        const float3 nrm = ax == 0 ? g.right : (ax == 1 ? g.up : fw);
        const float k = 1.0f - abs(dot(d, nrm));
        const float fres = 0.04f + 0.96f * k * k * k * k * k;
        tint = gold ? kGoldGlassBody + kGoldGlassSeam * line + kGoldGlassSheen * fres
                    : kGlassBody + kGlassSeam * line + kGlassSheen * fres;
        filter = gold ? kGoldGlassFilter : float3(1.0f);
        a = gold ? kGoldGlassAlpha : kGlassAlpha;
    }
    return a;
}

// THE T CONSOLE'S PILL (pad0 = 6, user 2026-10-19: "create a pill box around the text box. make it a translucent grey
// box"): a rectangle with round ends on the slot's plane -- org its CENTRE, cell its radius (half its height), pad1 half
// its length, bits[0].x its opacity (asfloat) -- in the 3D settings' glass grey with a thin lighter rim where the glass
// has its seams. A menu's, so nothing in the world hides it. Soft by one pixel's footprint on the plane.
float pillCover(float3 d, out float3 tint)
{
    tint = float3(0.0f);
    float a = 0.0f;
    for (int s = 0; s < int(gTextCount); ++s)
    {
        const V2Holo hg = gText[s];
        if (hg.pad0 < 5.5f)
            continue;
        const float3 n = cross(hg.right, hg.up);
        const float dn = dot(d, n);
        if (abs(dn) < 1e-6f)
            continue;
        const float t = dot(hg.org - gTextEye, n) / dn;
        if (t <= 1e-4f)
            continue;
        const float3 lp = gTextEye + d * t - hg.org;
        const float2 p = float2(dot(lp, hg.right), dot(lp, hg.up));
        const float r = hg.cell;
        const float2 q = abs(p) - float2(max(hg.pad1 - r, 0.0f), 0.0f);
        const float sd = length(max(q, float2(0.0f))) + min(max(q.x, q.y), 0.0f) - r;
        const float px = t * 2.0f * gTanH / float(gDim.y);
        const float cov = saturate(0.5f - sd / px);
        if (cov <= 0.0f)
            continue;
        const float rim = 1.0f - smoothstep(0.75f * px, 2.0f * px, abs(sd));
        tint = kGlassBody + kGlassSeam * rim;
        a = max(a, cov * asfloat(hg.bits[0].x));
    }
    return a;
}

[numthreads(8, 8, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    if (tid.x >= gDim.x || tid.y >= gDim.y)
        return;
    // -- THE STOP, and where the auto one multiplies rather than replaces ----
    //
    // gExposure stays the setting it always was and the measured value scales
    // it. Replacing it would make the control inert the moment adaptation came
    // on, and the thing people reach for first is precisely "the same, but a
    // bit brighter".
    const float exposure = gExposure * (gUseAuto != 0u ? gExposureState[1] : 1.0f);

    // -- ...AND WHERE TO READ IT FROM, WHICH IS NOT ALWAYS HERE -------------
    //
    // Off by default: gCrt is zero for the whole life of the program except
    // the last second of it, and this is one compare on a pass that already
    // samples four textures.
    int2 at = int2(tid.xy);
    Crt crt;
    crt.gain = 1.0f;
    crt.white = 0.0f;
    if (gCrt > 0.0f)
    {
        const float2 uv = (float2(tid.xy) + 0.5f) / float2(gDim);
        crt = crtCollapse(uv * 2.0f - 1.0f, gCrt);
        if (!crt.lit)
        {
            gDst[tid.xy] = float4(0.0f, 0.0f, 0.0f, 1.0f);
            return;
        }
        at = int2(clamp((crt.q * 0.5f + 0.5f) * float2(gDim), float2(0.0f),
                        float2(gDim) - 1.0f));
    }

    float3 c = gSrc[at].rgb * exposure;
    // THE STARS, sharp and shimmering: one display pixel each, after the
    // denoiser (Stars.slang says why), through the trace's clear sight
    {
        const float ny = saturate((0.02f - gSunDir.y) * 8.3333f);
        const float night = ny * ny * (3.0f - 2.0f * ny);
        if (night > 0.0f)
        {
            const float2 uv = (float2(at) + 0.5f) / float2(gDim);
            const float vis = gStarVis.SampleLevel(gFlareSamp, renderUv(uv), 0.0f);
            if (vis > 0.002f)
            {
                const float sx = (uv.x * 2.0f - 1.0f) * gTanH * gAspect;
                const float sy = (1.0f - uv.y * 2.0f) * gTanH;
                const float3 dir = normalize(gCamFwd + gCamRight * sx + gCamUp * sy);
                c += starLight(dir, 2.0f * gTanH / float(max(gDim.y, 1u)), gSkyTime, gStarTime, night) *
                     (vis * exposure);
            }
        }
    }
    {
        const float4 hg = gHolo.SampleLevel(gFlareSamp, renderUv((float2(at) + 0.5f) / float2(gDim)), 0.0f);
        c = c * (1.0f - hg.a) + hg.rgb;   // premultiplied, so a filtered edge fades instead of darkening
    }
    if (gItemGlassOn != 0u)
    {
        const int2 gp = min(int2((float2(at) + 0.5f) / float2(gDim) * float2(gItemGlassDim)), int2(gItemGlassDim) - 1);
        const float4 ig = gItemGlass.Load(int3(gp, 0));
        c = c * (1.0f - ig.a) + ig.rgb;   // premultiplied
    }
    // THE WORDS (stack counts, ammo, the sound sliders' numbers, cinema names) --
    // see gTextCB. ...MADE OF THE CROSSHAIR'S STUFF (user 2026-10-25: "make the text in the ui follow the same
    // patterns as the crosshair? made of the same material?"): Crosshair.ps.slang inverts whatever the window shows
    // under it, so the words now do too -- their coverage is kept here and spent on the FINISHED picture at the very
    // end (after the curve, the flare, the vignette), never as a tint of light before the curve.
    float textInv = 0.0f;
    if (gTextCount > 0u || gGlassCount > 0u)
    {
        uint dw, dh;
        gFlareDepth.GetDimensions(dw, dh);
        const float2 ruv = renderUv((float2(tid.xy) + 0.5f) / float2(gDim));
        const int2 rt = clamp(int2(ruv * float2(dw, dh)), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
        const float dz = gFlareDepth.Load(int3(rt, 0));
        // the inverse of ndcDepth: 1 is the sky (nothing to hide behind)
        const float sceneZ = dz >= 1.0f ? 1e30f
                                        : gTextNear / max(1e-6f, 1.0f - dz * (gTextFar - gTextNear) / gTextFar);
        // THE GLASS FIRST, so a word in front of it is not dimmed by it
        if (gGlassCount > 0u)
        {
            const float3 d = textRay(float2(tid.xy) + 0.5f);
            float3 gt, gf;
            // (ALL the glass is a 3D menu's -- the settings' runs and the crafting grid's cells -- so nothing the
            //  scene has in front of it hides it: user 2026-10-18, "the environments cant block it")
            const float ga = glassCover(d, 1e30f, gt, gf);
            if (ga > 0.0f)
                c = lerp(c * gf, gt, ga);   // (gf: the gold glass's tint of what is behind it -- 1 for the grey)
        }
        // THE T CONSOLE'S PILL, over the glass and under the words -- see pillCover
        if (gTextCount > 0u)
        {
            float3 pt;
            const float pa = pillCover(textRay(float2(tid.xy) + 0.5f), pt);
            if (pa > 0.0f)
                c = lerp(c, pt, pa);
        }
        float3 tint = float3(0.0f);   // (the words' own colours go unused now -- the picture under them is the colour)
        textInv = gTextCount > 0u ? textCover(int2(tid.xy), sceneZ, tint) : 0.0f;
        // ...BUT A COLOURED WORD KEEPS ITS COLOUR (user 2026-10-26: "on the keybinds menu in esc menu, restore the
        // color. the left side was red and the right side was a green, keep the equal color the same"): a tint with
        // real colour in it -- the keybind list's red keys and green actions, a hovered line's gold -- is laid on as it
        // was before the crosshair's stuff (in light, through the exposure); a grey or white word (the "=") inverts
        if (textInv > 0.0f)
        {
            const float tMax = max(tint.r, max(tint.g, tint.b)), tMin = min(tint.r, min(tint.g, tint.b));
            if (tMax > 1e-4f && (tMax - tMin) / tMax > 0.35f)
            {
                c = lerp(c, tint * exposure, textInv);
                textInv = 0.0f;
            }
        }
    }

    // THE DOME, behind whatever the trace found nearer -- see domeCover
    if (gDome.w > 0.0f)
    {
        uint dw, dh;
        gFlareDepth.GetDimensions(dw, dh);
        const float2 ruv = renderUv((float2(tid.xy) + 0.5f) / float2(gDim));
        const int2 rt = clamp(int2(ruv * float2(dw, dh)), int2(0, 0), int2(int(dw) - 1, int(dh) - 1));
        const float dz = gFlareDepth.Load(int3(rt, 0));
        const float sceneZ = dz >= 1.0f ? 1e30f
                                        : gTextNear / max(1e-6f, 1.0f - dz * (gTextFar - gTextNear) / gTextFar);
        const float3 d = textRay(float2(tid.xy) + 0.5f);
        const float dc = domeCover(d, sceneZ / max(1e-4f, dot(d, gCamFwd)));
        if (dc > 0.0f)
            c = lerp(c, float3(1.0f, 1.0f, 1.0f) * gDomeStyle.y, dc * gDomeStyle.z);   // white, glowing (user 2026-10-09)
    }

    // -- BLOOM, BEFORE THE CURVE AND NOT AFTER ------------------------------
    //
    // It is light that reached the sensor, so it has to be tone mapped with the
    // rest of the light. Adding it to the LDR image afterwards -- which is what
    // the lens flare below does, correctly, because a flare is an artefact of
    // the glass rather than a measurement -- would let it blow past white and
    // clip flat instead of rolling into the shoulder.
    if (gBloomStrength > 0.0f)
    {
        const float2 buv = (float2(tid.xy) + 0.5f) / float2(gDim);
        c += gBloom.SampleLevel(gFlareSamp, buv, 0.0f).rgb * gBloomStrength;
    }

    const float3 ldr =
        float3(acesFilmic(c.r, gToe), acesFilmic(c.g, gToe), acesFilmic(c.b, gToe));
    float3 outc = deepShadowLift(ldr, gDeepLift, gDeepRange);
    // LAST, onto the finished image -- see the note above sunFlare.
    outc += sunFlare(float2(tid.xy) + 0.5f, float2(gDim));

    // ── CINEMATIC VIGNETTE, LAST ───────────────────────────────────────────
    //
    // After the flare on purpose, so it darkens the finished image -- ghosts
    // included -- rather than having them scatter back out over the top of it.
    //
    // ASPECT-CORRECTED. Measuring the falloff on raw UV makes an ellipse
    // stretched to the window, which reads as letterboxing rather than as a
    // vignette; correcting the shorter axis keeps it a circle at any shape of
    // window.
    if (gVignette > 0.001f)
    {
        const float2 uv = (float2(tid.xy) + 0.5f) / float2(gDim);
        const float2 q = (uv - 0.5f) * float2(max(1.0f, gAspect), max(1.0f, 1.0f / gAspect));
        outc *= max(1.0f - gVignette * smoothstep(0.18f, 0.78f, length(q)), 0.0f);
    }
    // THE TUBE, LAST. After the vignette, because a vignette is a property of
    // the lens looking at the screen and this is the screen -- and because the
    // line has to be allowed past white, which is what makes it read as a bare
    // phosphor rather than as a bright picture.
    if (gCrt > 0.0f)
        outc = lerp(outc * crt.gain, float3(1.0f, 1.0f, 0.97f) * crt.gain, crt.white);
    // THE WORDS, LASTER STILL: one minus what is shown, the crosshair's OneMinusDstColor blend -- see textInv above
    if (textInv > 0.0f)
        outc = lerp(outc, 1.0f - saturate(outc), saturate(textInv));

    gDst[tid.xy] = float4(outc, 1.0f);
}
