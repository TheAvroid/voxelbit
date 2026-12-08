// ---------------------------------------------------------------------------
// CumulusComposite.cs.slang -- THE CLOUDS, AS A PASS OF THEIR OWN, after the trace (render/tracer.cpp).
//
// (user 2026-11-17: "why does it stall on 99 percent repeatedly"): the Cumulus march lived INSIDE Trace.cs.slang, the
// one megakernel -- every change to the clouds made the whole trace recompile on the next launch, and the cloud loop
// inlined in it took the driver's compile of the first frame from ~5 s to 70-274 s (the 99% stall). Here it is a small
// pass of its own, as Cumulus itself runs it (Raymarch.cs.hlsl over the scene's colour and depth): it compiles in
// seconds, and the trace is back to its old size.
//
// The trace writes, per pixel, the primary ray and how far it went (gCloudRay: xyz the direction, w the hit distance,
// 1e30 for the sky, < 0 for no clouds); this pass marches the deck to there and lays the cloud over what the trace
// made exactly as the trace did: what the cloud hides dimmed, its own light added as emission -- in the colour and, under
// Ray Reconstruction, in the three channels it reads (diffuse, specular, emission) -- and the stars behind it hidden.
// ---------------------------------------------------------------------------
#include "Sky.slang"
#include "Cumulus.slang"
#include "BlockyClouds.slang"

cbuffer gParamsCB
{
    V6Params gParams;
};
cbuffer gCuCompCB
{
    float2 gOrigin;   // the clip's world origin (gClip10.xy): the deck is looked up in world metres -- Cumulus.slang cuUVW
    uint gDemod;      // 1: the split channels are live (Ray Reconstruction reads them)
    uint gNoSkip;     // 1: the volumes are being rebuilt -- march without the skip field (render/clouds.h rebuilding)
    uint gBlocky;     // bit 0: THE BLOCKY CLOUDS instead (BlockyClouds.slang -- test.bat's [J], V2_BLOCKY_CLOUDS); above it, [L]'s clouds page's switches that are OFF (BlockyClouds.slang gBcOff)
    float gBlockyCell;   // ...their cell, metres
};

Texture2D<float4> gAtmoSkyView;
SamplerState gAtmoSamp;
Texture3D<float2> gCuNvdf;
Texture3D<float> gCuSdf;
Texture3D<float4> gCuNoise;
Texture3D<float2> gCuLight;
SamplerState gCuSamp;     // wrap across, clamp up and down
SamplerState gCloudSamp;  // wrap every way (the noise)
Texture2D<float4> gCloudRay;
// THE WATER'S REFLECTION OF THE CLOUDS (Trace.cs gCloudRefl -- water.bat, V2_WATER_CLOUDS): xyz the reflected ray from the
// water this pixel met, w its Fresnel (<= 0: none)
#ifndef V2_WATER_CLOUDS
#define V2_WATER_CLOUDS 0
#endif
Texture2D<float4> gCloudRefl;

RWTexture2D<float4> gColor;
RWTexture2D<float4> gDiffRadiance;
RWTexture2D<float4> gSpecRadiance;
RWTexture2D<float4> gEmission;
RWTexture2D<float> gStarVis;
// THE GUIDES, where the cloud covers the pixel (user 2026-11-17: "the clouds are still dissapering when flying through
// them or above them ... the clouds should be showing 100% of the time"): the trace wrote the depth and motion of what is
// BEHIND the cloud -- ground kilometres below, or the sky's point 10 km out -- and Ray Reconstruction and frame generation
// carry each pixel's history along those. Flying past a cloud its parallax is nothing like the ground's, so its history
// was thrown away or smeared off every frame and the cloud faded out and back. Where the cloud owns the pixel (over half
// opaque) the guides become the cloud's own: its depth, and where that point was in the last frame.
RWTexture2D<float2> gGuideMotion;
RWTexture2D<float> gGuideDepth;

// (TraceSurface.slang's projectToPixel and ndcDepth, the same camera maths -- that file is the trace's, not includable here)
bool cuProjectToPixel(V6Camera c, float3 p, uint2 dim, out float2 outPix)
{
    outPix = float2(0.0f, 0.0f);
    const float3 d = p - c.pos;
    const float zc = dot(d, c.w);
    if (zc <= 1e-4f) return false;
    const float sx = dot(d, c.u) / (zc * c.halfW);
    const float sy = dot(d, c.v) / (zc * c.halfH);
    outPix = float2((sx + 1.0f) * 0.5f * float(dim.x), (1.0f - sy) * 0.5f * float(dim.y));
    return true;
}
float cuNdcDepth(float viewZ, float n, float f)
{
    if (viewZ <= n) return 0.0f;
    return saturate((f / (f - n)) * (1.0f - n / viewZ));
}

