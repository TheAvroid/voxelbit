// THE SELF-TEST'S SWITCHES (voxelbit.exe --diagnose, 2026-11-26 -- the AMD friend's camera-pass hang): V2_DIAG_OFF, from
// the env var of that name (render/tracer.cpp), a mask of parts of the trace taken away -- 1 the ground, 2 the water,
// 4 the objects (trees, rocks, houses, life, tools), 8 the shadow rays, 16 the lamps. 0, the game, unless a test sets it.
#ifndef V2_DIAG_OFF
#define V2_DIAG_OFF 0
#endif
// ---------------------------------------------------------------------------
// TraceWater.slang -- part of Trace.cs.slang: the water surface: the wave field, the voxelised column march, the medium, foam, duckweed and caustics.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// THE WATER SURFACE, PORTED FROM v1.
//
// GERSTNER, NOT TWO SINE TRAINS. What was here was sin(x) + sin(z) with no
// clock in it at all -- a lake frozen mid-chop, and one whose crests ran along
// the axes because that is what a sum of two axis-aligned trains does. This is
// v1's own table (render/buffers.js, GW): four trains, their directions
// deliberately non-parallel, wavelengths 5.2 / 2.3 / 1.1 / 0.67 m.
//
// IT CONVERTS EXACTLY. v1 measures in VOXELS and this in METRES, and the term
// that matters is k * amplitude, which is dimensionless -- (2pi/52) * 1.30 in
// voxels is (2pi/5.2) * 0.130 in metres, the same 0.157. The dispersion is the
// deep-water relation w = sqrt(g k) with v1's own 0.21 on the front, which is
// what halved the speed there ("water 50% slower"); it comes out identical
// because 98 per voxel IS 9.8 per metre.
//
// THE Q TERM PINCHES THE CRESTS. Without it a Gerstner sum is a sine sum with
// extra steps: Q is what makes the troughs broad and the crests sharp, which is
// most of what separates water from corrugated iron.
// ---------------------------------------------------------------------------
// THE WAVE FIELD, DECLARED ONCE.
//
// waterHeight and waterNormal are the same surface -- one is the derivative of
// the other -- so the components cannot live in two tables. They did, and a
// drift between them would tilt the shading off the geometry with nothing to
// catch it.
//
// v1'S TABLE, AT v1'S SCALE. Its GW is written in VOXELS -- wavelengths
// 52/23/11/6.7 and amplitudes 1.30/0.72/0.34/0.20 -- so at 10 cm that is
// 5.2/2.3/1.1/0.67 m and 0.130/0.072/0.034/0.020 m, summing to 0.256 m.
//
// THESE WERE DOUBLED, AND THE REASON GIVEN FOR DOUBLING THEM WAS WRONG. The
// note said a quarter-metre ripple is invisible at this range, so the waves
// were scaled 2x. But nothing about the swell was visible at the time for a
// different reason entirely -- the surface was a smooth shading normal on a
// flat quad, and no amplitude makes a bump map grow a silhouette. The size
// was never the problem; the missing geometry was. Scaled back, because
// matching v1 is the point and v1's water is the reference.
//
// Steepness A*k stays what v1 chose: scaling both together is a no-op on it.
//
//   x, z, wavelength (m), amplitude (m)   -- 0.256 m total, v1 exactly
// ---------------------------------------------------------------------------
static const float4 kWave[4] = { float4( 0.834f,  0.552f, 5.20f, 0.130f),
                                 float4(-0.416f,  0.909f, 2.30f, 0.072f),
                                 float4( 0.966f, -0.259f, 1.10f, 0.034f),
                                 float4( 0.309f, -0.951f, 0.67f, 0.020f) };
static const float kWaveQ[4]  = { 0.55f, 0.50f, 0.45f, 0.40f };
static const float kWavePH[4] = { 0.0f, 2.1f, 4.4f, 1.3f };

// ---------------------------------------------------------------------------
// THE WAVES FROM THE WIND (kWFSpectrum, 2026-10-06 -- user: "more realistic
// water movements ... its just the same wave function repeated"). Two tiles of
// a wind-wave spectrum, rebuilt every frame by render/waterwaves.h: height and
// slope, metres. The trains above are v1's and stay for the A/B.
// ---------------------------------------------------------------------------
Texture2D<float4> gWaveTex0;   // the swell, kWaveTile0 m a tile
Texture2D<float4> gWaveTex1;   // the chop, kWaveTile1 m a tile
Texture2D<float> gWaveGust;    // the gust map: x1 is the prevailing wind
SamplerState gWaveSamp;

// Defined further down; the wave field wants them first.
float swampStillAt(float x);
float tropicsSeaAt(float x);

// THE PLACE: the open Gulf runs a bigger sea than a lake, and the swamp's
// blackwater lies nearly still under its canopy.
float wavePlaceAt(float x)
{
    return (1.0f + 1.2f * tropicsSeaAt(x)) * (1.0f - 0.85f * swampStillAt(x));
}

// THE GUST AT p: Flow's field near the eye, 1 everywhere else, eased to 1 over
// the map's last few metres so its edge is never a line on the water.
float waveGustAt(float2 p)
{
    if (gParams.waveInfo.y <= 0.0f) return 1.0f;
    const float2 uv = (p - gParams.waveGust.xy) * gParams.waveGust.z;
    if (any(uv <= 0.0f) || any(uv >= 1.0f)) return 1.0f;
    const float g = gWaveGust.SampleLevel(gWaveSamp, uv, 0.0f);
    const float edge = saturate(min(min(uv.x, 1.0f - uv.x), min(uv.y, 1.0f - uv.y)) * 16.0f);
    return lerp(1.0f, g, edge);
}

// HEIGHT AND SLOPE: x metres about the still line, yz dh/dx, dh/dz. `cell` is
// the size a feature has to be to survive to the screen here (featureSizeM):
// each tile is read at the mip whose texel is that big, so a far lake does not
// shimmer with waves smaller than its pixels.
float3 waveField(float2 p, float cell)
{
    const float l0 = max(0.0f, log2(cell / (kWaveTile0 / float(kWaveRes))));
    const float l1 = max(0.0f, log2(cell / (kWaveTile1 / float(kWaveRes))));
    const float3 a = gWaveTex0.SampleLevel(gWaveSamp, p / kWaveTile0, l0).xyz;
    const float3 b = gWaveTex1.SampleLevel(gWaveSamp, p / kWaveTile1, l1).xyz;
    // a gust roughens the chop more than the swell
    const float g = waveGustAt(p);
    return (a * g + b * g * sqrt(g)) * (wavePlaceAt(p.x) * gParams.waterWaveGain);
}

// ---------------------------------------------------------------------------
// THE LAKE AS REAL WATER (2026-10-06, user: "the problem with the current water
// is that its flat, with waves built on top of it"). Inside the simulated square
// (render/watersim.h, shaders/WaterSim.cs.slang) a column's water is its bed
// plus the depth the simulation holds there -- a crest is water piled up, a
// trough is water gone, and the surface can stand BELOW the old still line,
// because the bed is known and a trough can never sink into it.
// ---------------------------------------------------------------------------
Texture2D<float> gSimBed;
Texture2D<float> gSimDepth;
// The square's last metres, where its water hands over to the lake outside
static const float kSimBlendM = 10.0f;

// The simulated column under p: false outside the square (or with no square).
bool simColumn(float2 p, out float bed, out float depth)
{
    bed = 0.0f;
    depth = 0.0f;
    if (gParams.waterSim.w <= 0.0f) return false;
    const int2 c = int2(floor((p - gParams.waterSim.xy) / kVoxelM));
    if (any(c < 0) || any(c >= int(kWaterSimRes))) return false;
    bed = gSimBed.Load(int3(c, 0));
    depth = gSimDepth.Load(int3(c, 0));
    return true;
}

// The highest crest the field can stand at p this frame -- the march's reach.
float waveCrestAt(float2 p)
{
    return gParams.waveInfo.x * 1.6f * wavePlaceAt(p.x) * gParams.waterWaveGain;
}

// ---------------------------------------------------------------------------
// THE WAVE HEIGHT, which is the field waterNormal has always been the
// DERIVATIVE of. Displacement about the mean waterline, in metres.
//
// Same four components, same phases, same deep-water relation -- so the
// surface this returns and the normal that shades it cannot disagree. The
// amplitudes sum to 0.256 m, which is what VoxelTerrain::waveVoxMax has to
// clear.
// ---------------------------------------------------------------------------
float waterHeight(float2 p, float t, float cell)
{
    if ((gParams.waterFlags & kWFSpectrum) != 0u) return waveField(p, cell).x;
    float h = 0.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const float k  = 6.2831853f / kWave[i].z;
        const float om = 0.21f * sqrt(9.8f * k);
        h += gParams.waterWaveGain * kWave[i].w * cos(k * (kWave[i].x * p.x + kWave[i].y * p.y) - om * t + kWavePH[i]);
    }
    return h;
}

