// WaveWorksAdapt.cs.slang -- one NVIDIA WaveWorks 2 cascade into render/oceanfft.h's layout (see render/waveworks.h).
//
// WaveWorks' displacement is z-up: .xy the lean across its sea plane (our x, z), .z the height. Ours (OceanFFT's
// assemble): out0 = (lean x, height, lean z, foam), out1 = (dh/dx, dh/dz, the Jacobian, 0). The tile is the cascade's
// own (1 / its UV scale), so texel (i, j) of ours is WaveWorks' uv ((i, j) + 0.5) / N + its offset -- the same point.
// Slopes and the Jacobian by central differences over one of our texels; foam as our FFT makes it: where the surface
// folds (J under gFoamAt) it is made, and it fades slowly.

Texture2DArray<float4> gWWDisp;
Texture2DArray<float4> gWWGrad;   // its gradients -- and its FOAM energy in channel gFoamChan
SamplerState gWWSamp;
RWTexture2D<float4> gOut0;
RWTexture2D<float4> gOut1;

cbuffer CB
{
    uint gSlice;      // the WaveWorks cascade
    uint gN;          // our texels a side
    float gUVOffset;  // its UV offset
    float gTexelM;    // metres a texel of ours
    float gFoamDecay; // foam kept a frame
    float gFoamGain;  // foam made per unit of fold
    float gFoamAt;    // the Jacobian below which a crest makes foam
    int gFoamChan;    // WaveWorks' foam: the gradients' channel holding it (-1: none -- our fold rule alone)
    float gFoamScale; // ...and how much of it is white
};

float3 wwAt(float2 uv)
{
    const float4 d = gWWDisp.SampleLevel(gWWSamp, float3(uv + gUVOffset, float(gSlice)), 0.0f);
    return float3(d.x, d.z, d.y);   // (lean x, height, lean z) -- ours
}

[numthreads(8, 8, 1)]
void adapt(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gN || id.y >= gN) return;
    const float du = 1.0f / float(gN);
    const float2 uv = (float2(id.xy) + 0.5f) * du;
    const float3 c = wwAt(uv);
    const float3 xp = wwAt(uv + float2(du, 0.0f)), xm = wwAt(uv - float2(du, 0.0f));
    const float3 zp = wwAt(uv + float2(0.0f, du)), zm = wwAt(uv - float2(0.0f, du));
    const float inv2 = 0.5f / max(gTexelM, 1e-4f);
    const float3 ddx = (xp - xm) * inv2, ddz = (zp - zm) * inv2;
    // the Jacobian of the lean: 1 flat, under 1 bunching, under 0 folding over
    const float J = (1.0f + ddx.x) * (1.0f + ddz.z) - ddz.x * ddx.z;
    const float made = saturate((gFoamAt - J) * gFoamGain);
    float foam = max(gOut0[id.xy].w * gFoamDecay, made);
    // ...WAVEWORKS' OWN FOAM: the turbulent energy its foam simulation makes at the crests, spreads, dissipates and fades
    // -- the streaks and patches a breaking sea leaves behind it, not only the crest that broke
    if (gFoamChan >= 0)
    {
        const float4 g = gWWGrad.SampleLevel(gWWSamp, float3(uv + gUVOffset, float(gSlice)), 0.0f);
        const float e = gFoamChan == 0 ? g.x : gFoamChan == 1 ? g.y : gFoamChan == 2 ? g.z : g.w;
        // (only its high-energy part -- mean ~0.01, crests to ~0.15 (probed): the streaks behind the breakers, not the sea)
        foam = max(foam, saturate((e - 0.035f) * gFoamScale));
    }
    gOut0[id.xy] = float4(c.x, c.y, c.z, foam);
    gOut1[id.xy] = float4(ddx.y, ddz.y, J, 0.0f);
}
