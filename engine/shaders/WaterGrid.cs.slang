// ---------------------------------------------------------------------------
// WaterGrid.cs.slang -- the water as a field of voxel columns (water v3).
//
// (2026-10-06, user: "voxelize the sea of thieves water to the 10cm format".)
//
// Three nested levels round the eye, kGridRes columns a side each:
//   0: 10 cm columns, 102 m     1: 40 cm, 410 m     2: 1.6 m, 1.6 km
// Every frame `surface` writes each column's water TOP: its still line plus
// the ocean (shaders/OceanFFT.cs.slang) found where it LEANS to -- the choppy
// lean is undone by a fixed-point search, so a crest that leans over a column
// is that column's height -- scaled for the place (the open Gulf full, lakes a
// third, the swamp near still) and for shoaling water, then FLOORED TO 10 CM:
// the grid the terrain stands on, at every level. A trough that would reach
// the bed leaves the column dry. `maxDown` builds the max pyramid the tracer
// skips across (TraceWater.slang, traceWaterGrid).
//
// WATER v4 (2026-10-06): where the wave model runs (render/surfsim.h, a
// Boussinesq square round the eye), level 0 takes ITS surface instead -- the
// waves that shoal, break and run up the sand -- and a dry column the swash
// reaches holds water too. Its foam is written per column for the tracer.
//
// WATER v5 (2026-10-06, user: "In the ocean I want high waves that people surf.
// and little waves that resemble the big crest waves. I want crest waves in the
// ocean and still water in ponds and lakes."): the open sea's columns are SURF
// -- sets of swell that shoal, break at 0.78 of the depth, throw a lip over a
// barrel, collapse into whitewater and run up the sand (surfAt, below; the
// time-to-shore field from render/surfwaves.h). Level 0 keeps the barrel as a
// second slab of water over air (gGridLipOut); the coarser levels fill it.
// Lakes, ponds and the swamp are held still.
// ---------------------------------------------------------------------------

static const float kNoWater = -1.0e4f;
static const float kVox = 0.1f;

Texture2D<float> gGridBed;        // this level's bed, metres
Texture2D<float> gGridRest;       // this level's still line, kNoWater where dry
RWTexture2D<float> gGridSurfOut;  // this level's water tops, mip 0
Texture2D<float4> gOcean0;        // the ocean's cascades: lean x, height, lean z, foam
Texture2D<float4> gOcean1;
Texture2D<float4> gOcean2;
SamplerState gOceanSamp;

Texture2D<float> gCoarseTops;     // the next coarser level's tops this frame (built first)

Texture2D<float4> gSimState;      // the wave model: eta over the datum, P, Q, foam (render/surfsim.h)
Texture2D<float> gSimOwn;         // 1 where a cell is the model's water or shore, 0 another water's
RWTexture2D<float> gGridFoamOut;  // this level's foam a column (the tracer's gWaterFoamN); -1 = the ocean's
Texture2D<float> gSurfTau;        // seconds to the shore (render/surfwaves.h); land: minus metres; -1000 none
RWTexture2D<float2> gGridLipOut;  // level 0: (the water under a barrel's top, the lip's underside), or none

RWTexture2D<float> gMipSrc;       // maxDown: the finer level
RWTexture2D<float> gMipDst;       //          the coarser one