// ---------------------------------------------------------------------------
// WHERE THE RAY REALLY MEETS THE WATER -- v1's VOXELISED COLUMN MARCH.
//
// The structure holds only a flat lid over the lake. The surface is found here
// instead, and it is found the way v1 finds it: by walking COLUMNS along the
// ray, evaluating the Gerstner field at each, and FLOORING that height to the
// voxel grid.
//
// THE FLOOR IS THE WHOLE POINT AND I HAD IT WRONG THREE TIMES. A smooth
// analytic surface renders as smooth water in a voxel world and reads as
// foreign. Quantising it per column gives the swell real voxel steps -- and
// because the march happens per PIXEL, those steps move continuously without
// a single triangle being rebuilt. Voxel look, continuous motion, no re-mesh:
// the three things I kept insisting had to trade against each other.
//
// SIDE FACES ARE WHAT MAKE IT READ AS VOXELS. When the ray enters a column
// already below that column's top, it has struck the vertical step between two
// crests, not the water's top. v1 darkens those by 0.74 and says why: "darker
// step sides give the swell its silhouette".
//
// A COLUMN DDA, NOT A FIXED STEP. Stepping by distance either misses thin
// columns or oversamples fat ones; crossing one column boundary at a time is
// exact and costs two compares an iteration.
// ---------------------------------------------------------------------------
// HOW MANY COLUMNS THE MARCH MAY WALK. Each is one voxel of LATERAL travel,
// so this is how far across the water the search reaches -- and a grazing ray
// crosses a lot of water per unit of drop, which is why 28 (2.8 m) put a hard
// line across the lake at the distance it gave up. 48 pushes that out; the
// fallback below is what stops it being a line at all.
// HOW BRIGHT THE SUN-SPARKLE ON THE WATER IS. 0 turns it off and costs
// nothing -- the whole block folds away. See the note at its use.
// BACK ON at the user's request 2026-09-13, having been 0 since the 12th.
// 1 is v1's own strength. This is the one number to move: 0 folds the whole
// block away and costs nothing.
static const float kGlintStrength = 1.0f;

// Is this water term switched on? See kWF* in Shared.slang and the [I] panel.
bool waterOn(uint bit) { return (gParams.waterFlags & bit) != 0u; }

static const int kWaveSteps = 48;

// HOW FAR BACK ALONG THE RAY THE MARCH STARTS, and how far past the flat hit
// it is allowed to run, in metres. v1's 3.8 and 34/38 voxels. This is now the
// FLOOR of a reach that grows with range -- see kWaveCrestM.
static const float kWaveBackM = 0.38f;
static const float kWaveFarM  = 3.40f;

// It is defined further down, next to the glint and the caustics it was written
// for. The march wants it too and comes first in the file.
float featureSizeM(float dist, float baseM);

// ---------------------------------------------------------------------------
// WHY THE MARCH USED TO GIVE UP AT A FIXED DISTANCE, AND WHAT IT COST.
//
// Reported twice: "the water is still not rendering right at a distance and
// then renders correctly when moving closer". From the shore at eye height it
// is unmistakable -- the swell carries voxel steps for the first sixty metres
// or so and then STOPS DEAD along a horizontal line, and everything past it is
// a flat pale sheet up to the far bank.
//
// THE LINE IS GEOMETRY, NOT A TOLERANCE. A crest stands about 0.26 m above the
// still surface (the four amplitudes summed), and the march finds one by
// backing up along the ray until it is above that. The ray length that takes is
//
//     crest / |rd.y|
//
// and a ray from a 4 m eye to water 80 m out has |rd.y| near 0.05, so it needs
// FIVE metres of back-up. The window was a constant 3.4. Past the distance
// where those two cross, every pixel falls through to the smooth analytic
// normal -- and a smooth normal at a grazing angle is a mirror, which is one
// flat sheet of sky. That is the "cut in half" being reported, and the earlier
// fix (shading the fallback with waterNormal rather than with the flat quad)
// made the line SOFTER without moving it.
//
// SO THE REACH IS DERIVED RATHER THAN CHOSEN, and the step budget is bought
// back the way this shader already buys it back for the glint and the caustics:
// the DDA's lateral cell GROWS WITH RANGE (featureSizeM). At 300 m a 10 cm
// column is a third of a pixel across, so marching at that size spends
// forty-eight steps covering five metres of water and integrates to a flat wash
// anyway. Marched at the size a feature has to be to survive to the screen, the
// same forty-eight steps reach forty.
//
// THE HEIGHT QUANTISATION STAYS AT kVoxelM, and that is not an oversight. The
// swell is at most a couple of voxels tall; snapping it to a 0.8 m cell would
// round every crest to zero and hand back the flat sheet by another route. It
// is the LATERAL cell that grows -- wider plateaus, same step height, which is
// exactly what "hold the feature to a few pixels" means here.
// ---------------------------------------------------------------------------
static const float kWaveCrestM = 0.30f;   // 0.130 + 0.072 + 0.034 + 0.020, rounded up

// THE SWAMP'S WATER (2026-09-28), 1 west of its seam, 0 east, over 400 m.
// swampStillAt is that weight; waterMediumAt is the medium where a
// segment starts: the lakes' clear blue-green, or
// west of the swamp's seam its blackwater, blended over 400 m so the ecotone
// has no line in the water. See waterSigma.
float swampStillAt(float x)
{
    return saturate((gParams.swampWaterX + 200.0f - x) / 400.0f);
}

// THE ISLAND'S GULF (2026-10-01): 1 east of its seam, 0 west, over 400 m.
float tropicsSeaAt(float x)
{
    return saturate((x - gParams.tropicsWaterX + 200.0f) / 400.0f);
}

void waterMediumAt(float x, inout float3 sigma, inout float3 scat)
{
    const float t = swampStillAt(x);
    // A CLEAR MOUNTAIN LAKE (2026-10-11, user: "make the water a lighter blue. make it transparent,
    // make it have caustics"): v1's (1.20, 0.46, 0.208) /m took blue to 1/e in 5 m and red in under
    // one -- the bed, and its caustic webs, were gone a few metres out and the lake read ink-dark.
    // Now near pure water's own absorption (red ~0.4, green ~0.07, blue ~0.03 /m: Tahoe's ~20 m
    // Secchi depth), so the bed shows through metres of water, turquoise over sand, and the deep
    // water's own colour is a lighter, bluer in-scatter (was 0.018, 0.070, 0.092)
    sigma = lerp(float3(0.40f, 0.075f, 0.035f), float3(2.4f, 3.3f, 5.2f), t);
    scat = lerp(float3(0.024f, 0.100f, 0.180f), float3(0.030f, 0.026f, 0.010f), t);
    // ...the Gulf off Sanibel: red gone in a couple of metres, green and blue
    // kept, and more scattering -- the milky green-turquoise of shallow water
    // over shell sand
    const float g = tropicsSeaAt(x);
    sigma = lerp(sigma, float3(0.95f, 0.20f, 0.30f), g);
    scat = lerp(scat, float3(0.040f, 0.120f, 0.095f), g);
    // (A QUARTER CLEARER for an evening -- 2026-10-14 "make the water 25% transparent" -- and back the same evening:
    //  "restore the color the water to what it was. torqious on the outside and darker blues on the inside". What the
    //  seaweed needed was its light, not thinner water -- see sunSigma in Trace.cs.)
}

