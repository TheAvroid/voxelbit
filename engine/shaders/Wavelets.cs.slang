// ---------------------------------------------------------------------------
// Wavelets.cs.slang -- WATER SURFACE WAVELETS on the GPU (user 2026-11-27: "lets attempt another water ... find another
// library thats open ... that simulates realistic water" -> "go ahead and implement water surface wavelets").
//
// The method of Jeschke, Skrivan, Mueller-Fischer, Chentanez, Macklin and Wojtan, "Water Surface Wavelets" (SIGGRAPH
// 2018), after Tomas Skrivan's own MIT-licensed C++ (github.com/lecopivo/WaterSurfaceWavelets, (c) 2018 Tomas Skrivan --
// the notice in third-party licences). The surface is an AMPLITUDE A(x, z, theta) on a grid -- how much wave travels
// in direction theta through each cell, over one band of wavelengths -- moved along its group velocity (advect), spread
// a little between neighbouring directions (relax), reflected where it meets the shore (the land's signed distance),
// and summed into heights through a precomputed wave PROFILE (profile: the band's Gerstner waves, periodic, at time t).
// What it gives that an FFT sea cannot: waves that bounce off the real shores and islands, bend round them, and wakes
// that spread from what moves through the water. Render/wavelets.h drives it; TraceGround adds its surface (gClip42).
// ---------------------------------------------------------------------------

cbuffer WvCB
{
    float2 gOrigin;     // the grid's WORLD corner (x, z), metres
    float gCell;        // a cell, metres
    int gN;             // cells a side
    int gNth;           // directions
    float gDt;          // the step, s
    float gCg;          // the band's group speed, m/s
    float gGamma;       // the directions' diffusion this step
    float gDecay;       // the amplitude kept this step (damping)
    int gSources;       // how many of gSrc
    int2 gShift;        // (shift) cells the grid moved
    float gTime;        // (profile) the waves' time, s
    float gZetaMin;     // (profile) log2 of the band's shortest wavelength
    float gZetaMax;     // (profile) ...and longest
    float gPeriod;      // (profile) the profile's period, m
    int gProfRes;       // (profile) its samples
    int gSurfRes;       // (surface) texels a side
    float gSurfSize;    // (surface) metres a side
    int gSamples;       // (surface) directions summed
    float gGain;        // (surface) height a unit amplitude stands
    float gProfScale;   // (profile) 1 / its RMS height -- a unit amplitude in one direction is a wave of RMS 1
    float4 gSrc[8];     // the sources: world x, z, strength (amplitude a second), radius (m)
};

Texture2DArray<float> gAmpIn;
RWTexture2DArray<float> gAmpOut;
Texture2D<float> gSdf;          // the land's signed distance, metres (> 0 water), gN x gN, cell centres
RWTexture2D<float4> gProfileOut;
Texture2D<float4> gProfile;     // gProfRes x 1: (horizontal, vertical, d horizontal / dp, d vertical / dp)
RWTexture2D<float4> gSurfOut;   // (height, dh/dx, dh/dz, the amplitude there)

static const float kTau = 6.28318530718f;