cbuffer GridCB
{
    float2 gOrigin;     // the level's corner, world metres
    float gCell;        // metres a column
    uint gRes;          // columns a side
    float3 gTiles;      // the cascades' tiles, metres
    uint gCascades;     // how many cascades this level can resolve
    float gSwampX;      // the swamp's seam (see swampStillAt)
    float gTropicsX;    // the Gulf's seam (see tropicsSeaAt)
    float gGain;        // the water panel's wave height
    float gShoalM;      // depth over which the sea reaches its full height
    uint gDstRes;       // maxDown: the coarser level's size
    float3 gPad;
    float2 gCoarseOrigin; // the next coarser level: its corner, its column, 1 if there is one
    float gCoarseCell;
    float gCoarseOn;
    float gMorphM;        // the last metres of this level's square, where it becomes the coarser one
    float3 gPad2;
    float2 gSimOrigin;    // the wave model's square: corner, cell, cells a side
    float gSimCell;
    uint gSimN;
    float gSimDatum;      // its still line, world metres
    float gSimOn;         // 1: this level takes the model's water
    float gSimEdgeM;      // its relaxation zone, metres: the model gives way to the ocean across it
    float gWriteFoam;     // 1: write gGridFoamOut (level 0)
    float gSeaGain;       // the ocean's height on the open sea and on inland water, against the
    float gLakeGain;      //   FFT's own (render/surfsim.h's sea state); 0 = not set yet: 1 and 0.33
    float2 gPad3;
    float2 gSurfOrigin;   // the surf's time-to-shore square: corner, cell, cells a side
    float gSurfCell;
    uint gSurfN;
    float2 gSurfTan;      // the coast's tangent near the eye
    float gSurfAlongK;    // phase a metre along it, cycles: the peel
    float gSurfOn;        // 1: the open sea surfs
    float gSurfDatum;     // the sea's still line
    float gSurfCycle;     // the swell's clock, cycles
    float gSurfPeriod;    // its period, s
    float gSurfSetH;      // a set wave's height, m
    float gWriteLip;      // 1: write gGridLipOut (level 0)
    float3 gPad4;
};

// WHAT THE NEXT COARSER LEVEL HOLDS over p this frame, kNoWater if nothing
float coarseTopAt(float2 p)
{
    if (gCoarseOn <= 0.0f) return kNoWater;
    const int2 c = int2(floor((p - gCoarseOrigin) / gCoarseCell));
    if (any(c < 0) || any(c >= int(gRes))) return kNoWater;
    return gCoarseTops.Load(int3(c, 0));
}

// THE WAVE MODEL'S WATER over p: x = surface (world metres), y = foam, z = how
// much the model owns here (0 outside its square or over another water,
// easing to 0 across its edge zone), w = the depth it holds there
float4 simAt(float2 p, float bed)
{
    if (gSimOn <= 0.0f) return float4(0.0f);
    const float2 f = (p - gSimOrigin) / gSimCell - 0.5f;
    const int2 c = int2(floor(f));
    const int n = int(gSimN);
    if (any(c < 0) || any(c >= n - 1)) return float4(0.0f);
    const float2 t = f - float2(c);
    const float4 s00 = gSimState.Load(int3(c, 0)), s10 = gSimState.Load(int3(c + int2(1, 0), 0));
    const float4 s01 = gSimState.Load(int3(c + int2(0, 1), 0)), s11 = gSimState.Load(int3(c + int2(1, 1), 0));
    const float4 s = lerp(lerp(s00, s10, t.x), lerp(s01, s11, t.x), t.y);
    const float own = min(min(gSimOwn.Load(int3(c, 0)), gSimOwn.Load(int3(c + int2(1, 0), 0))),
                          min(gSimOwn.Load(int3(c + int2(0, 1), 0)), gSimOwn.Load(int3(c + int2(1, 1), 0))));
    const float side = float(n) * gSimCell;
    const float2 q = p - gSimOrigin;
    const float edge = min(min(q.x, q.y), min(side - q.x, side - q.y));
    const float w = own * saturate((edge - 0.25f * gSimEdgeM) / (0.75f * gSimEdgeM));
    const float top = gSimDatum + s.x;
    return float4(top, s.w, w, top - bed);
}

// ===========================================================================
// THE SURF (water v5). Shapes prototyped in side view first, 10 cm a voxel.
// ===========================================================================
static const float kPi = 3.14159265f;

float hash1(float n) { return frac(sin(n * 12.9898f + 4.1414f) * 43758.5453f); }

// a long wave's speed in depth d, never past the deep-water speed of the swell
float surfSpeed(float d) { return min(sqrt(9.81f * max(d, 0.2f)), 1.56f * gSurfPeriod); }

