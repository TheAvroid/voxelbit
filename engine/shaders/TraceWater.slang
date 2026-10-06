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
// THE WAVE HEIGHT, which is the field waterNormal has always been the
// DERIVATIVE of. Displacement about the mean waterline, in metres.
//
// Same four components, same phases, same deep-water relation -- so the
// surface this returns and the normal that shades it cannot disagree. The
// amplitudes sum to 0.256 m, which is what VoxelTerrain::waveVoxMax has to
// clear.
// ---------------------------------------------------------------------------
float waterHeight(float2 p, float t)
{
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
    sigma = lerp(float3(1.20f, 0.46f, 0.208f), float3(2.4f, 3.3f, 5.2f), t);
    scat = lerp(float3(0.018f, 0.070f, 0.092f), float3(0.030f, 0.026f, 0.010f), t);
    // ...the Gulf off Sanibel: red gone in a couple of metres, green and blue
    // kept, and more scattering -- the milky green-turquoise of shallow water
    // over shell sand
    const float g = tropicsSeaAt(x);
    sigma = lerp(sigma, float3(0.95f, 0.20f, 0.30f), g);
    scat = lerp(scat, float3(0.040f, 0.120f, 0.095f), g);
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
    const float reach = max(kWaveFarM,
                            min(kWaveCrestM / max(abs(rd.y), 0.02f),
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
        const float wh =
            max(baseTop, baseTop + floor(waterHeight(cw, t) / kVoxelM + 0.5f) * kVoxelM);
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

float3 waterNormal(float2 p, float t)
{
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
float foamMix(float2 p, float t)
{
    // ~2 m tongues, in WORLD space so the patches belong to the shore rather
    // than to the camera, drifting far more slowly than the cells twinkle: a
    // shoreline moves, it does not flicker.
    const float gate = smoothstep(0.42f, 0.68f,
                                  wNoise2(p * 0.55f + float2(t * 0.045f, -t * 0.030f)));
    if (gate <= 0.0f) return 0.0f;

    const float cellM = featureSizeM(0.0f, kVoxelM);
    const float2 cell = floor(p / cellM);
    const float hsh = frac(sin(cell.x * 127.1f + cell.y * 311.7f) * 43758.5453f);
    // The sine is what stops the band being a fixed stencil: a cell drifts in
    // and out of churning on its own phase, so the shore boils instead of
    // holding a pattern.
    const float w = 0.55f + 0.45f * sin(t * 1.9f + hsh * 6.2831853f);
    return step(0.35f, hsh * w) * kFoamK * gate;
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

float waterCaustic(float2 p, float t, float scale)
{
    // scale < 1 stretches the webs, which is what keeps them resolvable far
    // away. It is 1 at close range, so nothing about the near look moves.
    const float n1 = wNoise2(p * (0.9f * scale) + float2( t * 0.275f, t * 0.170f));
    const float n2 = wNoise2(p * (1.1f * scale) + float2(-t * 0.235f, t * 0.145f));
    return pow(saturate(1.0f - abs(n1 - n2) * 2.6f), 5.0f);
}
