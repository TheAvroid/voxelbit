// ---------------------------------------------------------------------------
// CumulusFill.cs.slang -- fills the Cumulus port's volumes (see Cumulus.slang). Four entry points, run by
// render/clouds.h in order, a few slices a frame:
//   noiseMain -- the 4-channel detail noise cube (once)
//   nvdfMain  -- the NVDF: dimensional profile + detail type (Cumulus UpdateNVDF's g and b), per slice
//   sdfMain   -- the coarse SDF the march skips empty air with (once per NVDF)
//   lightMain -- the light cache: optical depth to the key light and straight up (Cumulus RaymarchCache), per slice,
//                again whenever the light has moved
// Every dispatch is (X, Z, slices) threads: tid.xy the texel across, tid.z the slice (height) from gSliceBegin.
// ---------------------------------------------------------------------------
#include "CumulusGen.slang"

RWTexture3D<float4> gOutNoise;
RWTexture3D<float2> gOutNvdf;
RWTexture3D<float> gOutSdf;
RWTexture3D<float2> gOutLight;
// (the light pass reads the NVDF and the noise; the other passes are bound something they do not write -- clouds.h)
Texture3D<float2> gInNvdf;
Texture3D<float4> gInNoise;
SamplerState gInSamp;

cbuffer CuFillCB
{
    uint3 gDim;          // the volume this dispatch writes
    uint gSliceBegin;
    uint gSliceCount;
    float gCut;          // the deck's coverage (clouds.h cut)
    float gRegVar;       // ...varied region to region
    uint gMip;           // the noise cube's level being written: that many fewer octaves
    float3 gKeyDir;      // toward the key light (the sun, or the moon at night)
    float gPad1;
};

// a texel's middle in TILE metres (y up from the deck's floor)
float3 cuTexelQ(uint3 tid, uint y)
{
    return float3((float(tid.x) + 0.5f) / float(gDim.x) * CU_TILE, (float(y) + 0.5f) / float(gDim.y) * cuDeckH(),
                  (float(tid.y) + 0.5f) / float(gDim.z) * CU_TILE);
}

[numthreads(8, 8, 1)]
void noiseMain(uint3 tid: SV_DispatchThreadID)
{
    const uint y = gSliceBegin + tid.z;
    if (tid.x >= gDim.x || tid.y >= gDim.z || tid.z >= gSliceCount || y >= gDim.y) return;
    const float3 x = (float3(float(tid.x), float(y), float(tid.y)) + 0.5f) / float3(gDim.x, gDim.y, gDim.z);
    // (level m: the m finest octaves left out -- each mip the same noise, band-limited to what its texels can hold)
    const int m = int(gMip);
    const float lw = cuWispyFbm(x * 6.0f, 6.0f, max(4 - m, 1));
    const float lb = cuBillowCube(x * 6.0f, 6.0f, max(3 - m, 1));
    // (from level 2 the HIGH channels' own lowest octave is finer than a texel: they take the low ones' value)
    gOutNoise[uint3(tid.x, y, tid.y)] = m >= 2 ? float4(lw, lw, lb, lb)
                                               : float4(lw, cuWispyFbm(x * 18.0f, 18.0f, max(3 - m, 1)), lb,
                                                        cuBillowCube(x * 18.0f, 18.0f, max(3 - m, 1)));
}