// SETS: six big waves every fourteen, smaller ones between -- smooth in psi
float surfEnvelope(float psi)
{
    const float s = psi - 14.0f * floor(psi / 14.0f);
    return s < 7.0f ? 0.55f + 0.45f * sin(kPi * s / 7.0f) : 0.4f + 0.15f * sin(kPi * (s - 7.0f) / 7.0f);
}
// crest n's own height, a little different along its length (where it peaks first)
float surfCrestH(float n, float along)
{
    const float alongVar = 0.85f + 0.3f * (0.5f + 0.5f * sin(along / 47.0f + n * 1.7f) * sin(along / 23.0f - n * 0.9f));
    return gSurfSetH * surfEnvelope(n) * (0.88f + 0.24f * hash1(n)) * alongVar;
}
// shoaling (Green's law, capped)
float surfShoal(float H, float d) { return H * clamp(pow(12.0f / max(d, 0.3f), 0.25f), 1.0f, 1.6f); }

// one crest's shape: the back over `half`, the front compressed by af, sharpness m
float surfProf(float xi, float half, float af, float m)
{
    const float x = xi >= 0.0f ? xi / (half * af) : -xi / half;
    return x < 1.0f ? pow(0.5f + 0.5f * cos(kPi * x), m) : 0.0f;
}
float surfMean(float m, float af) { return 0.5f / sqrt(1.0f + 0.6f * (m - 1.0f)) * (0.5f + 0.5f * af); }

struct SurfCol
{
    float base;   // the water's top (over the still line)
    float lipB;   // a barrel: the lip's underside and top, or lipB < -100 for none
    float lipT;
    float foam;
    float xi;     // metres ahead of the crest (the bore's front is at ~0)
};

// THE BREAKER, b past the breaking point: (0,1) the barrel -- a ring of water
// thrown round an elliptic cavity that sits on the trough, curling further down
// its front as b grows; [1,2) the collapse; past 2 the whitewater bore
SurfCol surfBreaker(float xi, float half, float H, float trough, float b, float m, float af, float L, float d, float hbS, float tau)
{
    SurfCol r;
    r.lipB = -1000.0f;
    r.lipT = -1000.0f;
    r.foam = 0.0f;
    r.xi = xi;
    if (b < 1.0f)
    {
        const float th = 0.2f + 0.1f * H;   // (thinner drew as a picket fence of single columns)
        const float bb = 0.5f * (H - th);
        const float a = bb * (0.6f + 0.9f * b);
        const float cy = trough + bb;
        const float ttip = 0.5f * kPi - kPi * 1.05f * b;
        const float u = (xi - a) / a;
        const float back = trough + H * surfProf(xi - a, half, af, m);
        r.base = trough;
        if (u < -1.0f)
            r.base = back;
        else if (u <= 0.0f)
        {
            const float rr = sqrt(max(1.0f - u * u, 0.0f));
            const float ro = sqrt(max(1.0f - (u * a / (a + th)) * (u * a / (a + th)), 0.0f));
            r.base = cy - bb * rr;
            r.lipB = cy + bb * rr;
            r.lipT = max(cy + (bb + th) * ro, back);
        }
        else if (u <= 1.0f)
        {
            if (acos(min(u, 1.0f)) >= ttip)
            {
                const float rr = sqrt(max(1.0f - u * u, 0.0f));
                const float ro = sqrt(max(1.0f - (u * a / (a + th)) * (u * a / (a + th)), 0.0f));
                r.lipB = cy + bb * rr;
                r.lipT = cy + (bb + th) * ro;
                r.foam = 0.0f;
            }
        }
        else if (u <= 1.0f + th / a && ttip <= 0.0f)
        {
            const float ro = sqrt(max(1.0f - (u * a / (a + th)) * (u * a / (a + th)), 0.0f));
            r.lipB = cy + (bb + th) * sin(max(ttip, -0.5f * kPi));
            r.lipT = cy + (bb + th) * max(ro, 0.05f);
            r.foam = 0.0f;   // the falling curtain is clear water (as foam it drew white pickets)
        }
        return r;
    }
    if (b < 2.0f)
    {
        const float c2 = b - 1.0f;
        const float Hb = H * (1.0f - 0.4f * c2);
        r.base = trough + Hb * surfProf(xi, half, 0.12f, max(m * 0.6f, 1.5f));
        const float X1 = 0.25f + H;
        if (xi >= 0.0f && xi < X1) r.base = max(r.base, trough + Hb * (0.75f - 0.3f * c2) * (1.0f - xi / X1));
        // FOAM ONLY AT THE WATER'S EDGES (2026-10-06, user: "foam voxels should
        // only form at the edges of the water"): the collapsing front, solid;
        // no lace behind it -- that was white voxels scattered through the water
        r.foam = (xi > -0.15f * L && xi < X1) ? 1.0f : 0.0f;
        return r;
    }
    // the bore, shrinking toward the shore to the swash's foot depth, so the
    // two are one water where they meet (hbS + 0.9 m a second of travel left)
    const float Hb = min(min(0.6f * d + hbS, H * 0.6f), hbS + 0.9f * tau);
    r.base = trough + Hb * surfProf(xi, half, 0.1f, 1.5f);
    r.foam = (xi > -0.08f * L && xi < 0.3f) ? 1.0f : 0.0f;   // the bore's front only
    return r;
}

