// ---------------------------------------------------------------------------
// WaterWaves.cs.slang -- one tile of the wave spectrum: height and slope.
//
// (2026-10-06, user: "I want to look into more realistic water movements.
// right now its just the same wave function repeated ... The most important
// thing is that the water stays on the voxel grid".)
//
// Every texel is the sum of the tile's components -- kWaveComps cosines, each
// a wave on the tile's own lattice (so the tile wraps without a seam), its
// amplitude set by the wind on the CPU and its phase for THIS instant handed
// over already reduced to [0, 2pi). Nothing here keeps a clock: a float clock
// a few hours old loses the phase of the shortest waves, and the CPU works the
// phase in double. See render/waterwaves.h for the spectrum.
//
// Out: x height (m), y dh/dx, z dh/dz. The march floors the height to whole
// voxels -- the grid is TraceWater.slang's business, not this file's.
// ---------------------------------------------------------------------------

RWTexture2D<float4> gWaveOut;
// kx, kz (rad/m), amplitude (m), phase now (rad) -- gCount of them
StructuredBuffer<float4> gWaveComps;

cbuffer WaveCB
{
    uint gCount;     // components in this tile
    uint gFirst;     // where they start in gWaveComps
    uint gRes;       // texels a side
    float gTexel;    // metres a texel
    float gSpeed;    // the dispersion factor: omega = gSpeed sqrt(g k)
};

[numthreads(16, 16, 1)]
void main(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= gRes || id.y >= gRes) return;
    // THE TEXEL'S CENTRE, the point bilinear sampling treats this value as
    const float2 p = (float2(id.xy) + 0.5f) * gTexel;
    float h = 0.0f, dx = 0.0f, dz = 0.0f, dt = 0.0f;
    for (uint i = 0; i < gCount; ++i)
    {
        const float4 c = gWaveComps[gFirst + i];
        float s, co;
        sincos(c.x * p.x + c.y * p.y + c.w, s, co);
        h += c.z * co;
        // dh/dt: what the simulated lake is driven by (shaders/WaterSim.cs.slang)
        dt += c.z * gSpeed * sqrt(9.8f * length(c.xy)) * s;
        dx -= c.z * c.x * s;
        dz -= c.z * c.y * s;
    }
    gWaveOut[id.xy] = float4(h, dx, dz, dt);
}