bool marchWaterVoxels(float3 ro, float3 rd, float tHit, float baseTop, float t,
                      out float tOut, out bool sideFace, out float3 sideN)
{
    tOut = tHit;
    sideFace = false;
    sideN = float3(0.0f, 1.0f, 0.0f);
    // THE LATERAL CELL, GROWN WITH RANGE -- see the note over kWaveCrestM. Up
    // close featureSizeM returns kVoxelM exactly, so nothing about the near
    // water moves.
    const float vs = featureSizeM(tHit, kVoxelM);
    // ...AND THE REACH, FROM THE GEOMETRY RATHER THAN FROM A CONSTANT. Far
    // enough to clear a crest at this ray's slope, and never further than the
    // step budget can actually walk. 0.45 rather than 1 because the window is
    // spent on BOTH sides of the hit, and a diagonal ray crosses more than one
    // column per cell of travel. Floored at the old constant so close water is
    // byte for byte what it was.
    // THE CREST: v1's fixed 0.30, or what the wind has raised this frame
    float crest = (gParams.waterFlags & kWFSpectrum) != 0u
                      ? max(waveCrestAt(float2(ro.x + rd.x * tHit, ro.z + rd.z * tHit)), 0.05f)
                      : kWaveCrestM;
    // ...and inside the simulated square the water itself rises and falls
    float simBedH, simD;
    if (simColumn(float2(ro.x + rd.x * tHit, ro.z + rd.z * tHit), simBedH, simD)) crest = max(crest, 1.0f);
    const float reach = max(kWaveFarM,
                            min(crest / max(abs(rd.y), 0.02f),
                                float(kWaveSteps) * vs * 0.45f));

    // ---------------------------------------------------------------------
    // IT STARTS BEHIND THE HIT, AND THAT IS THE WHOLE TRICK.
    //
    // This is what I could not see for a whole session. A crest stands ABOVE
    // the flat water surface, and there is no geometry up there for a ray to
    // find -- so I built a lid to hold one, and the lid's side faces stood
    // proud of every beach. v1 has no lid because it never needs one: it
    // walks BACKWARDS along the ray from the flat hit and marches forward
    // again, so a crest is found at a SMALLER t than the surface that led the
    // ray here.
    //
    // BACKING UP IS SAFE, and provably so: the water was the CLOSEST hit, so
    // everything between the ray's origin and it is empty space. Moving the
    // hit earlier along the same ray cannot pass through anything.
    //
    // What it costs is that a crest is not in the acceleration structure, so
    // it casts no shadow and no other ray can find it. v1 accepts exactly
    // that, and it is invisible next to having a silhouette at all.
    // ---------------------------------------------------------------------
    float tq = max(max(tHit - kWaveBackM / max(abs(rd.y), 0.08f), tHit - reach), 0.0f);
    const float3 pW = ro + rd * tq;

    int2 c = int2(floor(float2(pW.x, pW.z) / vs));
    const float sx = rd.x >= 0.0f ? 1.0f : -1.0f;
    const float sz = rd.z >= 0.0f ? 1.0f : -1.0f;
    const float adx = max(abs(rd.x), 1e-5f), adz = max(abs(rd.z), 1e-5f);
    float tmx = ((float(c.x) + max(sx, 0.0f)) * vs - pW.x) / (sx * adx) + tq;
    float tmz = ((float(c.y) + max(sz, 0.0f)) * vs - pW.z) / (sz * adz) + tq;
    const float stepX = vs / adx, stepZ = vs / adz;

    // WHICH WALL THE RAY LAST CROSSED, so a step face can be given the normal
    // it actually has. v1 never needs this -- it shades the hit and moves on --
    // but v2 REFRACTS through the surface, and a vertical wall wearing a y-up
    // normal bends the path into the swell and reads as a dark blot.
    int axis = -1;

    for (int i = 0; i < kWaveSteps; ++i)
    {
        const float2 cw = (float2(c) + 0.5f) * vs;
        // THE OFFSET IS QUANTISED, NOT THE ABSOLUTE HEIGHT. v1 writes
        // `baseTop + floor(wv + 0.5)`, so the surface is always a whole
        // number of voxels above or below the still waterline and lands on
        // the same grid the terrain around it does. Flooring the absolute
        // height instead would let the whole sheet sit half a voxel off.
        // kVoxelM, NOT vs. The cell may be a metre wide out at the horizon;
        // the STEP is still one voxel, because that is the grid the water
        // shares with the terrain and a crest rounded to a metre is no crest.
        //
        // -------------------------------------------------------------------
        // AND IT NEVER DIPS BELOW THE STILL SURFACE. THIS IS THE BLACK EDGE.
        //
        // The swell is four Gerstner waves summing to about +-0.26 m, and it is
        // measured from `baseTop` -- the meshed water top. In deep water a
        // trough 26 cm down is simply water. IN TEN CENTIMETRES OF WATER IT IS
        // SIXTEEN CENTIMETRES INSIDE THE BED.
        //
        // The march has no idea how deep the water is: it is handed the SURFACE
        // and the wave field and nothing else. So at the shallowest columns it
        // reported a water surface below the terrain, the refracted ray was
        // born inside the ground, and the next thing it met was the inside of
        // the bed -- which shades as an opaque hit with the path already
        // inside it. Black. It drew as a staircase of black voxels along every
        // sandy edge, and it appeared the moment one-voxel columns started
        // counting as wet (see kWetMinVox in voxelworld.h).
        //
        // Clamping at `baseTop` costs the trough half of the swell: the water
        // now rides between the still line and 26 cm above it rather than
        // either side of it. Rendered side by side that is very hard to see --
        // the swell's whole character is the stepped CRESTS and those are
        // untouched -- and it is the half that cannot be right anyway, because
        // there is no guarantee anywhere in this engine that there is water
        // below the line to dip into.
        //
        // The exact fix would be the DEPTH in the shader, damping the amplitude
        // as the water shoals the way real waves do. The water quad's strand
        // field is free and could carry it -- but the greedy merge keys on that
        // field, so a per-column depth splits every lake's quads by depth band
        // and buys triangles on all of them to fix 13 cm of mean level nobody
        // can see. Not worth it.
        // -------------------------------------------------------------------
        float wh =
            max(baseTop, baseTop + floor(waterHeight(cw, t, vs) / kVoxelM + 0.5f) * kVoxelM);
        // THE SIMULATED WATER, where there is some: bed + depth, the wind's
        // waves on top dying away in the shallows (they need water under
        // them), floored to the voxel grid ABSOLUTELY -- the bed is on it, so
        // the water steps on the same grid as the ground. A dry column, or one
        // whose water rounds down to the bed, holds nothing to meet.
        float sb, sd;
        if (simColumn(cw, sb, sd))
        {
            // painted on only when the simulation is NOT driven by the wind
            // (waterSim.w 2: the waves are already the water's own)
            const float wind = ((gParams.waterFlags & kWFSpectrum) != 0u && gParams.waterSim.w < 1.5f)
                                   ? waveField(cw, vs).x * saturate(sd) : 0.0f;
            float level = sb + sd + wind;
            // THE SQUARE HAS NO EDGE (user 2026-10-06, a screenshot: "theres
            // also a square cutout in the water"). Its border settles to rest
            // while the lake outside wears the painted swell, so they met in a
            // straight line. Over the last kSimBlendM the simulated level
            // hands over to the outside's -- the same formula the lake beyond
            // uses -- so the line has nowhere to be.
            const float2 lc = cw - gParams.waterSim.xy;
            const float edgeM = min(min(lc.x, lc.y), min(gParams.waterSim.z - lc.x, gParams.waterSim.z - lc.y));
            const float wOut = saturate(1.0f - edgeM / kSimBlendM);
            if (wOut > 0.0f)
                level = lerp(level, baseTop + max(0.0f, waterHeight(cw, t, vs)), wOut);
            const float top = floor(level / kVoxelM + 0.5f) * kVoxelM;
            wh = (sd > 0.02f && top > sb + 0.5f * kVoxelM) ? top : -1.0e9f;
        }
        const float tNext = min(tmx, tmz);

        // Already below this column's top: the ray came in through the
        // vertical step between two crests.
        if (ro.y + rd.y * tq <= wh)
        {
            tOut = tq;
            sideFace = true;
            // The wall faces back the way the ray came.
            if (axis == 0) sideN = float3(-sx, 0.0f, 0.0f);
            else if (axis == 1) sideN = float3(0.0f, 0.0f, -sz);
            return true;
        }
        // Crosses this column's top inside it.
        if (ro.y + rd.y * tNext <= wh)
        {
            tOut = (wh - ro.y) / rd.y;
            sideFace = false;
            return true;
        }

        if (tmx < tmz) { tq = tmx; tmx += stepX; c.x += int(sx); axis = 0; }
        else           { tq = tmz; tmz += stepZ; c.y += int(sz); axis = 1; }
        if (tq > tHit + reach) return false;
    }
    return false;
}

float3 waterNormal(float2 p, float t, float cell)
{
    if ((gParams.waterFlags & kWFSpectrum) != 0u)
    {
        const float3 f = waveField(p, cell);
        return normalize(float3(-f.y, 1.0f, -f.z));
    }
    // x, z, wavelength (m), amplitude (m)
    float nx = 0.0f, nz = 0.0f, ny = 1.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const float k  = 6.2831853f / kWave[i].z;
        const float om = 0.21f * sqrt(9.8f * k);
        const float ph = k * (kWave[i].x * p.x + kWave[i].y * p.y) - om * t + kWavePH[i];
        const float sn = sin(ph);
        nx += gParams.waterWaveGain * kWave[i].x * k * kWave[i].w * sn;
        nz += gParams.waterWaveGain * kWave[i].y * k * kWave[i].w * sn;
        ny -= gParams.waterWaveGain * kWaveQ[i]  * k * kWave[i].w * cos(ph);
    }
    // max(ny, 0.3) is v1's: a steep enough sum can drive the vertical component
    // negative, and a surface normal pointing INTO the water refracts inside out.
    return normalize(float3(nx, max(ny, 0.30f), nz));
}