// THE SEA OVER A COLUMN tau seconds from the shore, d deep, `along` metres
// along the coast
SurfCol surfAt(float tau, float d, float along)
{
    const float psi = gSurfCycle + tau / gSurfPeriod - along * gSurfAlongK;
    const float n = round(psi);
    const float fr = psi - n;              // < 0: crest n has not reached here yet
    const float L = surfSpeed(d) * gSurfPeriod;
    const float xi = -fr * L;              // metres ahead of crest n, toward the shore
    const float half = 0.5f * L;
    const float H = surfShoal(surfCrestH(n, along), d);
    const float Hs = surfShoal(gSurfSetH * surfEnvelope(psi), d);
    const float gam = H / max(d, 0.05f);
    float b = (gam - 0.78f) / 0.45f;
    // EVERY WAVE IS WHITEWATER BY THE TIME IT REACHES THE SAND (its last 1.2 s):
    // where the bed drops away at the beach it would otherwise arrive whole,
    // its side a wall along the shore
    if (b < 2.0f) b = max(b, lerp(2.0f, b, saturate(tau / 1.2f)));
    const float hbS = 0.1f + 0.16f * surfCrestH(n, along);   // = surfSwash's sheet at its foot as it starts
    const float s = min(gam / 0.78f, 1.0f);
    const float m = 1.0f + 5.0f * s * s;
    const float af = 1.0f - 0.55f * s;
    const float trough = -min(Hs, 0.6f * d + 0.15f) * surfMean(m, af);
    if (b > 0.0f) return surfBreaker(xi, half, H, trough, b, m, af, L, d, hbS, tau);
    SurfCol r;
    r.base = trough + H * surfProf(xi, half, af, m);
    r.lipB = -1000.0f;
    r.lipT = -1000.0f;
    r.foam = 0.0f;
    r.xi = xi;
    return r;
}

// THE SWASH: each wave's whitewater runs up the beach face as a thin sheet and
// falls back (2026-10-06, user: "they need [to] brush up against the sandy
// beaches and fall back inwards"). Shapes prototyped in side view first
// (scratchpad swashproto.py):
//   * uprush, the first 30% of the cycle: the front climbs fast and slows,
//     to 0.45 of the crest's height (Stockdon's run-up) -- higher or lower
//     along the beach from wave to wave (cusps);
//   * backwash, the rest: slow at the top, then draining away, pulling the
//     line 0.18 H BELOW the still line, so the beach face is bared before the
//     next wave runs over it;
//   * the sheet is one voxel at its front and only a few at its foot (it was
//     up to 0.6 m: a step, not a sheet); its front is foam while it climbs;
//   * the sand the backwash leaves stays dark and glossy, drying over ~4 s.
// z = the bed over the sea's line. -> x: the water's surface over the line, or
// -1000 for dry; y: foam; z: the wetness of dry sand.
float3 surfSwash(float z, float along)
{
    const float psi = gSurfCycle - along * gSurfAlongK;
    const float ns = floor(psi);
    const float u = psi - ns;
    const float Hn = surfCrestH(ns, along);
    const float cusp = 0.8f + 0.4f * (0.5f + 0.5f * sin(along / 7.3f + ns * 2.1f) * sin(along / 13.7f - ns * 0.7f));
    const float Rv = 0.45f * Hn * cusp;
    const float zmin = -0.18f * Hn;
    const float zf = u < 0.3f ? zmin + (Rv - zmin) * sin(0.5f * kPi * u / 0.3f)
                              : Rv - (Rv - zmin) * pow((u - 0.3f) / 0.7f, 1.6f);
    if (z < zf)
    {
        const float hb = 0.1f + 0.16f * Hn * (1.0f - u) * (1.0f - u);   // the sheet's depth at its foot
        const float f = saturate((zf - z) / max(zf - zmin, 0.05f));
        const float h = 0.1f + (hb - 0.1f) * pow(f, 0.8f);
        const float foam = (u < 0.3f && zf - z < 0.12f) ? 1.0f : 0.0f;
        return float3(z + h, foam, 0.0f);
    }
    float wet = 0.0f;
    if (u >= 0.3f && z < Rv)
    {
        const float uz = 0.3f + 0.7f * pow(saturate((Rv - z) / max(Rv - zmin, 0.05f)), 1.0f / 1.6f);
        wet = exp(-max(u - uz, 0.0f) * gSurfPeriod / 4.0f);
    }
    return float3(-1000.0f, 0.0f, wet);
}