float sdfAt(float2 pw)
{
    const float2 g = (pw - gOrigin) / gCell - 0.5f;
    if (any(g < 0.0f) || any(g > float(gN - 1))) return 1.0e3f;   // past the grid: open water (waves leave)
    const int2 i0 = int2(floor(g));
    const int2 i1 = min(i0 + 1, gN - 1);
    const float2 f = g - float2(i0);
    const float a = gSdf.Load(int3(i0.x, i0.y, 0)), b = gSdf.Load(int3(i1.x, i0.y, 0));
    const float c = gSdf.Load(int3(i0.x, i1.y, 0)), d = gSdf.Load(int3(i1.x, i1.y, 0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}
float2 sdfGrad(float2 pw)
{
    const float e = gCell;
    const float2 g = float2(sdfAt(pw + float2(e, 0.0f)) - sdfAt(pw - float2(e, 0.0f)), sdfAt(pw + float2(0.0f, e)) - sdfAt(pw - float2(0.0f, e)));
    const float l = length(g);
    return l > 1e-6f ? g / l : float2(1.0f, 0.0f);
}

// a node's amplitude: 0 past the grid (no ambient sea -- WaveWorks makes the wind's; this carries what moves through
// the water and what the shores send back) and on land
float node(int2 i, int t)
{
    if (any(i < 0) || any(i >= gN)) return 0.0f;
    t = (t % gNth + gNth) % gNth;
    return gAmpIn.Load(int4(i.x, i.y, t, 0));
}
// ...interpolated in x, z (among the WATER nodes only, the weights renormalised -- the reference's DomainInterpolation)
// and in theta
float ampAt(float2 pw, float theta)
{
    const float2 g = (pw - gOrigin) / gCell - 0.5f;
    const int2 i0 = int2(floor(g));
    const float2 f = g - float2(i0);
    const float tg = theta / (kTau / float(gNth)) - 0.5f;
    const int t0 = int(floor(tg));
    const float ft = tg - float(t0);
    float sum = 0.0f, wsum = 0.0f;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        const int2 o = int2(k & 1, k >> 1);
        const int2 i = i0 + o;
        const float2 pc = gOrigin + (float2(i) + 0.5f) * gCell;
        const bool inside = all(i >= 0) && all(i < gN);
        if (inside && gSdf.Load(int3(i.x, i.y, 0)) < 0.0f) continue;   // a land node: not part of the water
        const float w = (o.x ? f.x : 1.0f - f.x) * (o.y ? f.y : 1.0f - f.y);
        sum += w * lerp(node(i, t0), node(i, t0 + 1), ft);
        wsum += w;
    }
    return wsum > 1e-5f ? sum / wsum : 0.0f;
}

// ADVECT: semi-Lagrangian -- each node takes what was one step upstream along its direction; a trace that lands on the
// shore is reflected about it (position and direction both), as the reference's boundaryReflection
[numthreads(8, 8, 1)]
void advect(uint3 id : SV_DispatchThreadID)
{
    if (int(id.x) >= gN || int(id.y) >= gN || int(id.z) >= gNth) return;
    const float2 pw = gOrigin + (float2(id.xy) + 0.5f) * gCell;
    if (gSdf.Load(int3(id.xy, 0)) < 0.0f) { gAmpOut[id] = 0.0f; return; }
    const float theta = (float(id.z) + 0.5f) * kTau / float(gNth);
    float2 dir = float2(cos(theta), sin(theta));
    float2 back = pw - gCg * gDt * dir;
    float th = theta;
    const float ls = sdfAt(back);
    if (ls < 0.0f)
    {
        const float2 n = sdfGrad(back);
        back -= 2.0f * ls * n;
        const float2 r = dir - 2.0f * dot(dir, n) * n;
        th = atan2(r.y, r.x);
        if (th < 0.0f) th += kTau;
    }
    gAmpOut[id] = ampAt(back, th);
}

// RELAX: the directions spread a little (the reference's diffusion, away from the shore), the amplitude dies away
// (gDecay), and the sources pour in -- every direction alike (addPointDisturbance), a soft disc
[numthreads(8, 8, 1)]
void relax(uint3 id : SV_DispatchThreadID)
{
    if (int(id.x) >= gN || int(id.y) >= gN || int(id.z) >= gNth) return;
    const int2 i = int2(id.xy);
    const float ls = gSdf.Load(int3(i, 0));
    if (ls < 0.0f) { gAmpOut[id] = 0.0f; return; }
    const int t = int(id.z);
    float a = node(i, t);
    if (ls >= 4.0f * gCell) a = (1.0f - gGamma) * a + gGamma * 0.5f * (node(i, t + 1) + node(i, t - 1));
    a *= gDecay;
    const float2 pw = gOrigin + (float2(i) + 0.5f) * gCell;
    for (int s = 0; s < gSources; ++s)
    {
        const float2 d = pw - gSrc[s].xy;
        const float r = max(gSrc[s].w, gCell);
        a += gSrc[s].z * gDt * exp(-dot(d, d) / (r * r));
    }
    gAmpOut[id] = max(a, 0.0f);
}

// SHIFT: the grid follows the camera in whole cells -- each node takes the one gShift away; what comes in at the edge
// is still water (0)
[numthreads(8, 8, 1)]
void shift(uint3 id : SV_DispatchThreadID)
{
    if (int(id.x) >= gN || int(id.y) >= gN || int(id.z) >= gNth) return;
    gAmpOut[id] = node(int2(id.xy) + gShift, int(id.z));
}

// PROFILE: the reference's ProfileBuffer::precompute -- the band's Gerstner waves summed at time gTime, made periodic
// over gPeriod by two cubic bumps (its eq. 21)
float bump(float x) { const float a = abs(x); return a >= 1.0f ? 0.0f : x * x * (2.0f * a - 3.0f) + 1.0f; }
float4 gerstner(float phase, float k) { const float s = sin(phase), c = cos(phase); return float4(-s, c, -k * c, -k * s); }
[numthreads(64, 1, 1)]
void profile(uint3 id : SV_DispatchThreadID)
{
    if (int(id.x) >= gProfRes) return;
    const float p = float(id.x) * gPeriod / float(gProfRes);
    const int kN = 64;
    float4 sum = float4(0.0f);
    float wsum = 0.0f;
    for (int j = 0; j < kN; ++j)
    {
        const float zeta = gZetaMin + (float(j) + 0.5f) / float(kN) * (gZetaMax - gZetaMin);
        const float lambda = exp2(zeta);
        const float k = kTau / lambda;
        const float w = sqrt(9.81f * k);
        const float ph1 = k * p - w * gTime, ph2 = k * (p - gPeriod) - w * gTime;
        const float w1 = p / gPeriod, w2 = 1.0f - w1;
        // the weight: a wave's height grows with its length (the reference's waveLength x spectrum, a flat band here)
        const float wt = lambda;
        sum += wt * (bump(w1) * gerstner(ph1, k) + bump(w2) * gerstner(ph2, k));
        wsum += wt;
    }
    gProfileOut[int2(id.x, 0)] = sum / max(wsum, 1e-6f) * gProfScale;
}

float4 profileAt(float p)
{
    const float u = frac(p / gPeriod) * float(gProfRes);
    const int i0 = int(floor(u)) % gProfRes;
    const int i1 = (i0 + 1) % gProfRes;
    return lerp(gProfile.Load(int3(i0, 0, 0)), gProfile.Load(int3(i1, 0, 0)), frac(u));
}

// SURFACE: the reference's waterSurface -- every direction's amplitude there times the profile along it, summed
[numthreads(8, 8, 1)]
void surface(uint3 id : SV_DispatchThreadID)
{
    if (int(id.x) >= gSurfRes || int(id.y) >= gSurfRes) return;
    const float2 pw = gOrigin + (float2(id.xy) + 0.5f) * (gSurfSize / float(gSurfRes));
    float h = 0.0f, amp = 0.0f;
    float2 grad = float2(0.0f);
    if (sdfAt(pw) > 0.0f)
    {
        for (int s = 0; s < gSamples; ++s)
        {
            const float a = (float(s) + 0.5f) / float(gSamples) * kTau;
            const float A = ampAt(pw, a);
            if (A <= 1e-5f) continue;
            const float2 d = float2(cos(a), sin(a));
            const float4 pr = profileAt(dot(pw, d));
            h += A * pr.y;
            grad += A * pr.w * d;
            amp += A;
        }
        // (the directions add with random phases: their sum grows as the root of their count -- 1 / sqrt(n), not 1 / n,
        //  or a point's waves cancelled to a few centimetres: 0.1-0.2 m at amplitude 6, measured 2026-11-27)
        const float g = gGain * rsqrt(float(gSamples));
        h *= g, grad *= g, amp *= g;
    }
    gSurfOut[id.xy] = float4(h, grad.x, grad.y, amp);
}
