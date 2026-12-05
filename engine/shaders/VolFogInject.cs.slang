// ---------------------------------------------------------------------------
// VolFogInject.cs.slang -- ask every cell of the world volume what it can see.
//
// One thread per cell, one dispatch per cascade. For each cell: where in the
// world is it, how dense is the air there, can it see the sun, can it see the
// sky. Not how bright it looks -- see the note in VolFog.slang on why this
// stores VISIBILITY and leaves the radiance to the march.
//
// ---------------------------------------------------------------------------
// THE SHADOW RAY IS STILL THE WHOLE POINT.
//
// Everything here is bookkeeping around one question -- is this parcel of air
// lit -- and a rasteriser has to answer it with a shadow map because that is
// the only tool it owns. v2 is a path tracer with a top-level structure over
// the whole resident wood, so it can ask the geometry directly. No shadow map
// covering a 625-chunk ring, no cascade to fit, no depth bias, and the beams
// are shaped by actual needles rather than by a depth texture's resolution.
//
// WHAT IS NEW IS THAT THE ANSWER KEEPS. In the froxel version this cell was a
// different piece of air every frame, so the shadow ray was re-asked from
// scratch each time and the temporal blend was averaging answers to different
// questions. Here the cell is a fixed piece of the world: the ray is re-asked
// about the SAME air, and the blend is a genuine average rather than a smear.
// ---------------------------------------------------------------------------
#include "VolFog.slang"

RaytracingAccelerationStructure gScene;
// THE FAR TREES' OWN STRUCTURE (World's split, world.h at treePacked_): built only when they change, never
// updated -- gScene holds what moves, the ground and the trees near the eye. Every ray asks both.
RaytracingAccelerationStructure gSceneFar;
RWTexture3D<float4> gFogVol;    // R sun vis, G sky vis, B spare, A density
Texture3D<float4> gFogHistory;  // last frame's, same cascade

cbuffer VolFogCB {
    float3 gOriginWs;   // this cascade's min corner, world metres, snapped
    float gDensity;
    float3 gCellSize;
    float gHeight;
    float3 gSunDir;
    float gSkyShadow;   // how much sky reaches a cell the up ray found covered
    int3 gHistShift;    // whole-cell offset from this volume to last frame's
    uint gFrame;
    uint gAccumulate;   // 0 on the first frame and after a teleport
    float gAlpha;       // how much of THIS frame survives the blend
    float gMistY;       // the swamp's floodplain water, world y (see VolFog::setMist)
    float gMistX;       // its seam: the mist is west of here; -1e30 = no swamp
    float4 gFarHole;    // the far trees' hole (World's split): xy its middle (x, z), z its radius squared, w 1 when on

    // THE WORLD-CELL INDEX OF THIS VOLUME.S MIN CORNER.
    //
    // The jitter below is hashed on (gOriginCell + c), not on c. A volume-local
    // hash looks equivalent and is not: the origin shifts by whole cells as the
    // player walks, so a fixed parcel of air lands on a DIFFERENT local index
    // from one frame to the next and its jitter jumps. The blend then smears
    // that jump over its whole tail, which reads as the fog dragging while you
    // run -- a camera-dependent artefact in a volume that is supposed to have
    // none. Anchoring the hash to the world is what actually removes it.
    int3 gOriginCell;
    uint gHalf;         // 1: half the cells a frame, a checkerboard -- see main (was gPad2)
    float gRaysDensity; // THE FOREST AIR (V2_FOREST_RAYS, VolFog::raysDensity): per metre, under a canopy; 0 = off
};

// THE FOREST AIR FOR THE SUNBEAMS (V2_FOREST_RAYS, user 2026-12-04: "how can we get these kind of sun rays in
// voxelbit?" -> water.bat). The world's haze is a datum at y = 0 (fogDensityAt), so on a map 400-800 m up it is next to
// nothing and no shaft has air to show in. This is a second medium, in the NEAR cascade only, measured from where the
// player is rather than from sea level:
//   - UNDER A CANOPY only. B (spare until now) holds how covered the cell is: one ray a frame up a random direction in a
//     50-degree cone round straight up, 40 m, its hit blended over frames like everything else here -- a hemisphere
//     average for one ray. A gap in the leaves is still mostly covered round it, so the shaft keeps its air; the open
//     lake shore is not, so it stays clear.
//   - FADED OUT toward the cascade's sides and top, so the fine box never shows as an edge against the coarse one.
float raysExtra(int3 c, float cover)
{
    if (gRaysDensity <= 0.0f) return 0.0f;
    const float3 q = (float3(c) + 0.5f) / float3(kFogCellsX, kFogCellsY, kFogCellsZ) * 2.0f - 1.0f;   // -1..1 across the box
    const float side = 1.0f - smoothstep(0.55f, 0.95f, max(abs(q.x), abs(q.z)));
    const float top = 1.0f - smoothstep(0.50f, 0.95f, q.y);
    return gRaysDensity * smoothstep(0.30f, 0.75f, cover) * side * top;
}
float3 raysConeDir(int3 c, uint frame)   // a random direction within 50 degrees of straight up, new each frame
{
    uint h = uint(c.x) * 2654435761u ^ uint(c.y) * 2246822519u ^ uint(c.z) * 3266489917u ^ (frame * 668265263u);
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    const float u1 = float(h & 0xFFFFu) / 65536.0f, u2 = float(h >> 16) / 65536.0f;
    const float cosMax = 0.6428f;   // cos 50
    const float ct = 1.0f - u1 * (1.0f - cosMax), st = sqrt(max(0.0f, 1.0f - ct * ct)), ph = 6.2831853f * u2;
    return float3(st * cos(ph), ct, st * sin(ph));
}

