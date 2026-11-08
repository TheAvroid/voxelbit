// ---------------------------------------------------------------------------
// FsrPrefilter.cs.slang -- THE GRAIN TAKEN OUT BEFORE AMD FSR (2026-11-07, the RX 7600 version: render/fsr.h).
//
// FSR is an upscaler, not a denoiser, and this path tracer hands it one random path a pixel. Ray Reconstruction eats
// that; FSR passed it through (first look on the 4070: speckle on everything). So on the FSR route only, a few
// passes of an edge-avoiding a-trous filter run over the traced frame first.
//
// WHY THIS ONE DOES NOT TURN THE CANOPY TO FELT (the failure every spatial denoiser here had -- memory "failed"):
//   * it filters LIGHT, not the picture. Pass 0 divides the albedo out (the needles' colours are exact, from the
//     material lookup), the last pass multiplies it back -- the voxels' colour never goes through the blur.
//   * it only mixes pixels on the SAME PLANE. A voxel world is flat faces: the neighbour must have the same face
//     normal AND sit on the centre's plane (view-space point-to-plane distance, a few millimetres a metre away). Two
//     needles a voxel apart are on different planes and never blend; a lit ground or a cabin wall smooths freely.
//   * the sky (depth 1) and anything without a surface is left exactly as traced.
// Pass 0 (gFirst) only divides the albedo out and clamps fireflies against the same-plane 3x3 mean -- or one sunlit
// path would bloom into a blob; then one dispatch per a-trous step, 1, 2, 4 ... (B3 spline 5x5 taps, Dammertz et al.
// 2010), the last (gLast) multiplying the albedo back.
// ---------------------------------------------------------------------------
#include "Shared.slang"

Texture2D<float4> gIn;          // pass 0: the traced colour; later passes: the previous pass's irradiance
Texture2D<float4> gAlbedo;      // diffuse albedo (the tracer's guide)
Texture2D<float4> gSpecAlbedo;  // specular albedo (the tracer's guide)
Texture2D<float4> gNormRough;   // world normal in xyz
Texture2D<float> gDepth;        // NDC depth, 1 = sky
RWTexture2D<float4> gOut;

cbuffer gPrefilterCB
{
    uint2 gDim;
    int gStep;        // 1, 2, 4 ...
    uint gFirst;      // divide the albedo out, clamp fireflies
    uint gLast;       // multiply it back
    float gNear;
    float gFar;
    float gPlaneTol;  // plane distance tolerance as a fraction of the distance (0.004)
    float3 gCamU;
    float gHalfW;
    float3 gCamV;
    float gHalfH;
    float3 gCamW;
    float gNormalPow; // normal agreement exponent (64)
};

float viewZ(float d)
{
    // inverse of ndcDepth (TraceSurface.slang): d = f/(f-n) * (1 - n/z)
    return gNear * gFar / max(1e-6f, gFar - d * (gFar - gNear));
}

float3 viewPos(int2 p, float z)
{
    const float nx = (2.0f * (float(p.x) + 0.5f) / float(gDim.x) - 1.0f) * gHalfW;
    const float ny = (1.0f - 2.0f * (float(p.y) + 0.5f) / float(gDim.y)) * gHalfH;
    return float3(nx, ny, 1.0f) * z;
}

float3 viewNormal(float3 n)
{
    return float3(dot(n, gCamU), dot(n, gCamV), dot(n, gCamW));
}

float3 divisor(int2 p)
{
    const float3 a = gAlbedo[p].xyz + gSpecAlbedo[p].xyz;
    return max(a, float3(0.02f, 0.02f, 0.02f));
}

float luma(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

[numthreads(8, 8, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    if (tid.x >= gDim.x || tid.y >= gDim.y)
        return;
    const int2 pix = int2(tid.xy);
    const float dC = gDepth[pix];
    const float4 inC = gIn[pix];

    // the sky and anything with no surface: as traced, untouched by every pass
    if (dC >= 1.0f)
    {
        gOut[pix] = inC;
        return;
    }

    const float zC = viewZ(dC);
    const float3 pC = viewPos(pix, zC);
    const float3 nWC = gNormRough[pix].xyz;
    const float3 nC = viewNormal(nWC);
    const float tol = gPlaneTol * zC + 0.002f;

    float3 centre = gFirst != 0 ? inC.xyz / divisor(pix) : inC.xyz;

    // SAME-PLANE WEIGHT of a neighbour -- normal agreement times a gaussian in point-to-plane distance
    // (the neighbour's own sky pixels give 0)
    float wGeom;

    // -- pass 0: the fireflies, clamped against the same-plane 3x3 mean -------
    if (gFirst != 0)
    {
        float3 sum = 0.0f;
        float ws = 0.0f;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
            {
                if (x == 0 && y == 0)
                    continue;
                const int2 q = clamp(pix + int2(x, y), int2(0, 0), int2(gDim) - 1);
                const float dQ = gDepth[q];
                if (dQ >= 1.0f)
                    continue;
                const float3 nQ = gNormRough[q].xyz;
                if (dot(nQ, nWC) < 0.9f)
                    continue;
                const float3 pQ = viewPos(q, viewZ(dQ));
                if (abs(dot(nC, pQ - pC)) > 2.0f * tol)
                    continue;
                sum += gIn[q].xyz / divisor(q);
                ws += 1.0f;
            }
        if (ws > 0.0f)
        {
            const float mean = luma(sum / ws);
            const float lc = luma(centre);
            const float cap = 8.0f * mean + 0.05f;
            if (lc > cap)
                centre *= cap / lc;
        }
        // pass 0 is ONLY this -- so no neighbour's firefly is spread before it was clamped
        gOut[pix] = float4(centre, inC.w);
        return;
    }

    // -- the a-trous step ----------------------------------------------------
    const float kH[3] = { 3.0f / 8.0f, 1.0f / 4.0f, 1.0f / 16.0f };
    float3 acc = centre * (kH[0] * kH[0]);
    float wAcc = kH[0] * kH[0];
    for (int j = -2; j <= 2; ++j)
        for (int i = -2; i <= 2; ++i)
        {
            if (i == 0 && j == 0)
                continue;
            const int2 q = pix + int2(i, j) * gStep;
            if (any(q < int2(0, 0)) || any(q >= int2(gDim)))
                continue;
            const float dQ = gDepth[q];
            if (dQ >= 1.0f)
                continue;
            const float3 nQ = gNormRough[q].xyz;
            const float wn = pow(saturate(dot(nQ, nWC)), gNormalPow);
            if (wn < 1e-3f)
                continue;
            const float3 pQ = viewPos(q, viewZ(dQ));
            const float pd = dot(nC, pQ - pC) / tol;
            const float wp = exp(-pd * pd);
            wGeom = wn * wp;
            if (wGeom < 1e-3f)
                continue;
            const float3 v = gIn[q].xyz;
            const float w = kH[abs(i)] * kH[abs(j)] * wGeom;
            acc += v * w;
            wAcc += w;
        }
    float3 outC = acc / wAcc;
    if (gLast != 0)
        outC *= divisor(pix);
    gOut[pix] = float4(outC, inC.w);
}