[numthreads(8, 8, 1)]
void nvdfMain(uint3 tid: SV_DispatchThreadID)
{
    const uint y = gSliceBegin + tid.z;
    if (tid.x >= gDim.x || tid.y >= gDim.z || tid.z >= gSliceCount || y >= gDim.y) return;
    const float3 q = cuTexelQ(tid, y);
    float s, base, dBound;
    const float d = cuField(q, gCut, gRegVar, s, base, dBound);
    float2 o = float2(0.0f, 0.0f);
    if (d <= s * 1.5f)
    {
        // Cumulus UpdateNVDF: the outline is where a billowy fBm passes d / scale -- the cloud reaches out to a scale
        // past its SDF wherever the billows say, and fills in toward the middle (the noise ~124 m, 4 octaves: the
        // finer ones are the detail noise's at march time)
        const float billow = cuBillowFbm(q * (33.0f / CU_TILE), 33.0f, 4);
        const float norm = d / s;
        // ...BUT NOT DOWN THROUGH THE FLAT BASE (ours): the billowed outline reaches a scale out every way, and under a
        // cumulus that hung a fuzzy skirt below its base -- seen from above, smeared comet tails
        // (the base fades over ~70 m and the billows rag its edge -- 20 m of fade cut it flat as a blade, 2026-11-17)
        const float g = (billow < norm ? 0.0f : billow * (1.0f - norm)) *
                        smoothstep(-30.0f, 40.0f, q.y - base + 40.0f * (billow - 0.5f));
        // ...and the detail type: larger billows, more billowy higher up (the wispy tops are Cumulus's)
        // (+0.6, not Cumulus's +0.3: a cumulus is billowy to its base -- the wispy bottoms are a stratus' look)
        const float b = cuBillowFbm(q * (24.0f / CU_TILE) + 7.3f, 24.0f, 3) * (q.y / cuDeckH() + 0.6f);
        o = float2(saturate(g), saturate(b));
    }
    gOutNvdf[uint3(tid.x, y, tid.y)] = o;
}

[numthreads(8, 8, 1)]
void sdfMain(uint3 tid: SV_DispatchThreadID)
{
    const uint y = gSliceBegin + tid.z;
    if (tid.x >= gDim.x || tid.y >= gDim.z || tid.z >= gSliceCount || y >= gDim.y) return;
    const float3 q = cuTexelQ(tid, y);
    float s, base, dBound;
    const float d = cuField(q, gCut, gRegVar, s, base, dBound);
    // to the cloud's OUTER REACH (its profile ends a scale past the SDF), less the texel's half diagonal so the linear
    // fetch between texels never promises more empty air than there is
    const float texel = length(float3(CU_TILE / float(gDim.x), cuDeckH() / float(gDim.y), CU_TILE / float(gDim.z)));
    // ...CAPPED (the sheets, 2026-11-17: with no cloud in reach the field is 1e9 -- infinity in half float -- and every
    // filtered fetch touching such a texel was infinite, so rays beside a cloud jumped clean through it)
    // ...AND NEVER PAST A CLOUD LEFT OUT AS OUT OF REACH (dBound -- "theres these lines in the clouds", 2026-11-17: a row of
    // texels that dropped a cloud jumped to the cap, the row below did not, and the blend between them sent near-level
    // rays clean through the clouds behind: horizontal bands 30 m apart, one per SDF row)
    gOutSdf[uint3(tid.x, y, tid.y)] = min(min(d - 1.5f * s, dBound) - texel, 1500.0f);
}

// optical depth from q along dir, through the profile (Cumulus GetOpticalDepthAlongDirection: the uprezzed density for
// the first steps, the profile after), stopping where it leaves the deck
float cuTau(float3 q, float3 dir, float perM)
{
    const float stepM = 20.0f;
    float tau = 0.0f;
    for (int i = 1; i <= 64; ++i)
    {
        const float3 p = q + dir * (float(i) * stepM);
        if (p.y < 0.0f || p.y > cuDeckH()) break;
        const float3 uvw = float3(frac(p.x / CU_TILE), p.y / cuDeckH(), frac(p.z / CU_TILE));
        const float2 nv = gInNvdf.SampleLevel(gInSamp, uvw, 0.0f);
        if (nv.x <= 0.004f) continue;
        float dens = nv.x;
        if (i <= 4) dens = cuUprez(nv.x, nv.y, gInNoise.SampleLevel(gInSamp, p / CU_NOISE_M, 0.0f)) * 1.6f;
        tau += dens * perM * stepM;
        if (tau > 8.0f) break;
    }
    return tau;
}

[numthreads(8, 8, 1)]
void lightMain(uint3 tid: SV_DispatchThreadID)
{
    const uint y = gSliceBegin + tid.z;
    if (tid.x >= gDim.x || tid.y >= gDim.z || tid.z >= gSliceCount || y >= gDim.y) return;
    const float3 q = cuTexelQ(tid, y);
    gOutLight[uint3(tid.x, y, tid.y)] = float2(cuTau(q, normalize(gKeyDir), CU_TAU_SUN), cuTau(q, float3(0.0f, 1.0f, 0.0f), CU_TAU_UP));
}
