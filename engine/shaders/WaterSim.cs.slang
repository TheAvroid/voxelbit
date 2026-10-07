// ---------------------------------------------------------------------------
// WaterSim.cs.slang -- the lake as real water: a column simulation, two passes.
//
// (2026-10-06, user: "the problem with the current water is that its flat, with
// waves built on top of it" -- then yes to a one-lake prototype.)
//
// Every 10 cm column holds a DEPTH of water over its bed, and water moves
// between neighbours down the difference in their surfaces -- the "virtual
// pipes" model (Mei, Decaudin and Hu 2007). So the surface is not a still line
// with a pattern drawn on it: crests are water that has piled up, troughs are
// water that has left, a disturbance spreads as rings, and the rings bounce off
// the shore and bunch up in the shallows. See render/watersim.h.
//
//   flux  -- each column's outflow through its four pipes, from the surface
//            difference, never more than the water it holds
//   depth -- each column's depth from what flowed in and out; the frame's
//            disturbances added; the border eased back to rest
//
// THE PIPE IS AS DEEP AS THE WATER (capped at gHmax), so a wave runs at
// sqrt(g h): ~2.2 m/s in open water, slower as the beach shoals -- which is
// what makes waves steepen and crowd toward the shore.
// ---------------------------------------------------------------------------

Texture2D<float> gSimBed;     // bed surface, metres
Texture2D<float> gSimRest;    // the still depth, metres -- what the border eases back to
RWTexture2D<float> gSimDepthRW;
RWTexture2D<float4> gSimFlux; // outflow m^3/s through -x, +x, -z, +z
// THE WIND'S WAVES, as a force: the spectrum's dh/dt (w) in its two tiles --
// render/waterwaves.h. The lake is PUSHED by them rather than painted with them.
Texture2D<float4> gWaveTex0;
Texture2D<float4> gWaveTex1;
SamplerState gWaveSamp;

cbuffer SimCB
{
    uint gRes;        // columns a side
    float gDt;        // seconds this substep
    float gCell;      // metres a column
    float gHmax;      // the deepest a pipe counts, metres
    float gDamp;      // flux kept per substep
    uint gSources;    // disturbances this substep
    float gSponge;    // border width, columns
    uint gApply;      // 1 on the substep that applies the disturbances
    float2 gOrigin;   // the square's corner, world metres
    float gForce;     // how hard the wind's waves push the water (0 = not at all)
    float gTile0;     // the wave tiles' sides, metres
    float gTile1;
    float3 gPad;
    float4 gSrc[8];   // x, z (columns, in the grid), radius (columns), metres of water moved
};

static const float kG = 9.8f;

bool inGrid(int2 c) { return c.x >= 0 && c.y >= 0 && c.x < int(gRes) && c.y < int(gRes); }

[numthreads(16, 16, 1)]
void flux(uint3 id: SV_DispatchThreadID)
{
    const int2 c = int2(id.xy);
    if (!inGrid(c)) return;
    const float d = gSimDepthRW[c];
    const float s = gSimBed[c] + d;
    float4 f = gSimFlux[c] * gDamp;
    const int2 nb[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        const int2 n = c + nb[k];
        if (!inGrid(n)) { f[k] = 0.0f; continue; }
        const float dn = gSimDepthRW[n];
        const float dh = s - (gSimBed[n] + dn);
        const float pipe = gCell * min(0.5f * (d + dn), gHmax);   // the cross-section the water has
        f[k] = max(0.0f, f[k] + gDt * kG * pipe * dh / gCell);
    }
    // NEVER MORE OUT THAN THERE IS: scaled so a column cannot go below empty
    const float out = (f.x + f.y + f.z + f.w) * gDt;
    const float have = d * gCell * gCell;
    if (out > have) f *= have / max(out, 1e-12f);
    gSimFlux[c] = f;
}

[numthreads(16, 16, 1)]
void depth(uint3 id: SV_DispatchThreadID)
{
    const int2 c = int2(id.xy);
    if (!inGrid(c)) return;
    const float4 f = gSimFlux[c];
    float inflow = 0.0f;
    if (c.x > 0) inflow += gSimFlux[c + int2(-1, 0)].y;
    if (c.x < int(gRes) - 1) inflow += gSimFlux[c + int2(1, 0)].x;
    if (c.y > 0) inflow += gSimFlux[c + int2(0, -1)].w;
    if (c.y < int(gRes) - 1) inflow += gSimFlux[c + int2(0, 1)].z;
    float d = gSimDepthRW[c] + gDt * (inflow - (f.x + f.y + f.z + f.w)) / (gCell * gCell);

    // THE WIND PUSHES THE WATER: the spectrum's rise and fall, fed in as a
    // rate, where there is water to move (fading out over the first half metre
    // of depth -- a beach has no swell to push). The lake carries the waves
    // from here: they run at its speed, bounce off its shore, crowd in its
    // shallows, and meet whatever else is in it.
    if (gForce > 0.0f && gSimRest[c] > 0.0f)
    {
        const float2 w = gOrigin + (float2(c) + 0.5f) * gCell;
        const float rate = gWaveTex0.SampleLevel(gWaveSamp, w / gTile0, 0.0f).w +
                           gWaveTex1.SampleLevel(gWaveSamp, w / gTile1, 0.0f).w;
        d += gDt * gForce * rate * saturate(d * 2.0f);
    }

    // THE FRAME'S DISTURBANCES, once a frame: a dip with a ring round it that
    // holds the same water (the two Gaussians' volumes cancel), so a stone or a
    // stride pushes water aside rather than making or losing any. Only where
    // there is water already -- a stride on the beach moves sand, not lake.
    if (gApply != 0u && gSimRest[c] > 0.0f)
    {
        const float2 p = float2(c) + 0.5f;
        for (uint i = 0; i < gSources; ++i)
        {
            const float4 s = gSrc[i];
            const float r = length(p - s.xy) / max(s.z, 0.5f);
            d -= s.w * (exp(-r * r) - 0.25f * exp(-0.25f * r * r));
        }
    }

    // THE BORDER SETTLES BACK TO REST, so a wave leaving the grid fades rather
    // than bouncing off a wall nobody can see
    const int edge = min(min(c.x, c.y), min(int(gRes) - 1 - c.x, int(gRes) - 1 - c.y));
    if (float(edge) < gSponge)
        d = lerp(d, gSimRest[c], 0.12f * (1.0f - float(edge) / gSponge));
    gSimDepthRW[c] = max(d, 0.0f);
}
