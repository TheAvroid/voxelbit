// ---------------------------------------------------------------------------------------------------------------------
// RippleSim.cs.slang -- THE POND'S OWN RIPPLES (render/ripplesim.h), Crest's dynamic waves on our smooth water.
//
// (user 2026-11-28: "find me another high quality water library. I want to completely rethink what we do for water. We're
// going for realism" -> Crest (wave-harmonic/crest, MIT) -> "go ahead on its own water.bat file. simulate a pond".)
//
// Crest's "dynamic waves" are a damped 2D wave equation run on a window of the water round the camera, the result added
// to the FFT's surface: anything that moves through the water -- a leg wading, a body swimming, a stone, a fish taking a fly
// -- pushes the height there, and the rings run out at the waves' speed, fade and reflect. This is that, one 51 m window
// of 10 cm cells (the game's voxel) round the player:
//
//   TOROIDAL: texel i holds the world cell w = i (mod N) -- the window's corner c0 moves in whole cells with the player and
//   nothing is copied; a texel whose world cell is new to the window (w != its cell under last frame's corner) starts
//   at rest. Its neighbours wrap the same way; one outside the window counts as still water.
//   STATE: (h, v) -- the height over the FFT's surface (m) and its rate (m/s), ping-ponged between two textures.
//   THE STEP (semi-implicit Euler): v += c^2 lap(h) dt; v *= damp; h += v dt. c = the ripples' speed (0.6 m/s: a 0.3-0.5 m
//   ripple's, between the capillary and the gravity waves'), damp = exp(-dt / tau). A SPONGE at the window's edge
//   (the last kSponge cells) takes the rings out instead of wrapping them round.
//   THE PUSHES (gDrop): xy world, z radius (m), w the height added this step (m) under a Gaussian -- once a frame.
//   THE OUTPUT (resolve): (h, dh/dx, dh/dz, 0), what TraceGround's rippleEta reads.
// ---------------------------------------------------------------------------------------------------------------------

cbuffer RippleCB
{
    int2 gC0;          // the window's corner cell (world cells of gCell metres) this frame
    int2 gC0Prev;      // ...and last step's -- a texel whose world cell changed starts at rest
    float gDt;         // the step (s)
    float gSpeed2;     // c^2 (m^2/s^2)
    float gDamp;       // v kept a step
    float gCell;       // m a cell
    uint gN;           // cells a side
    uint gDrops;       // pushes this step
    uint gSponge;      // the edge's cells that settle to rest
    float gPad;
    float4 gDrop[16];  // the pushes: world x, z, radius (m), height (m)
};

Texture2D<float2> gRipIn;
RWTexture2D<float2> gRipOut;
RWTexture2D<float4> gRipRes;

// the world cell texel i holds when the window's corner is c0 (each axis: the one cell in [c0, c0 + N) congruent to i)
int2 ripWorld(int2 i, int2 c0)
{
    const int n = int(gN);
    return c0 + (((i - c0) % n) + n) % n;
}
int2 ripTexel(int2 w)
{
    const int n = int(gN);
    return ((w % n) + n) % n;
}
// the state at world cell w: still water outside the window, and a texel new to it this step is still
float2 ripAt(int2 w)
{
    if (any(w < gC0) || any(w >= gC0 + int(gN)))
        return float2(0.0f, 0.0f);
    const int2 t = ripTexel(w);
    if (any(ripWorld(t, gC0Prev) != w))
        return float2(0.0f, 0.0f);
    return gRipIn[t];
}

[numthreads(16, 16, 1)]
void rippleStep(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gN || id.y >= gN)
        return;
    const int2 i = int2(id.xy);
    const int2 w = ripWorld(i, gC0);
    float2 s = ripAt(w);
    const float hL = ripAt(w + int2(-1, 0)).x, hR = ripAt(w + int2(1, 0)).x;
    const float hD = ripAt(w + int2(0, -1)).x, hU = ripAt(w + int2(0, 1)).x;
    const float lap = (hL + hR + hD + hU - 4.0f * s.x) / (gCell * gCell);
    float v = (s.y + gSpeed2 * lap * gDt) * gDamp;
    float h = s.x + v * gDt;
    // THE PUSHES: the height added under each one's Gaussian (its rate left alone -- the rings come from the bump)
    const float2 pw = (float2(w) + 0.5f) * gCell;
    for (uint k = 0; k < gDrops; ++k)
    {
        const float4 d = gDrop[k];
        const float2 e = pw - d.xy;
        const float r2 = max(d.z * d.z, 1e-4f);
        const float q = dot(e, e) / r2;
        if (q < 9.0f)
            h += d.w * exp(-q);
    }
    // THE SPONGE: the window's last cells settle to rest -- a ring leaves the window instead of wrapping round
    const int2 fromLo = w - gC0, fromHi = gC0 + int(gN) - 1 - w;
    const int edge = min(min(fromLo.x, fromLo.y), min(fromHi.x, fromHi.y));
    if (edge < int(gSponge))
    {
        const float k = float(edge) / float(max(gSponge, 1u));
        const float keep = lerp(0.85f, 1.0f, k * k);
        h *= keep;
        v *= keep;
    }
    gRipOut[i] = float2(clamp(h, -0.5f, 0.5f), clamp(v, -4.0f, 4.0f));
}

[numthreads(16, 16, 1)]
void rippleResolve(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= gN || id.y >= gN)
        return;
    const int2 i = int2(id.xy);
    const int2 w = ripWorld(i, gC0);
    const float h = ripAt(w).x;
    const float dx = (ripAt(w + int2(1, 0)).x - ripAt(w + int2(-1, 0)).x) / (2.0f * gCell);
    const float dz = (ripAt(w + int2(0, 1)).x - ripAt(w + int2(0, -1)).x) / (2.0f * gCell);
    gRipRes[i] = float4(h, dx, dz, 0.0f);
}