// A cheap per-cell hash, moved every frame.
//
// The jitter is what turns a hard yes/no shadow ray into a soft edge: the
// sample wanders inside its own cell, the blend averages several frames of it,
// and a binary answer arrives as a gradient. The froxel version needed the same
// trick to hide slice banding; here it is buying penumbra instead.
float3 fogCellJitter(int3 c, uint frame)
{
    uint h = uint(c.x) * 73856093u ^ uint(c.y) * 19349663u ^ uint(c.z) * 83492791u;
    h ^= frame * 0x9E3779B9u;
    float3 o;
    h ^= h >> 16; h *= 0x85EBCA6Bu; o.x = float(h & 0xFFFFu) / 65536.0f - 0.5f;
    h ^= h >> 13; h *= 0xC2B2AE35u; o.y = float(h & 0xFFFFu) / 65536.0f - 0.5f;
    h ^= h >> 16; h *= 0x27D4EB2Fu; o.z = float(h & 0xFFFFu) / 65536.0f - 0.5f;
    return o;
}

// THE FAR TREES' HOLE (World's split, world.h at treePacked_): gSceneFar holds every tree standing straight; within the
// upright cylinder `hole` (xy its middle in x, z; z its radius squared; w 1 when there is one) the trees are gScene's
// own swaying copies instead, so a ray asks gSceneFar only along its parts OUTSIDE the cylinder: none, one or two
// spans of [tmin, tmax], nearest first.
int farSpans(float4 hole, float3 o, float3 d, float tmin, float tmax, out float2 s0, out float2 s1)
{
    s0 = float2(tmin, tmax);
    s1 = s0;
    if (tmax <= tmin) return 0;
    if (hole.w < 0.5f) return 1;
    const float2 oc = o.xz - hole.xy;
    const float a = dot(d.xz, d.xz), b = dot(oc, d.xz), c = dot(oc, oc) - hole.z;
    if (a < 1e-12f) return c < 0.0f ? 0 : 1;   // (straight up or down: inside it all the way, or never)
    const float disc = b * b - a * c;
    if (disc <= 0.0f) return 1;
    const float sq = sqrt(disc);
    const float t0 = (-b - sq) / a, t1 = (-b + sq) / a;
    int n = 0;
    if (t0 > tmin)
    {
        s0 = float2(tmin, min(t0, tmax));
        n = 1;
    }
    if (t1 < tmax)
    {
        const float2 s = float2(max(t1, tmin), tmax);
        if (n == 0) s0 = s;
        else s1 = s;
        ++n;
    }
    return n;
}
bool fogOccluded(float3 origin, float3 dir, float tmax)
{
    RayDesc r;
    r.Origin = origin;
    r.Direction = dir;
    r.TMin = 0.05f;
    r.TMax = tmax;
    // ANY-HIT, NOT CLOSEST-HIT. Nothing here needs to know WHAT occluded the
    // light, only whether anything did, so the query may stop at the first hit
    // -- which for a canopy is the difference between traversing to the ground
    // and stopping at the first needle.
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_CULL_NON_OPAQUE> q;
    q.TraceRayInline(gScene, RAY_FLAG_NONE, 0xFFu & ~MASK_HELD & ~MASK_BACKDROP & ~MASK_CAMONLY, r);   // (not the camera's tool -- see traceOccluded)
    q.Proceed();
    if (q.CommittedStatus() != COMMITTED_NOTHING) return true;
    // ...and the far trees (gSceneFar), along the ray's spans outside their hole
    float2 s0, s1;
    const int n = farSpans(gFarHole, origin, dir, r.TMin, r.TMax, s0, s1);
    for (int i = 0; i < n; ++i)
    {
        RayDesc fr = r;
        fr.TMin = i == 0 ? s0.x : s1.x;
        fr.TMax = i == 0 ? s0.y : s1.y;
        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_CULL_NON_OPAQUE> qf;
        qf.TraceRayInline(gSceneFar, RAY_FLAG_NONE, 0xFFu & ~MASK_HELD & ~MASK_BACKDROP & ~MASK_CAMONLY, fr);
        qf.Proceed();
        if (qf.CommittedStatus() != COMMITTED_NOTHING) return true;
    }
    return false;
}