// Value noise, for the caustics only. Nothing else in this shader needed one.
float wHash2(float2 c)
{
    uint h = uint(int(c.x)) * 374761393u + uint(int(c.y)) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h ^ (h >> 16)) * 2.3283064e-10f;
}
float wNoise2(float2 p)
{
    const float2 f = floor(p), t = p - f;
    const float2 u = t * t * (3.0f - 2.0f * t);
    const float a = wHash2(f), b = wHash2(f + float2(1, 0));
    const float c = wHash2(f + float2(0, 1)), d = wHash2(f + float2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// CAUSTICS -- v1's caust(), and it is not a simulation of anything. Two noise
// fields drifting at different speeds; where they COINCIDE the difference goes
// to zero, and those coincidence lines form the moving web. The pow(.., 5) is
// what keeps it webs rather than mist.
//
// The frequencies convert like the waves do: v1 samples in voxels at 0.09 and
// 0.11, which is 0.9 and 1.1 per metre.
// ---------------------------------------------------------------------------
// HOW BIG A FEATURE HAS TO BE TO SURVIVE BEING LOOKED AT FROM A DISTANCE.
//
// "The effects on the water go away when you get far enough out" -- and they
// were never switched off. Nothing in this file gates on range. What happens
// is arithmetic: the glint keys off 10 cm cells and the caustics off roughly
// metre-wide webs, and at 100 m a pixel covers most of a metre. Hundreds of
// cells then fall inside one pixel and average to their own mean, which is a
// flat sheen. Ray Reconstruction finishes the job. Rendering the same frame at
// --no-dlss --spf 16 shows the sparkle IS still being computed out there; it
// simply cannot be resolved.
//
// So the features grow with distance instead of vanishing -- the same trick as
// a mip level, and for exactly the same reason. A cell is held to at least
// kFeaturePx pixels across, so it stays visible at any range; up close the
// clamp does nothing and the effect is the authored one, voxel for voxel.
//
// kPixelRad is the angle one pixel subtends, near enough: ~70 degrees of
// horizontal field over ~1400 px. It does not have to be exact -- it sets
// where the growth starts, and being out by a factor of two moves that
// distance, not the look.
// ---------------------------------------------------------------------------
static const float kPixelRad  = 0.0009f;
static const float kFeaturePx = 3.0f;

float featureSizeM(float dist, float baseM)
{
    return max(baseM, dist * kPixelRad * kFeaturePx);
}

// ---------------------------------------------------------------------------
// FOAM, THE WAY v1 MIXES IT -- AND THE WAY THIS ENGINE ALREADY GOT IT WRONG
// ONCE.
//
// v1:
//     foam   = max(foam, step(0.35, ivhash(...) * (0.55 + 0.45*sin(...))));
//     foamK  = clamp(foam, 0, 1) * 0.8;
//     albedo = mix(albedo, FOAM_C, foamK);
//
// ...so it reads as CHURN: scattered, shifting, and never fully white.
//
// v2's first attempt made every shallow column a SOLID white material and
// lifted it a voxel so it stood proud of the swell. A solid white band raised
// all the way round a lake is a kerb, not surf -- it is why foamDepthVox sat
// at 0 for a session. The lift is right in v1, where it carries a broken-up
// band; here it turned a bad colour into a bad silhouette.
//
// The fix is not the colour, it is that foam must be PATCHY and LEVEL. The
// host still says WHICH columns are shore -- foamColumn, by depth, and that
// part always worked. This says how much churn is on any given SPOT of them,
// and the answer is never all of it.
//
// PER VOXEL CELL, held to a few pixels at range for exactly the reason the
// glint is -- see featureSizeM. Churn finer than a pixel averages into a flat
// white wash, which is the one thing it must not look like.
// ---------------------------------------------------------------------------
static const float  kFoamK      = 0.80f;                        // v1's cap
// THE MOST OF A CLUMP THAT MAY BE FOAM (2026-10-07, the doubled density): never
// all of it, so the band stays scattered however thick the cover gets
static const float  kFoamDensityCap = 0.80f;
static const float3 kFoamColour = float3(0.92f, 0.95f, 0.96f);  // mat::FOAM's own

// ---------------------------------------------------------------------------
// ...AND IT HAS TO CLUMP, WHICH THE FIRST VERSION DID NOT.
//
// The per-cell hash alone is WHITE NOISE: every cell decides on its own, so
// about half of them churn, evenly, everywhere the host called shore. Down a
// steep bank the band is under a metre wide and that reads as surf. Over a
// shallow BAY it is fifteen metres wide, and fifteen metres of evenly dithered
// white is not foam, it is a rash -- measured on a pine inlet, the whole bay
// speckled to its middle.
//
// Real surf GATHERS. So a low-frequency mask decides where there is foam at
// all, and the per-cell hash only breaks up its inside. The mask drifts, slowly
// and in its own direction, which keeps a shoreline alive without any of it
// reading as a scrolling texture.
// ---------------------------------------------------------------------------
// HOW MUCH OF THE BAND CHURNS HERE, 0..1, smooth (2026-10-06, user: "youve made
// the foam have square edges. smooth out the edges"): two octaves of noise, so
// the patches are round-edged blobs rather than the one octave's diamonds
float foamCover(float2 p, float t)
{
    // DRIFTING (2026-10-06, user: "now the white foam seem to be locked in
    // place"): ~0.2 m/s along the shore, the finer octave faster and across it
    const float n = 0.7f * wNoise2(p * 0.55f + float2(t * 0.11f, -t * 0.07f)) +
                    0.3f * wNoise2(p * 1.9f + float2(-t * 0.42f, t * 0.33f));
    return smoothstep(0.30f, 0.62f, n);
}

// FOAM PER VOXEL, ALL OR NOTHING, WITH A FEATHERED EDGE: each 10 cm voxel
// compares its own fixed draw (and a slow churn) against the cover, so a patch
// is solid white inside and breaks up voxel by voxel toward its edge -- not a
// hard step that followed the noise's lattice as a staircase
// depth = metres of water under the point (see foamBedDepth in TraceRadiance):
// solid at the waterline, thinning voxel by voxel as the water deepens, so the
// foam has dissolved before the band's own edge (water 60 cm deep, a terrain
// staircase) could show as a square border
float foamMix(float2 p, float t, float depth)
{
    // ON THE 10 CM GRID, ALWAYS (user: "the foam has to remain on the 10cm grid
    // at all times and if its earased it has to be so on the grid"): every
    // input is the VOXEL's -- its centre -- so a voxel is foam or water whole,
    // and comes and goes whole. (The cover was read at the pixel, so a foam
    // edge could cut through the middle of a voxel.) `depth` is the bank's
    // distance, already taken at the voxel centre (foamShoreReach).
    const float2 cell = floor(p / kVoxelM);
    const float2 pc = (cell + 0.5f) * kVoxelM;
    // AN INTEGER HASH, NOT frac(sin(...)) (2026-10-06, user: "the foam doesnt
    // appear to be scattered anymore"): the cell index is ~177,000 at the
    // tropics beaches, sin() was handed ~3e7 and a float's sin there is not a
    // random draw -- neighbouring voxels came out alike and the scattered band
    // drew as one solid white line (seen in stills at 17708 2685). wHash2 is
    // the caustics' integer hash and is the same at any distance from 0,0.
    const float hsh = wHash2(cell);
    const float cover = foamCover(pc, t);
    // THE BANK'S FOAM LAPS: a slow swell of reach, out of step along the shore
    // (its phase from the cover's own low octave), so the line breathes in and
    // out a voxel at a time instead of standing still
    const float lap = 0.5f + 0.5f * sin(t * 1.1f + wNoise2(pc * 0.12f) * 9.0f);
    // SCATTERED, NOT A SOLID OUTLINE (user 2026-10-06: "can you scatter the foam
    // at the edges instead of having a solid white outline"): the row at the
    // bank was 55-100% foam whatever the cover said, so it read as a white
    // line. Now even the waterline follows the drifting cover -- clumps where
    // it is up (~80%), single voxels where it is not (~18%) -- and the chance
    // falls away smoothly to nothing by 0.9 m from the bank.
    const float reach = saturate(1.0f - depth / 0.9f);
    const float clump = cover * (0.55f + 0.45f * lap);
    // (thinned the same evening -- "still isnt scattered": a high-cover stretch was
    // ~70% of the first row, still a line; now at most ~55%, ~12% between clumps)
    // DOUBLED (user 2026-10-07: "double the density of the foam at the edges of
    // water. keep it scattered though"): ~24% between clumps, and capped at
    // kFoamDensityCap inside one so even the thickest clump keeps water between
    // its voxels -- doubling the old 62% peak would have been the solid line again
    const float inside = reach * reach * min(kFoamDensityCap, 2.0f * (0.12f + 0.50f * clump));
    const float churn = 0.5f + 0.5f * sin(t * 2.3f + hsh * 6.2831853f);
    return (0.8f * hsh + 0.2f * churn) < inside ? 1.0f : 0.0f;
}

// -- FOAM WITH DEPTH (user 2026-10-06: "make the foam at the edges more
//    exagerated. can you give the foam depth?") ------------------------------
// The shore band's foam stands up off the water as real 10 cm voxels: each
// column of a clump 0..kFoamMaxVox tall, rising and settling on its own slow
// phase. CLUMPS, never the whole band: a lifted unbroken band all round a lake
// is a kerb (see foamLiftVox in voxelworld.h, which is 0 for that reason).
static const int kFoamMaxVox = 1;   // ONE VOXEL over the water (user 2026-10-06: "sitting above the water by 1 voxel")
int foamVoxAt(float2 cellCentre, float t)
{
    const float cover = foamCover(cellCentre, t);
    if (cover <= 0.0f) return 0;
    const float2 cell = floor(cellCentre / kVoxelM);
    const float hsh = wHash2(cell);   // integer -- see foamMix
    const float w = 0.6f + 0.4f * sin(t * 1.3f + hsh * 6.2831853f);
    // the same feathered edge, and the tallest stacks in the thick of a patch
    if (hsh * 0.85f + 0.15f * w > cover) return 0;
    const float v = cover * w;
    return int(clamp(1.0f + (v - 0.35f) * 4.0f, 1.0f, float(kFoamMaxVox)));
}

// A ray coming down onto the band at tHit (the flat water at height `lid`):
// walk the 10 cm columns over the last kFoamMaxVox voxels of its fall and meet
// the first foam box -- its top, or its side.
// THE FOAM MAP round the eye (level 0's square): metres from p's column to the
// bank, -1 on the bank (no water to foam on), -2 off the map
float foamBankAt(float2 p)
{
    const float4 g = gParams.waterGrid[0];
    if (g.w <= 0.0f) return -2.0f;
    const int2 c = int2(floor((p - g.xy) / g.z));
    if (any(c < 0) || any(c >= int(kGridRes))) return -2.0f;
    return gWaterBank0.Load(int3(c, 0));
}

// IS THIS VOXEL FOAM -- asked of the voxel's centre and the map alone, so every
// ray that meets it gets the same answer and it comes and goes whole
bool foamOnAt(float2 cc, float t)
{
    const float bank = foamBankAt(cc);
    if (bank < 0.0f) return false;
    return foamMix(cc, t, bank) > 0.5f;
}

bool marchFoam(float3 o, float3 d, float tHit, float lid, float t, out float tOut, out float3 n)
{
    tOut = tHit;
    n = float3(0.0f, 1.0f, 0.0f);
    const float H = float(kFoamMaxVox) * kVoxelM;
    const float t0 = max(tHit - H / max(-d.y, 1e-3f), 0.0f);
    const float3 p0 = o + d * t0;
    int2 c = int2(floor(p0.xz / kVoxelM));
    const int2 st = int2(d.x >= 0.0f ? 1 : -1, d.z >= 0.0f ? 1 : -1);
    const float2 dd = float2(abs(d.x) > 1e-6f ? d.x : 1e-6f, abs(d.z) > 1e-6f ? d.z : 1e-6f);
    const float2 nextB = (float2(c) + float2(st.x > 0 ? 1.0f : 0.0f, st.y > 0 ? 1.0f : 0.0f)) * kVoxelM;
    float2 tMax = (nextB - o.xz) / dd;
    const float2 tDelta = kVoxelM / abs(dd);
    float tc = t0;
    int axis = -1;
    for (int i = 0; i < 96 && tc <= tHit; ++i)
    {
        const int hv = foamOnAt((float2(c) + 0.5f) * kVoxelM, t) ? 1 : 0;   // one voxel, from the map
        // A SOLID VOXEL, NO GAPS (user 2026-10-06: "make the foam voxel a solid
        // white voxel"): the window starts exactly at the voxel's top, so the
        // whole march runs inside the one-voxel slab -- any foam cell the ray is
        // in IS a hit. The first cell is met on its top, every later one on the
        // side it came in through. (A tTop >= tc test here lost to rounding in
        // the first cell, and its top drew as see-through water squares.)
        if (hv > 0)
        {
            tOut = tc;
            if (axis >= 0) n = axis == 0 ? float3(-float(st.x), 0.0f, 0.0f) : float3(0.0f, 0.0f, -float(st.y));
            return true;
        }
        if (tMax.x < tMax.y)
        {
            tc = tMax.x;
            tMax.x += tDelta.x;
            c.x += st.x;
            axis = 0;
        }
        else
        {
            tc = tMax.y;
            tMax.y += tDelta.y;
            c.y += st.y;
            axis = 1;
        }
    }
    return false;
}

// -- DUCKWEED (user 2026-09-29: "make edits to the swamp to make it seem more
//    swampy", with photographs of still water under cypress, half of it
//    carpeted green) ---------------------------------------------------------
// Floating mats on the swamp's still water: a low-frequency mask decides where
// (patches ~8-20 m, gathering on the shore band, where a real mat is blown and
// held), and a per-cell hash breaks the edge into voxels. Cells grow with range
// like the foam's, so a far mat is a flat colour, not a sparkle. Returns 0..1
// how far INSIDE a mat this point is (0 = open water). Static: duckweed drifts
// over hours, not seconds.
float duckweedAt(float2 p, float rangeM, bool shore)
{
    const float cellM = featureSizeM(rangeM, kVoxelM);
    const float2 c = (floor(p / cellM) + 0.5f) * cellM;
    // PATCHY (user 2026-09-29: "split up the moss in the water a bit more. I
    // want it to be more patchy"): three octaves, the fine one heavy -- ~22 m
    // says where mats gather, ~6 m splits them into rafts, ~2 m cuts leads of
    // open water through each raft.
    const float mask = 0.42f * wNoise2(c * 0.045f + float2(31.7f, 5.3f)) +
                       0.33f * wNoise2(c * 0.17f + float2(-8.1f, 17.9f)) +
                       0.25f * wNoise2(c * 0.55f + float2(4.4f, -12.6f));
    // the hash only breaks the EDGE: +-0.025 against a mask that moves 0.1 per
    // metre, so a mat is solid inside and ragged by a voxel or two at its rim
    const float ragged = (wHash2(floor(p / cellM) + float2(911.0f, 173.0f)) - 0.5f) * 0.07f;   // loose flecks at a raft's rim
    const float gate = shore ? 0.445f : 0.515f;   // ~14% of open water (as before the split), more along the banks
    return saturate((mask + ragged - gate) * 8.0f);
}

// ...AND THE SPECKS IN THE WATER: silt and plankton -- as 10 cm VOXELS (user 2026-10-14: "the particles should be 10cm
// voxels", "everything in the game should be 10cm voxels with the exception of the water"): one cube, 10 cm a side, in
// about a fifth of the 1.5 m cells the view's first metres cross, each drifting on its own slow loop. The NEAREST cube the
// ray meets before segM: its distance in .w (< 0: none) and the face it hit in .xyz.
float4 waterParticleVoxel(float3 o, float3 d, float segM, float t)
{
    const float kCell = 1.5f, kHalf = 0.05f;
    float best = -1.0f;
    float3 nBest = float3(0.0f, 1.0f, 0.0f);
    const float3 inv = 1.0f / float3(abs(d.x) < 1e-6f ? 1e-6f : d.x, abs(d.y) < 1e-6f ? 1e-6f : d.y, abs(d.z) < 1e-6f ? 1e-6f : d.z);
    [loop]
    for (int i = 0; i < 12; ++i)
    {
        const float ts = 0.3f + (float(i) + 0.5f) * (segM - 0.3f) / 12.0f;
        if (ts >= segM) break;
        const float3 c = floor((o + d * ts) / kCell);
        const float h0 = wHash2(c.xz + c.y * float2(17.31f, 5.77f));
        if (h0 > 0.2f) continue;
        const float h1 = wHash2(c.xz * 1.37f + c.y * float2(3.1f, 11.9f)), h2 = wHash2(c.zx * 0.71f + c.y * 7.3f);
        // (TWICE THE SWAY, THE SAME PACE -- user 2026-12-01: "double the motion sway of the underwater particles. dont increase
        //  the speed, just distance": 0.15 -> 0.30 m at the same rates; the rest spot drawn to the cell's middle (0.35..1.15 m
        //  of its 1.5) so the wider loop stays inside the cell the march reads it from)
        const float3 drift = 0.30f * float3(sin(t * 0.21f + h1 * 6.28f), sin(t * 0.17f + h2 * 6.28f), cos(t * 0.19f + h0 * 31.4f));
        const float3 mid = (c + float3(h0 * 5.0f, h1, h2) * 0.533f + 0.233f) * kCell + drift;
        // the cube [mid - 5 cm, mid + 5 cm], slabs
        const float3 t0 = (mid - kHalf - o) * inv, t1 = (mid + kHalf - o) * inv;
        const float3 tn = min(t0, t1), tf = max(t0, t1);
        const float tin = max(max(tn.x, tn.y), tn.z), tout = min(min(tf.x, tf.y), tf.z);
        if (tin > tout || tin <= 0.2f || tin >= segM) continue;
        if (best < 0.0f || tin < best)
        {
            best = tin;
            nBest = tn.x >= tn.y && tn.x >= tn.z ? float3(-sign(d.x), 0.0f, 0.0f)
                  : tn.y >= tn.z ? float3(0.0f, -sign(d.y), 0.0f) : float3(0.0f, 0.0f, -sign(d.z));
        }
    }
    return float4(nBest, best);
}

// THE CAUSTICS' CLOCK, in steps (2026-11-17, see the bed's caustics in Trace.cs.slang): the water's time held for 1/8 s
float cauClock() { return floor(gParams.waterTime * 8.0f) / 8.0f; }

float waterCaustic(float2 p, float t, float scale)
{
    // scale < 1 stretches the webs, which is what keeps them resolvable far
    // away. It is 1 at close range, so nothing about the near look moves.
    const float n1 = wNoise2(p * (0.9f * scale) + float2( t * 0.275f, t * 0.170f));
    const float n2 = wNoise2(p * (1.1f * scale) + float2(-t * 0.235f, t * 0.145f));
    return pow(saturate(1.0f - abs(n1 - n2) * 2.6f), 5.0f);
}

// ===========================================================================
// WATER v3 -- THE WATER AS VOXEL COLUMNS (2026-10-06, user: "voxelize the sea
// of thieves water to the 10cm format").
//
// render/watergrid.h keeps three nested levels of columns round the eye (10 cm
// over 102 m, 40 cm over 410 m, 1.6 m over 1.6 km), each column's water TOP
// rebuilt every frame from an FFT ocean (render/oceanfft.h) and floored to
// 10 cm, with a MAX pyramid over them. A ray walks the pyramid: wherever a
// cell's highest water is below the ray across the whole cell, the cell is
// passed in one step, however big; only where the ray comes down to the water
// does it go finer, and at the bottom it meets one column -- a voxel box, its
// top or its side. There is no lid under any of it: the troughs go as deep as
// the water does.
// ===========================================================================
Texture2D<float> gWaterTops0;
Texture2D<float> gWaterTops1;
Texture2D<float> gWaterTops2;
Texture2D<float> gWaterFoam0;     // each level's foam a column (the surf's, or the wave model's); -1: the ocean's
Texture2D<float> gWaterFoam1;
Texture2D<float> gWaterFoam2;
Texture2D<float> gWaterBed0;      // each level's bed (the ground's top face): a column of water has a FLOOR
Texture2D<float> gWaterBed1;
Texture2D<float> gWaterBed2;
Texture2D<float2> gWaterLip0;
Texture2D<float> gWaterBank0;     // level 0's shore-foam map: metres to the bank, -1 on it (render/watergrid.h)     // level 0's barrels: (the water's top under the lip, the lip's underside), or none
Texture2D<float4> gOceanDisp0;
Texture2D<float4> gOceanDisp1;
Texture2D<float4> gOceanDisp2;
SamplerState gOceanSamp;

bool oceanOn() { return (V2_DIAG_OFF & 2) == 0 && (gParams.waterFlags & kWFOcean) != 0u && gParams.oceanInfo.z > 0.5f; }   // (bit 2: the self-test's water-off run)

float gridTop(int L, int2 c, int m)
{
    if (L == 0) return gWaterTops0.Load(int3(c, m));
    if (L == 1) return gWaterTops1.Load(int3(c, m));
    return gWaterTops2.Load(int3(c, m));
}

// A COLUMN'S FLOOR (2026-10-06, user: "the water also seems to render down to
// the bottom of the world ... this was fine on v1 water"): water stands from
// its bed to its top, not from minus infinity -- wherever no ground was drawn
// in front (the world's edge, past the drawn distance, a hole) the columns
// hung to the bottom of the world. 0 = not bound yet: no floor.
float gridBed(int L, int2 c)
{
    if (L == 0) return gWaterBed0.Load(int3(c, 0));
    if (L == 1) return gWaterBed1.Load(int3(c, 0));
    return gWaterBed2.Load(int3(c, 0));
}

// The finest live level holding p, and its column there.
bool gridColumn(float2 p, out int L, out int2 c)
{
    L = 0;
    c = int2(0, 0);
    [unroll]
    for (int l = 0; l < 3; ++l)
    {
        const float4 g = gParams.waterGrid[l];
        if (g.w <= 0.0f) continue;
        const int2 cc = int2(floor((p - g.xy) / g.z));
        if (all(cc >= 0) && all(cc < int(kGridRes)))
        {
            L = l;
            c = cc;
            return true;
        }
    }
    return false;
}

float gridTopAt(float2 p)
{
    int L;
    int2 c;
    return gridColumn(p, L, c) ? gridTop(L, c, 0) : kGridNoWater;
}

// The highest water anywhere in the grid: the top of each live pyramid.
float gridMax()
{
    float m = kGridNoWater;
    if (gParams.waterGrid[0].w > 0.0f) m = max(m, gWaterTops0.Load(int3(0, 0, 10)));
    if (gParams.waterGrid[1].w > 0.0f) m = max(m, gWaterTops1.Load(int3(0, 0, 10)));
    if (gParams.waterGrid[2].w > 0.0f) m = max(m, gWaterTops2.Load(int3(0, 0, 10)));
    return m;
}

// The ray's stretch over level L's square, as (enter, exit); exit < enter if none.
float2 gridSpan(int L, float3 o, float3 d)
{
    const float4 g = gParams.waterGrid[L];
    if (g.w <= 0.0f) return float2(1.0f, -1.0f);
    const float side = g.z * float(kGridRes);
    const float2 dd = float2(abs(d.x) > 1e-8f ? d.x : 1e-8f, abs(d.z) > 1e-8f ? d.z : 1e-8f);
    const float2 ta = (g.xy - o.xz) / dd, tb = (g.xy + side - o.xz) / dd;
    const float2 lo = min(ta, tb), hi = max(ta, tb);
    return float2(max(lo.x, lo.y), min(hi.x, hi.y));
}

// ONE LEVEL, over [t0, t1]. `fromStart`: t0 is where the ray begins, so a
// column it begins inside is its own and is stepped out of, not hit.
bool traceLevel(int L, float3 o, float3 d, float t0, float t1, bool fromStart, out float tHit, out float3 n)
{
    tHit = 0.0f;
    n = float3(0.0f, 1.0f, 0.0f);
    const float4 g = gParams.waterGrid[L];
    float t = t0;
    int m = 6;
    int axis = abs(d.x) > abs(d.z) ? 0 : 1;
    // A RAY HANDED OVER FROM ANOTHER LEVEL is not crossing a step: the first
    // column of a level is entered from that level's water, which held the same
    // height, so it is stepped through like the ray's own -- or every level's
    // edge stands as a wall wherever its columns round a voxel higher
    bool crossed = false;
    for (int it = 0; it < 1024 && t < t1; ++it)
    {
        const float3 p = o + d * t;
        const float cs = g.z * float(1u << uint(m));
        const int res = int(kGridRes >> uint(m));
        // OFF THE LEVEL'S EDGE: done with it. (A clamp here handed the edge
        // column's water to every step past the edge -- walls of glass standing
        // over the land along every level's border.)
        const int2 c = int2(floor((p.xz - g.xy) / cs));
        if (any(c < 0) || any(c >= res)) return false;
        const float hmax = gridTop(L, c, m);
        const float2 cmin = g.xy + float2(c) * cs, cmax = cmin + cs;
        const float tx = d.x > 0.0f ? (cmax.x - o.x) / d.x : (d.x < 0.0f ? (cmin.x - o.x) / d.x : 1e30f);
        const float tz = d.z > 0.0f ? (cmax.y - o.z) / d.z : (d.z < 0.0f ? (cmin.y - o.z) / d.z : 1e30f);
        // NEVER BEHIND THE RAY: one that starts exactly on a cell edge and heads
        // back across it (an eye on a whole metre, every ray leaving a voxel face)
        // is 0 from that edge, and stepping "past" it put it back where it was --
        // round and round until the steps ran out, its water never found
        const float tExit = max(min(min(tx, tz), t1), t);
        const float yA = o.y + d.y * t, yB = o.y + d.y * tExit;
        if (min(yA, yB) > hmax)
        {
            // all this cell's water is below the ray here: past it in one step
            axis = tx < tz ? 0 : 1;
            t = tExit + 1e-4f + abs(tExit) * 1e-6f;
            crossed = true;
            // UP ONLY AS FAR AS THE STEP LEFT ITS PARENTS. Climbing one level
            // after every step and coming straight back down spent three
            // iterations a column; a ray crossing a trough at a low angle ran
            // out of them and gave up -- the trough drawn as the old flat lid,
            // and the ray carried on under the water into the next level,
            // whose columns it met side-on as a wall along that level's edge.
            int2 cn = int2(floor((o.xz + d.xz * t - g.xy) / cs));
            int2 co = c;
            while (m < 9 && any((cn >> 1) != (co >> 1)))
            {
                ++m;
                cn >>= 1;
                co >>= 1;
            }
            continue;
        }
        if (m > 0)
        {
            --m;
            continue;
        }
        // A BARREL (water v5): solid to `base`, air to the lip's underside, solid
        // to hmax. The ray meets the first boundary it crosses in the cell, or
        // passes through the air under the lip to the next column.
        if (L == 0)
        {
            const float2 lp = gWaterLip0.Load(int3(c, 0));
            if (lp.x > kGridNoWater + 1.0f)
            {
                const float base = lp.x, lipB = lp.y;
                const float floorY = gridBed(L, c);
                const bool inside = (yA <= base && (floorY == 0.0f || yA >= floorY - 1e-3f)) || (yA >= lipB && yA <= hmax);
                if (inside)
                {
                    if (!crossed)
                    {
                        axis = tx < tz ? 0 : 1;
                        t = tExit + 1e-4f + abs(tExit) * 1e-6f;
                        crossed = true;
                        continue;
                    }
                    tHit = t;
                    n = axis == 0 ? float3(-sign(d.x), 0.0f, 0.0f) : float3(0.0f, 0.0f, -sign(d.z));
                    return true;
                }
                if (d.y < 0.0f)
                {
                    const float yPlane = yA > hmax ? hmax : base;   // onto the lip's top, or the water under it
                    if (yB <= yPlane)
                    {
                        tHit = (yPlane - o.y) / d.y;
                        n = float3(0.0f, 1.0f, 0.0f);
                        return true;
                    }
                }
                else if (d.y > 0.0f && yB >= lipB)
                {
                    tHit = (lipB - o.y) / d.y;   // up into the lip from the barrel
                    n = float3(0.0f, -1.0f, 0.0f);
                    return true;
                }
                // through the barrel's air: on
                axis = tx < tz ? 0 : 1;
                t = tExit + 1e-4f + abs(tExit) * 1e-6f;
                crossed = true;
                continue;
            }
        }
        // ONE COLUMN, and the ray is under its top somewhere in it -- but under
        // its FLOOR too it is no water at all: on to the next column
        const float floorY = gridBed(L, c);
        if (yA <= hmax && floorY != 0.0f && yA < floorY - 1e-3f && (d.y <= 0.0f || o.y + d.y * tExit < floorY))
        {
            axis = tx < tz ? 0 : 1;
            t = tExit + 1e-4f + abs(tExit) * 1e-6f;
            crossed = true;
            continue;
        }
        if (yA <= hmax)
        {
            if (!crossed)   // the column the ray began in: step out of it
            {
                axis = tx < tz ? 0 : 1;
                t = tExit + 1e-4f + abs(tExit) * 1e-6f;
                crossed = true;
                continue;
            }
            tHit = t;   // it came in through a side
            n = axis == 0 ? float3(-sign(d.x), 0.0f, 0.0f) : float3(0.0f, 0.0f, -sign(d.z));
            return true;
        }
        tHit = (hmax - o.y) / d.y;   // it falls through the top (d.y < 0 here)
        n = float3(0.0f, 1.0f, 0.0f);
        return true;
    }
    return false;
}

// THE RAY OVER THE WHOLE GRID, nearest first. From where it is, the ray takes
// the finest level holding it, walks that level to its edge or to where a
// finer level begins -- whichever comes first -- and goes on from there.
// (It sorted the levels' edges into pieces first, and a piece that began at
// the eye was handed to a COARSE level: the 1.6 m columns' water stood in
// front of the camera as walls of glass. No sort, no pieces, nothing to hand
// over wrongly.)
bool traceWaterGrid(float3 o, float3 d, float ta, float tb, out float tHit, out float3 n)
{
    tHit = 0.0f;
    n = float3(0.0f, 1.0f, 0.0f);
    const float2 span[3] = { gridSpan(0, o, d), gridSpan(1, o, d), gridSpan(2, o, d) };
    float t = ta;
    for (int step = 0; step < 6 && t < tb; ++step)
    {
        // the finest level whose square holds the ray just past t
        const float tp = t + 1e-3f;
        int L = -1;
        if (span[2].x <= tp && tp < span[2].y) L = 2;
        if (span[1].x <= tp && tp < span[1].y) L = 1;
        if (span[0].x <= tp && tp < span[0].y) L = 0;
        float end = tb;
        if (L < 0)
        {
            // outside every square: on to the next one the ray enters, if any
            float next = tb;
            [unroll]
            for (int l = 0; l < 3; ++l)
                if (span[l].x > t && span[l].x < span[l].y) next = min(next, span[l].x);
            if (next >= tb) return false;
            t = next;
            continue;
        }
        end = min(end, span[L].y);
        [unroll]
        for (int l = 0; l < 3; ++l)
            if (l < L && span[l].x > t && span[l].x < span[l].y) end = min(end, span[l].x);
        const bool skip = (gParams.oceanInfo.w > 2.5f && gParams.oceanInfo.w < 3.5f && L != 0) ||   // debug 3: level 0 only
                          (gParams.oceanInfo.w > 3.5f && L == 0);                                    // debug 4: levels 1-2 only
        if (!skip && traceLevel(L, o, d, t, end, t <= ta + 1e-6f, tHit, n)) return true;
        t = end;
    }
    return false;
}

// FOAM where the ocean folded (render/oceanfft.h), for the open sea -- a lake's
// third-height waves rarely fold, and the place fades it the same way
float oceanFoamAt(float2 p)
{
    const float f = gOceanDisp0.SampleLevel(gOceanSamp, p / kOceanTile0, 0.0f).w +
                    gOceanDisp1.SampleLevel(gOceanSamp, p / kOceanTile1, 0.0f).w +
                    gOceanDisp2.SampleLevel(gOceanSamp, p / kOceanTile2, 0.0f).w;
    const float sea = tropicsSeaAt(p.x);
    return saturate(f) * lerp(0.15f, 1.0f, sea);
}

// THE SURF'S FOAM AS VOXELS, AT THE WATER'S EDGES ONLY (2026-10-06, user: "the
// shore foam is creating light white voxels inside the water. remove that.
// foam voxels should only form at the edges of the water"): a column is white
// where the water meets dry ground -- the waterline, drawn as one line -- or
// where the surf marks a breaking front; nowhere else. (It was a per-column
// random threshold, which turned every faint foam value into white voxels
// sprinkled through the water.)
bool gridDryAt(int L, int2 c)
{
    if (any(c < 0) || any(c >= int(kGridRes))) return false;
    return gridTop(L, c, 0) <= kGridNoWater + 1.0f;
}
float surfFoamAt(int L, int2 c, float2 p)
{
    const float f = L == 0 ? gWaterFoam0.Load(int3(c, 0)) : (L == 1 ? gWaterFoam1.Load(int3(c, 0)) : gWaterFoam2.Load(int3(c, 0)));
    if (f < -1.5f) return 0.0f;   // -2: still water (lakes, ponds): no foam at all
    if (f < 0.0f) return f;       // -1: the open sea past the surf: the ocean's foam
    // SCATTERED, NOT A LINE (2026-10-06, user: "the foam on the water still isnt
    // scattered. scatter them"): the waterline was EVERY column beside dry ground,
    // an unbroken white kerb down the whole beach, and a breaking front was white
    // to a hard edge at f = 0.5. Now each column draws once against a density --
    // the shore foam's own drifting clumps (foamCover) at the waterline, the
    // whitewater's strength out at the fronts -- so it gathers in patches and
    // breaks up into single voxels at their edges. Per column and its centre
    // only: a column is foam or water whole (the 10 cm rule).
    const float4 g = gParams.waterGrid[L];
    const float2 pc = g.xy + (float2(c) + 0.5f) * g.z;
    const float t = gParams.waterTime;
    const float hsh = wHash2(float2(c) + floor(g.xy / g.z));   // integer, and the WORLD cell -- see foamMix
    const float draw = 0.8f * hsh + 0.2f * (0.5f + 0.5f * sin(t * 2.3f + hsh * 6.2831853f));
    float density;
    if (gridDryAt(L, c + int2(1, 0)) || gridDryAt(L, c - int2(1, 0)) || gridDryAt(L, c + int2(0, 1)) || gridDryAt(L, c - int2(0, 1)))
    {
        if (!(f > 0.0f || L == 0)) return 0.0f;   // the waterline
        const float lap = 0.5f + 0.5f * sin(t * 1.1f + wNoise2(pc * 0.12f) * 9.0f);
        density = 0.10f + 0.50f * foamCover(pc, t) * (0.55f + 0.45f * lap) + 0.10f * saturate(f);
    }
    else
    {
        // whitewater and the swash's sheet: CLUMPED by the same drifting cover,
        // not by strength alone -- the swash marks its whole sheet ~1.0, and a
        // density of 0.9 there was a solid white band a metre wide up the sand
        // (seen in a still at the user's beach, 17708 2685)
        density = smoothstep(0.3f, 1.0f, f) * (0.15f + 0.55f * foamCover(pc, t));
    }
    // DOUBLED, CAPPED (2026-10-07) -- see kFoamDensityCap
    density = min(kFoamDensityCap, 2.0f * density);
    return draw < density ? 1.0f : 0.0f;
}

// THE HIT, as the water branch of traceRadiance would make it: a dielectric
// voxel face of the column at t -- its top, or a step side darkened as v1 does.
Hit waterColumnHit(float3 o, float3 d, float t, float3 n, Hit h, float tEnd = 1.0f)
{
    h.hit = true;
    h.t = t;
    h.p = o + d * t;
    h.ng = n;
    h.ns = n;
    h.held = false;
    h.hurt = 0.0f;
    h.fade = 0.0f;
    h.moved = float3(0.0f);
    h.mtl = 0u;
    // THE SURFACE THE MEDIUM IS MEASURED FROM: this column's own top
    int L;
    int2 c;
    h.waterTop = gridColumn(h.p.xz, L, c) ? gridTop(L, c, 0) : h.p.y;
    if (L == 0)
    {
        const float2 lp = gWaterLip0.Load(int3(c, 0));
        if (lp.x > kGridNoWater + 1.0f && h.p.y < lp.y - 0.05f) h.waterTop = lp.x;   // under a barrel
    }
    h.mat.type = MAT_DIELECTRIC;
    h.mat.ior = 1.333f;
    h.mat.roughness = 0.0f;
    const bool side = abs(n.y) < 0.5f;
    h.mat.albedo = side ? float3(0.74f) : float3(1.0f);
    // FOAM: the wave model's where it runs -- whitewater on tops and on the
    // breaking fronts' sides alike -- the ocean's folded crests elsewhere
    const float surfFoam = waterOn(kWFFoam) ? surfFoamAt(L, c, h.p.xz - (side ? n.xz * 0.05f : float2(0.0f))) : 0.0f;
    h.foam = surfFoam >= 0.0f ? surfFoam : ((!side && waterOn(kWFFoam)) ? oceanFoamAt(h.p.xz) : 0.0f);
    // V2_WATER_DEBUG: opaque, top green / side red, brighter the finer the level
    if (gParams.oceanInfo.w > 0.5f)
    {
        h.mat.type = MAT_OPAQUE;
        h.mat.roughness = 1.0f;
        const float b = L == 0 ? 1.0f : L == 1 ? 0.55f : 0.25f;
        h.mat.albedo = float3(saturate(t / max(tEnd, 1e-3f)), side ? 1.0f : 0.0f, saturate((h.p.y - 15.0f) / 15.0f)) * b;
        h.foam = 0.0f;
    }
    return h;
}

// ---------------------------------------------------------------------------
// THE v1.6 WATER SURFACE -- TraceRadiance's lake branch, moved here whole (2026-10-11, user:
// "can you also literally just import v1.6 water into our pine forest? its close, but not
// exact"). h is a hit on a lake's still surface (topFace: a POS_Y face); foamBand: v1.6's
// kFoam shore band. The meshed lakes (TraceRadiance) and the streamed ground's lakes
// (TraceGround's groundHit) both shade through this one function, so they cannot drift.
// ---------------------------------------------------------------------------
Hit v16WaterSurface(float3 o, float3 d, Hit h, bool topFace, bool foamBand)
{
    // THE QUAD IS THE STILL SURFACE, and it is recorded BEFORE the march
    // moves h.p off it -- see Hit::waterTop for what reading the global
    // instead cost.
    h.waterTop = h.p.y;
    // A DUCKWEED MAT IS NOT WATER TO LOOK AT: opaque, rough, flat -- no
    // swell, no ripple, no mirror. Only on the swamp's still water, only
    // from above. See duckweedAt.
    if (topFace && d.y < 0.0f && swampStillAt(h.p.x) > 0.5f)
    {
        const float dw = duckweedAt(float2(h.p.x, h.p.z), h.t, foamBand);
        if (dw > 0.5f)
        {
            const float2 cell = floor(float2(h.p.x, h.p.z) / featureSizeM(h.t, kVoxelM));
            const float v = wHash2(cell + float2(47.0f, 3.0f));
            h.ns = float3(0.0f, 1.0f, 0.0f);
            h.ng = float3(0.0f, 1.0f, 0.0f);
            h.mat.type = MAT_OPAQUE;
            h.mat.albedo = lerp(float3(0.32f, 0.46f, 0.07f), float3(0.46f, 0.55f, 0.12f), v);   // duckweed's yellow-green
            h.mat.roughness = 0.85f;
            h.mat.specular = 0.02f;
            h.mat.translucency = 0.0f;
            h.mat.alpha = 1.0f;
            h.waterTop = 0.0f;   // an opaque mat, not a surface to refract through
            return h;
        }
    }
    bool wSide = false;   // the march may land on a vertical step between crests
    bool foamVox = false;   // the ray met one of the foam's standing voxels
    // THE FOAM'S TWO QUESTIONS, asked once at the hit: is this real water (not
    // a flat lying level with the ground), and how far is the bank
    bool foamWater = false;
    float foamBank = 1.0f;
    // ON THE MAP (within ~50 m): the foam is real voxels one above the water,
    // decided per voxel from WaterGrid's bank map -- every water top there
    // looks for them. Off it, the flat foam below, from the probes.
    const float foamBk = (topFace && waterOn(kWFFoam) && !oceanOn()) ? foamBankAt(float2(h.p.x, h.p.z)) : -2.0f;
    const bool foamMap = foamBk > -1.5f;
    // (perf: foamMix makes no foam past 0.75 m from the bank, and a voxel one
    // high is only met within 0.1 m / slope before the water -- open water
    // skips the march; 2026-10-06 FPS check vs f551b3f5)
    const bool foamNear = foamMap && foamBk < 0.9f + kVoxelM * length(d.xz) / max(-d.y, 1e-3f);
    if (foamBand && topFace && waterOn(kWFFoam) && !oceanOn() && !foamMap)
    {
        // ...asked of the VOXEL, at its centre, so a whole voxel answers
        // alike (the 10 cm rule -- see foamMix)
        // PAST THE MAP: the shore band's own foam, patchy, as v1.6 drew
        // it -- no probes (see the note where they were)
        foamWater = true;
        foamBank = 0.5f;
    }
    // THE SURFACE IS BOTH: VOXEL CRESTS FOR SHAPE, A NORMAL FOR MOTION.
    //
    // Each alone fails, and the two failures are opposite.
    //
    // A NORMAL ALONE is a bump map on a mirror. The shading says "wave"
    // and the silhouette says "plane", and at a grazing angle the eye
    // believes the silhouette -- which is what made this read as
    // corrugated iron.
    //
    // GEOMETRY ALONE CANNOT MOVE. VoxelTerrain::waveVox raises the water
    // column 0..waveVoxMax, so at 10 cm a column has THREE possible
    // heights. Advancing it re-meshes the lake into another still frame;
    // there is no smooth motion available at this quantisation whatever
    // the update rate, and staggering the re-mesh across chunks puts
    // neighbours at different phases and tears the surface at chunk seams.
    // Both were measured, and both looked worse than the problem.
    //
    // So the crests are STATIC and give the surface its real shape and
    // silhouette, and this perturbation moves continuously on top of them.
    // It is no longer tilting a flat quad -- it is tilting a surface that
    // already has geometry -- which is why it does not read as corduroy
    // any more. And it costs nothing: no re-mesh, no BLAS rebuild, no
    // phase seam. The clock is gParams.waterTime, a wall clock, so
    // scrubbing the sun does not run the sea backwards.
    //
    // THE RIPPLE KEYS OFF THE FACE. A lake's TOP is what has a wave on it;
    // its sides are vertical and a y-up ripple normal on them would tilt
    // the surface into the bank and refract sideways.
    if (topFace)
    {
        // DOWNWARD RAYS ONLY, which is v1's `rd.y < -0.01`. The march
        // walks back up the ray to look for a crest standing over the
        // flat surface, and that only makes sense for a ray coming down
        // onto the water. A ray leaving from underneath keeps the flat
        // top it already found.
        bool marched = false;
        // THE SWAMP KEEPS ITS WAVES (user 2026-09-28: "the swamp water doesnt
        // seem to carry the animated waves on top. bring them back. the
        // brown color is good though"). They were switched off west of the
        // seam for a few hours; only the blackwater medium stays its own.
        // ...BUT NOT THE SWAMP'S FAR SWELL (user 2026-09-28: "the swamp
        // terrain has these odd lines of water and empty terrain"). The
        // march's crest cell GROWS with range (featureSizeM), so past the
        // distance where a voxel drops under a pixel the crests are steps
        // metres wide, and their SIDES mirror the sky. On a clear lake that
        // is a bright sea; on blackwater, whose body is nearly black, the
        // sky in those sides is all there is -- grey sheets starting on a
        // hard arc, and on the far ring's chunk staircase. So in the swamp
        // the swell is marched only while a crest is still one voxel, and
        // beyond that the water keeps its moving ripple on a flat lid.
        const bool swampFar = swampStillAt(h.p.x) > 0.5f && featureSizeM(h.t, kVoxelM) > kVoxelM * 1.001f;
        if (waterOn(kWFSwell) && d.y < -0.01f && !swampFar && !oceanOn())   // v3 draws its own columns
        {
            float wt;
            bool ws;
            float3 wn;
            if (marchWaterVoxels(o, d, h.t, h.p.y, gParams.waterTime, wt, ws, wn))
            {
                marched = true;
                h.t = wt;
                h.p = o + d * wt;
                wSide = ws;
                // A STEP SIDE IS VERTICAL AND MUST SAY SO. Left with the
                // quad's y-up normal it refracts sideways into the swell,
                // which is what drew the dark blocky blots across the lake.
                if (ws) { h.ns = wn; h.ng = wn; }
            }
        }
        // -----------------------------------------------------------
        // WHERE THE MARCH FINDS NOTHING, SHADE THE WAVE INSTEAD.
        //
        // The search is bounded -- kWaveSteps columns of lateral travel --
        // and a ray crossing the lake at a grazing angle runs out of them
        // long before it meets the surface. It then fell back to the flat
        // meshed quad, which put a hard line across every lake at exactly
        // the distance the march gave up: near water with voxel steps,
        // far water a mirror. That is "the water got cut in half".
        //
        // Beyond that distance the steps are sub-pixel anyway, so what is
        // lost is a silhouette nobody can resolve -- and the analytic
        // normal is exactly the right thing to spend there instead. It
        // costs four cosines and no march.
        //
        // THIS IS WHY waterNormal IS STILL HERE. With the march succeeding
        // it would argue with real geometry and read as corrugated iron;
        // with the march having found nothing there is no geometry for it
        // to argue with.
        // -----------------------------------------------------------
        // FOAM WITH DEPTH: on the shore band the foam's voxels stand up off
        // the water (TraceWater.slang, marchFoam)
        // (only at the bank: across a whole shelf they stood as one raised slab)
        // (the water panel's "shore foam" turns these off too -- off by default since 2026-10-14)
        if (foamNear && !marched && d.y < -0.01f && waterOn(kWFFoam))
        {
            float tf;
            float3 nf;
            if (marchFoam(o, d, h.t, h.p.y, gParams.waterTime, tf, nf))
            {
                h.t = tf;
                h.p = o + d * tf;
                h.ns = nf;
                h.ng = nf;
                foamVox = true;
            }
        }
        if (!marched && !foamVox && waterOn(kWFRipple))
            h.ns = waterNormal(float2(h.p.x, h.p.z), gParams.waterTime, featureSizeM(h.t, kVoxelM));
        // NO SHADING NORMAL. The surface has real voxel steps now, so the
        // silhouette carries the swell and a smooth Gerstner normal on top
        // of it would only argue with the geometry -- which is the
        // corrugated-iron look this replaced. v1 does the same: flat
        // facets, and the step sides darkened below.
    }
    h.mat.type = MAT_DIELECTRIC;
    h.mat.ior = 1.333f;
    h.mat.roughness = 0.0f;
    // A STEP FACE IS VERTICAL and keeps its flat geometric normal -- a
    // y-up ripple there would tilt it into the swell and refract sideways.
    // v1 darkens it by 0.74: "darker step sides give the swell its
    // silhouette", and that silhouette is the whole reason for marching.
    //
    // SET HERE, AFTER THE DEFAULTS. Setting it inside the branch above put
    // it two lines before `albedo = 1.0` and it was silently undone.
    h.mat.albedo = wSide ? float3(0.74f) : float3(1.0f);
    // ONLY THE TOP OF A SHORE COLUMN CHURNS. A vertical step face is the
    // side of the swell; whitening it would draw a bright rim under every
    // crest, which is the corrugated look the step darkening exists to
    // avoid.
    if (foamVox)
        h.foam = 0.8f;   // one of the map's raised foam voxels, top or side, over any water -- 20% see-through (user 2026-10-06)
    else if (foamBand && topFace && !wSide && waterOn(kWFFoam))
        // (water lying level with the ground -- a flat of wet sand at the line --
        // is not water to foam on: the foam forms where real water begins)
        h.foam = foamVox ? 1.0f : ((!foamMap && foamWater) ? foamMix(float2(h.p.x, h.p.z), gParams.waterTime, foamBank) : 0.0f);
    return h;
}