[numthreads(8, 8, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    const uint2 pix = tid.xy;
    if (any(pix >= gParams.dim)) return;
    const float4 ray = gCloudRay[pix];
    if (ray.w <= 0.0f) return;
    const float3 d = ray.xyz;
    // THE CLOUDS IN THE WATER: marched along the reflected ray from the surface the camera's ray met, and laid over the
    // reflected sky by the water's Fresnel -- the pixel dimmed by what they hide of it (w x alpha), their light added.
    // (Read always -- off, the texture is one texel and every other pixel reads 0: none)
    if ((gBlocky & 1u) == 0u)
    {
        const float4 rf = gCloudRefl[pix];
        const float rfT = length(rf.xyz);   // (the water surface's distance -- Trace.cs: xyz = reflected ray x it)
        if (rf.w > 0.0f && ray.w < 1.0e29f && rfT > 1e-4f)
        {
            const float3 dr = rf.xyz / rfT;
            const float3 sunR = keyDiscRadiance(gParams.sky) * keySolidAngle(gParams.sky) * gParams.cloudSun *
                                (gParams.sky.sunDir.y > 0.0f ? 1.0f : gParams.cloudMoonKey);
            const float3 ambR = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(0.0f, 1.0f, 0.0f)) * gParams.cloudAmb;
            const float3 hazeR = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, normalize(float3(dr.x, max(dr.y, 0.02f), dr.z)));
            float tR;
            const float4 dk = cumulusMarch(gCuNvdf, gCuSdf, gCuNoise, gCuLight, gCuSamp, gCloudSamp, gParams.cam.pos + d * rfT, dr,
                                           keyDir(gParams.sky), sunR, ambR, hazeR, gParams.cloudWindT,
                                           0.5f, 1.0e30f, gOrigin, gNoSkip != 0u, tR);
            // (NO JITTER IN THE MIRROR -- user 2026-11-28, "remove the pixelated reflection from the clouds": the march's
            //  per-pixel, per-frame dither is noise Ray Reconstruction settles over frames by the pixel's motion -- and
            //  through clear water that motion and depth are the BED's, so the noise settled in the bed's voxel blocks.
            //  A fixed mid-step offset: no noise to settle; the ripples hide the march's steps)
            if (dk.a > 1e-4f && all(isfinite(dk)))
            {
                const float w = saturate(rf.w);
                const float kr = 1.0f - w * dk.a;
                gColor[pix] = float4(gColor[pix].xyz * kr + w * dk.rgb, 1.0f);
                // (A REFLECTION, SO IN THE SPECULAR CHANNEL -- user 2026-11-28, "remove the pixelated reflection from the
                //  clouds": as emission, Ray Reconstruction rebuilt it as light OF the surface, and through clear water that
                //  pixel's history and depth are the bed's -- the reflection came out in the bed's voxel blocks. The water
                //  tells the denoiser it is a mirror (Trace.cs: gSpecular 1, rough 0); the clouds go where its sky does)
                if (gDemod != 0u)
                    gSpecRadiance[pix] = float4(gSpecRadiance[pix].xyz * kr + w * dk.rgb, 1.0f);
            }
        }
    }
    // the light, as the old deck's sky composite set it up: the unboosted key disc, the dome overhead, the horizon haze
    const float3 sunC = keyDiscRadiance(gParams.sky) * keySolidAngle(gParams.sky) * gParams.cloudSun *
                        (gParams.sky.sunDir.y > 0.0f ? 1.0f : gParams.cloudMoonKey);
    const float3 ambC = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(0.0f, 1.0f, 0.0f)) * gParams.cloudAmb;
    const float3 hazeC = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, normalize(float3(d.x, max(d.y, 0.02f), d.z)));
    float tCloud;
    float4 deck;
    gBcOff = gBlocky >> 1;
    if ((gBlocky & 1u) != 0u)   // (an if, not ?: -- a shader's ?: may run both marches)
        deck = blockyMarch(gParams.cam.pos, d, keyDir(gParams.sky), sunC, ambC, hazeC, gParams.cloudWindT, cgIGN(float2(pix), gParams.tick),
                           ray.w, gOrigin, bcCellM(gBlockyCell), bcDeckMid(cuLo(), bcCellM(gBlockyCell)), gCloudSamp, tCloud);
    else
        deck = cumulusMarch(gCuNvdf, gCuSdf, gCuNoise, gCuLight, gCuSamp, gCloudSamp, gParams.cam.pos, d,
                            keyDir(gParams.sky), sunC, ambC, hazeC, gParams.cloudWindT,
                            cgIGN(float2(pix), gParams.tick), ray.w, gOrigin, gNoSkip != 0u, tCloud);
    if (deck.a <= 1e-4f || !all(isfinite(deck))) return;
    const float k = 1.0f - deck.a;
    gColor[pix] = float4(gColor[pix].xyz * k + deck.rgb, 1.0f);
    if (gDemod != 0u)
    {
        gDiffRadiance[pix] = float4(gDiffRadiance[pix].xyz * k, 1.0f);
        gSpecRadiance[pix] = float4(gSpecRadiance[pix].xyz * k, 1.0f);
        gEmission[pix] = float4(gEmission[pix].xyz * k + deck.rgb, 1.0f);
    }
    gStarVis[pix] = gStarVis[pix] * k;
    if (deck.a > 0.5f && tCloud > 0.0f)
    {
        const V6Camera c = gParams.cam;
        const float3 worldP = c.pos + d * tCloud;
        const float2 curPix = float2(float(pix.x) + 0.5f, float(pix.y) + 0.5f) + gParams.jitter;
        float2 prevPix;
        if (cuProjectToPixel(gParams.prevCam, worldP, gParams.dim, prevPix)) gGuideMotion[pix] = prevPix - curPix;
        gGuideDepth[pix] = cuNdcDepth(tCloud * dot(d, c.w), gParams.depthNear, gParams.depthFar);
    }
}