[numthreads(4, 4, 4)]
void main(uint3 tid: SV_DispatchThreadID)
{
    if (tid.x >= uint(kFogCellsX) || tid.y >= uint(kFogCellsY) || tid.z >= uint(kFogCellsZ))
        return;
    const int3 c = int3(tid);

    const float3 jit = fogCellJitter(gOriginCell + c, gFrame);
    const float3 p = gOriginWs + (float3(c) + 0.5f + jit) * gCellSize;

    float density = fogDensityAt(p, gDensity, gHeight);
    // -- SWAMP MIST (user 2026-09-29: "make edits to the swamp to make it seem
    //    more swampy") -- a ground mist lying on the water: thick at the
    //    waterline, an e-fold every kMistH metres above it, faded in over the
    //    400 m at the swamp's seam as its blackwater is. The haze above is a
    //    datum at y = 0 and is nothing up here; this sits on the swamp itself.
    if (gMistX > -1.0e29f) {
        // 25% thinner (user 2026-09-29: "lower the the fog in the swamp by 25%"): 0.010 -> 0.0075
        const float kMist = 0.0075f, kMistH = 3.0f;
        const float w = saturate((gMistX + 200.0f - p.x) / 400.0f);
        density += w * kMist * exp(-max(0.0f, p.y - gMistY) / kMistH);
    }
    if (density <= 0.0f && gRaysDensity <= 0.0f) {
        gFogVol[c] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    // -- HALF THE CELLS A FRAME (V2_FOG_HALF, see volfog.h) -------------------
    // The other colour of a WORLD-anchored checkerboard keeps last frame's answer and
    // only takes this frame's density. A cell with no history (the volume's leading edge,
    // a teleport) is always traced.
    const int3 hc = c + gHistShift;
    const bool haveHist = gAccumulate != 0 && all(hc >= int3(0, 0, 0)) &&
                          hc.x < kFogCellsX && hc.y < kFogCellsY && hc.z < kFogCellsZ;
    if (gHalf != 0u && haveHist)
    {
        const int3 w = gOriginCell + c;
        if (((w.x + w.y + w.z + int(gFrame)) & 1) != 0)
        {
            const float4 hv = gFogHistory[hc];
            gFogVol[c] = float4(hv.r, hv.g, hv.b, density + raysExtra(c, hv.b));
            return;
        }
    }

    const float sunVis = fogOccluded(p, gSunDir, 4000.0f) ? 0.0f : 1.0f;

    // Straight up, and only far enough to clear the tallest pine. A proxy for
    // the hemisphere rather than an integral of it -- affordable where the
    // integral is not, and up is the direction that separates a clearing from a
    // canopy. NOT ZERO when covered: the dome is not a point source and light
    // reaches shadowed air by paths this one ray never tested.
    const float skyVis = fogOccluded(p, float3(0.0f, 1.0f, 0.0f), 60.0f) ? gSkyShadow : 1.0f;

    // (the canopy's cover, B -- only asked when the forest air is on: one ray, see raysExtra)
    const float covered = gRaysDensity > 0.0f && fogOccluded(p, raysConeDir(gOriginCell + c, gFrame), 40.0f) ? 1.0f : 0.0f;
    float4 result = float4(sunVis, skyVis, covered, density);

    // -- temporal blend, by whole cells --------------------------------------
    //
    // THE ENTIRE REPROJECTION. Both volumes are snapped to the same lattice, so
    // last frame's copy of this cell is at a fixed integer offset -- no matrix,
    // no perspective divide, no filtering, and no way to land between texels
    // and blend two different parcels of air together. A cell either has
    // history or has walked off the edge of last frame's volume, and the edge
    // is the only case there is.
    if (gAccumulate != 0) {
        const int3 h = c + gHistShift;
        if (all(h >= int3(0, 0, 0)) &&
            h.x < kFogCellsX && h.y < kFogCellsY && h.z < kFogCellsZ) {
            result = lerp(gFogHistory[h], result, gAlpha);
        }
    }
    // (with the forest air on, the density is this frame's from the blended cover -- off, A is blended as it always was)
    if (gRaysDensity > 0.0f) result.a = density + raysExtra(c, result.b);

    gFogVol[c] = result;
}