// seconds to the shore at p (bilinear), and how far inside the solved square
float2 surfTauAt(float2 p)
{
    if (gSurfOn <= 0.0f) return float2(-1000.0f, 0.0f);
    const float2 f = (p - gSurfOrigin) / gSurfCell - 0.5f;
    const int2 c = int2(floor(f));
    const int n = int(gSurfN);
    if (any(c < 0) || any(c >= n - 1)) return float2(-1000.0f, 0.0f);
    const float2 t = f - float2(c);
    const float a = gSurfTau.Load(int3(c, 0)), b = gSurfTau.Load(int3(c + int2(1, 0), 0));
    const float e = gSurfTau.Load(int3(c + int2(0, 1), 0)), g = gSurfTau.Load(int3(c + int2(1, 1), 0));
    if (min(min(a, b), min(e, g)) < -999.0f) return float2(-1000.0f, 0.0f);
    const float side = float(n) * gSurfCell;
    const float2 q = p - gSurfOrigin;
    const float edge = min(min(q.x, q.y), min(side - q.x, side - q.y));
    return float2(lerp(lerp(a, b, t.x), lerp(e, g, t.x), t.y), saturate((edge - 50.0f) / 150.0f));
}

// the ocean's short chop (no swell cascade) for the surf's texture
float chopAt(float2 p)
{
    float h = 0.0f;
    if (gCascades > 1u) h += gOcean1.SampleLevel(gOceanSamp, p / gTiles.y, 0.0f).y;
    if (gCascades > 2u) h += gOcean2.SampleLevel(gOceanSamp, p / gTiles.z, 0.0f).y;
    return h;
}

float4 oceanAt(float2 p)
{
    float4 s = gOcean0.SampleLevel(gOceanSamp, p / gTiles.x, 0.0f);
    if (gCascades > 1u) s += gOcean1.SampleLevel(gOceanSamp, p / gTiles.y, 0.0f);
    if (gCascades > 2u) s += gOcean2.SampleLevel(gOceanSamp, p / gTiles.z, 0.0f);
    return s;
}

// THE PLACE: the open Gulf and inland water each at the height the wave
// model's sea state gives them -- the wind over the water it crosses (2026-10-06,
// user: "half the water is still and the other half has waves": a pond the model
// held still went on as a third of an ocean past its square). The swamp's
// blackwater almost none. (The same seams as TraceWater.slang's.)
float placeAt(float x)
{
    const float sea = saturate((x - gTropicsX + 200.0f) / 400.0f);
    const float swamp = saturate((gSwampX + 200.0f - x) / 400.0f);
    const bool set = gSeaGain > 0.0f;
    return lerp(set ? gLakeGain : 0.33f, set ? gSeaGain : 1.0f, sea) * (1.0f - 0.9f * swamp);
}

[numthreads(16, 16, 1)]
void surface(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= gRes || id.y >= gRes) return;
    const float rest = gGridRest[id.xy];
    const float bed = gGridBed[id.xy];
    const float2 p = gOrigin + (float2(id.xy) + 0.5f) * gCell;
    const float4 sim = simAt(p, bed);
    const bool still = rest > kNoWater + 1.0f;
    if (gWriteLip > 0.0f) gGridLipOut[id.xy] = float2(kNoWater, kNoWater);
    // THE SURF: the open sea's columns, and the sand its swash reaches
    const float2 tw = surfTauAt(p);
    const bool seaCol = still && abs(rest - gSurfDatum) < 0.05f && tw.x > -999.0f && tw.x >= -0.5f;
    if (tw.y > 0.0f && (seaCol || (!still && tw.x > -999.0f && tw.x < 0.0f)))
    {
        const float along = dot(p, gSurfTan);
        if (!still)
        {
            const float3 sw = surfSwash(bed - gSurfDatum, along);
            const float topS = floor((gSurfDatum + sw.x) / kVox + 0.5f) * kVox;
            const bool wetS = sw.x > -999.0f && tw.y >= 1.0f && topS > bed + 0.5f * kVox;
            gGridSurfOut[id.xy] = wetS ? topS : kNoWater;
            gGridFoamOut[id.xy] = wetS ? sw.y : 0.0f;
            // dry sand the backwash just left: its wetness, for the ground's shade (TraceRadiance)
            if (!wetS && gWriteLip > 0.0f) gGridLipOut[id.xy] = float2(kNoWater, sw.z * tw.y);
            return;
        }
        const float d = rest - bed;
        SurfCol sc = surfAt(max(tw.x, 0.0f), d, along);
        // the short chop on the unbroken sea, none in the whitewater
        sc.base += 0.15f * gGain * chopAt(p) * saturate((d - 0.5f) / 2.0f) * (1.0f - saturate(sc.foam * 2.0f));
        const float3 sw = surfSwash(-d, along);
        // THE INNER SURF (2026-10-06, user: "make waves on the beach better and
        // more natural when they hit the sand"): within 2 s of the shore the
        // water is whichever is higher -- the bore running in (behind its front)
        // or the last wave's swash and backwash. The bore is no longer faded out
        // before the sand (which made it vanish and the run-up start from
        // nothing): it reaches the shore and its front goes on as the run-up's.
        // Where neither holds water the backwash has bared the beach face.
        float wetHere = 0.0f;
        if (tw.x < 2.0f)
        {
            const float boreW = sc.xi <= 0.3f ? sc.base : -1000.0f;
            const float lvl = max(boreW, sw.x);
            const float inner = lvl > -999.0f ? lvl : -d - 0.2f;
            const float w = 1.0f - saturate(tw.x - 1.0f);
            sc.base = lerp(sc.base, inner, w);
            if (w > 0.5f)
            {
                if (sw.x > boreW) sc.foam = sw.y;   // the swash's own front, not the bore's
                if (lvl <= -999.0f) wetHere = sw.z;
                sc.lipB = -1000.0f;
                sc.lipT = -1000.0f;
            }
        }
        // far out, the swell eases off where the solved square ends
        sc.base *= tw.y;
        float topW = rest + sc.base;
        // THE SEAM with the coarser level (as below): the barrel only where none
        const float edgeS = min(min(p.x - gOrigin.x, p.y - gOrigin.y),
                                min(gOrigin.x + float(gRes) * gCell - p.x, gOrigin.y + float(gRes) * gCell - p.y));
        const float morphS = gMorphM > 0.0f ? saturate(1.0f - edgeS / gMorphM) : 0.0f;
        float lipB = floor((rest + sc.lipB) / kVox + 0.5f) * kVox;
        float lipT = floor((rest + sc.lipT) / kVox + 0.5f) * kVox;
        float baseQ = floor(topW / kVox + 0.5f) * kVox;
        const bool lip = sc.lipB > -100.0f && tw.y >= 1.0f && lipT - lipB >= kVox - 1e-3f;
        if (lip && (gWriteLip <= 0.0f || morphS > 0.0f || lipB - baseQ < kVox - 1e-3f))
            baseQ = max(baseQ, lipT);   // a level that cannot hold the barrel: one column of water
        else if (lip)
            gGridLipOut[id.xy] = float2(baseQ, lipB);
        float topQ = lip ? max(baseQ, lipT) : baseQ;
        if (morphS > 0.0f)
        {
            const float coarse = coarseTopAt(p);
            if (coarse > kNoWater + 1.0f) topQ = floor(lerp(topQ, coarse, morphS) / kVox + 0.5f) * kVox;
        }
        const bool wetQ = topQ > bed + 0.5f * kVox;
        gGridSurfOut[id.xy] = wetQ ? topQ : kNoWater;
        gGridFoamOut[id.xy] = sc.foam;
        if (!wetQ && gWriteLip > 0.0f) gGridLipOut[id.xy] = float2(kNoWater, wetHere * tw.y);   // the bared beach face
        return;
    }
    // (-1: not the surf's or the model's water -- the tracer takes the ocean's foam there)
    // still water (lakes, ponds, the swamp) has no foam at all; only the sea
    // past the surf's square keeps the ocean's (-1)
    const bool seaOpen = still && p.x > gTropicsX && (gSurfOn <= 0.0f || abs(rest - gSurfDatum) < 0.05f);
    gGridFoamOut[id.xy] = sim.z > 0.0f && gWriteFoam > 0.0f ? (sim.w > 0.02f ? saturate(sim.y) * sim.z : 0.0f) : (seaOpen ? -1.0f : -2.0f);   // -2: still water, no foam
    // A DRY COLUMN the model's water has reached -- the swash on the sand
    if (!still)
    {
        const bool swash = sim.z > 0.5f && sim.w > 0.03f;
        const float top = floor(sim.x / kVox + 0.5f) * kVox;
        gGridSurfOut[id.xy] = swash && top > bed + 0.5f * kVox ? top : kNoWater;
        return;
    }
    // LAKES, PONDS AND THE SWAMP ARE STILL (water v5); the sea past the surf's
    // square keeps the ocean, eased down to the surf's chop
    // (inland, with no surf square solved, lakes stayed on the old ocean: still now too)
    const bool seaPlace = p.x > gTropicsX && (gSurfOn <= 0.0f || abs(rest - gSurfDatum) < 0.05f);
    const float amp = seaPlace ? placeAt(p.x) * saturate((rest - bed) / gShoalM) * gGain * (gSurfOn > 0.0f ? 0.35f : 1.0f) : 0.0f;
    // WHERE THE LEAN CAME FROM: the surface point over p started at q with
    // q + amp * lean(q) = p -- three fixed-point steps find q
    float2 q = p;
    [unroll]
    for (int i = 0; i < 3; ++i) q = p - amp * oceanAt(q).xz;
    float level = rest + amp * oceanAt(q).y;
    // THE WAVE MODEL'S WATER where it runs: the ocean only past its edge
    if (sim.z > 0.0f) level = sim.w > 0.0f ? lerp(level, sim.x, sim.z) : (sim.z > 0.5f ? kNoWater : level);
    // THE SEAM (2026-10-06): over the last gMorphM of its square this level
    // becomes the next coarser one, so at the edge where the tracer hands a ray
    // over they hold the same water -- not a crest's worth apart, which stood
    // as a wall along every level's edge
    const float edgeM = min(min(p.x - gOrigin.x, p.y - gOrigin.y),
                            min(gOrigin.x + float(gRes) * gCell - p.x, gOrigin.y + float(gRes) * gCell - p.y));
    const float morph = gMorphM > 0.0f ? saturate(1.0f - edgeM / gMorphM) : 0.0f;
    if (morph > 0.0f && level > kNoWater + 1.0f)
    {
        const float coarse = coarseTopAt(p);
        if (coarse > kNoWater + 1.0f) level = lerp(level, coarse, morph);
    }
    const float top = floor(level / kVox + 0.5f) * kVox;
    gGridSurfOut[id.xy] = top > bed + 0.5f * kVox ? top : kNoWater;
}

[numthreads(16, 16, 1)]
void maxDown(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= gDstRes || id.y >= gDstRes) return;
    const uint2 s = id.xy * 2u;
    gMipDst[id.xy] = max(max(gMipSrc[s], gMipSrc[s + uint2(1, 0)]), max(gMipSrc[s + uint2(0, 1)], gMipSrc[s + uint2(1, 1)]));
}
