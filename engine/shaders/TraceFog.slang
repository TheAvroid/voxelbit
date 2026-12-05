// ---------------------------------------------------------------------------
// TraceFog.slang -- part of Trace.cs.slang: the air: aerial perspective, point-light glow, the volume fog and the distance haze.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Aerial perspective, ray-marched through the world volume.
//
// WHY THIS IS A MARCH NOW AND USED TO BE A LOOKUP.
//
// The froxel grid was integrated front to back by a pass of its own, in a grid
// whose z axis WAS the view ray -- so a pixel's fog was a single fetch at its
// own depth. A world volume cannot do that: view rays cross it at every angle,
// so there is no axis to pre-integrate along. The integral has to be taken per
// pixel, here.
//
// That is the honest price of world-anchored fog, and it is not small: one
// fetch becomes kFogSteps of them. What it buys is fog that is the same fog
// from every direction, that does not swim when you turn, and whose brightness
// is not a function of how far you happen to be able to see.
//
// EXPONENTIAL STEPS, WHICH IS WHERE THE FROXEL GRID'S BEST PROPERTY COMES BACK.
// The volume is uniform in space, but the MARCH need not be uniform along the
// ray. Steps grow geometrically with distance, so the first few metres -- where
// a beam through the canopy is actually resolved -- take most of the samples,
// and the far haze, which is smooth, takes the few it needs. The same reasoning
// the old exponential slices used, moved from the storage to the integration.
//
// The transmittance is handed back separately from the composited result so the
// demodulated channels can be attenuated by the SAME number -- fog that
// disagreed between the two would show as a halo the moment the textures were
// multiplied back on.
// ---------------------------------------------------------------------------
static const int kFogSteps = 40;

// Past this, a primary hit keeps one bounce of indirect and no more -- see the
// note in the path loop. Inside the full-detail disc (384 m), so the change of
// path length is under the haze rather than at the far ring's edge.
static const float kFarPathM = 320.0f;


// One sample of the volume: the near cascade if the point is inside it, the far
// one otherwise, nothing past the edge of both. The margin keeps a trilinear
// tap from reaching across the boundary and pulling in the clamped border.
bool fogSampleVolume(float3 p, out float4 s)
{
    s = float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float3 uvw0 = fogWorldToUvw(p, gParams.fogOrigin0, float3(gParams.fogCell0));
    if (fogInside(uvw0, 0.002f)) {
        s = gFogVol0.SampleLevel(gFogSampler, uvw0, 0.0f);
        return true;
    }
    const float3 uvw1 = fogWorldToUvw(p, gParams.fogOrigin1, float3(gParams.fogCell1));
    if (fogInside(uvw1, 0.002f)) {
        s = gFogVol1.SampleLevel(gFogSampler, uvw1, 0.0f);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// WHAT A POINT LIGHT PUTS INTO THE AIR IN FRONT OF IT -- analytically.
//
// (user 2026-09-17: "can you make the spark voxel emit volumetric light like
//  the lightbulbs? this would effect the gun bullet and the spark animation.
//  but they use the same voxel anyway.")
//
// THE FIRST CUT OF THIS WAS A TERM INSIDE THE FOG MARCH AND IT COULD NOT HAVE
// WORKED. Two reasons, and the second is fatal: fogDensity is 0.001 per metre,
// so ten metres of clear air scatters about one per cent and a halo built out
// of it is invisible -- and volFog is switched OFF INDOORS (see tracer.h),
// which is precisely where the lamps and the rifle are. A glow that needs the
// world's haze is a glow that is absent from every room in the map.
//
// SO IT IS ITS OWN MEDIUM AND ITS OWN INTEGRAL. For a point light in a
// homogeneous medium the in-scattered radiance along a ray has a closed form,
// and it is one of the few in rendering that is genuinely exact:
//
//     integral of ds / (h^2 + s^2)  =  (1/h) * atan(s/h)
//
// where h is the perpendicular distance from the light to the ray and s runs
// along it from the light's closest approach. So the whole shaft costs two
// atans per light -- no march, no steps, no per-pixel jitter, and no shells to
// dither away. It is cheaper than the single step it replaces.
//
// OCCLUSION COMES FREE FROM THE SEGMENT. The integral runs only to `dist`, the
// first surface the eye ray hit, so a lamp on the far side of a wall
// contributes nothing beyond that wall. What it does still contribute is the
// air in FRONT of the wall, which is a real path (light goes round nothing, but
// the medium in front is genuinely lit by... nothing, in truth). That is the
// approximation, it is soft and small, and the alternative is a shadow ray per
// light per pixel.
//
// ISOTROPIC, DELIBERATELY. The fog march uses fogPhase for the sun because a
// sunbeam is forward-scattered and that is most of what makes it read as a
// beam. A lamp is surrounded by its glow from every side; giving it a lobe
// would make the halo depend on where you stand relative to a light that has
// no direction.
// ---------------------------------------------------------------------------

// How much the air scatters for THIS effect, per metre. Not fogDensity: see
// above. This is the knob that says how hazy a lit room looks. It is small
// enough that a lamp has a halo you can see and big enough that nothing else
// changes.
static const float kGlowSigma = 0.030f;

float3 pointLightGlow(float3 ro, float3 dir, float dist)
{
    if (isBlack(gParams.bulbRadiance) || gParams.bulbs[0].w < 0.0f || gParams.sparkGlow <= 0.0f)
        return float3(0.0f);   // (no halo asked for -- a cave's lights, publishCaveLights: not 64 lamps a pixel for nothing)
    const float t1 = min(dist, 60.0f);   // past this a lamp adds nothing visible
    if (t1 <= 0.0f)
        return float3(0.0f);
    float acc = 0.0f;
    for (int li = 0; li < kBulbSlots; ++li)
    {
        if (gParams.bulbs[li].w < 0.0f)
            break;
        const float3 toL = gParams.bulbs[li].xyz - ro;
        // Where along the ray the light is closest, and how far off it is
        // there. A light BEHIND the eye gives a negative tc, which the clamp
        // below turns into a segment that starts at 0 -- correct, not a
        // special case.
        const float tc = dot(toL, dir);
        const float h2 = max(dot(toL, toL) - tc * tc, 1e-4f);
        const float h = sqrt(h2);
        // The two ends of the visible segment, measured from closest approach.
        const float s0 = (0.0f - tc) / h;
        const float s1 = (t1 - tc) / h;
        const float wq = gParams.bulbs[li].w;   // (its gain: w less 100 x its tint -- TraceLights bulbGainOf)
        if (wq >= 300.0f)
            continue;   // (a spotlight -- the vr showcase's -- is a light nobody sees: no halo)
        acc += (wq - 100.0f * floor(wq / 100.0f)) * (atan(s1) - atan(s0)) / h;
    }
    // 1/(4 pi) is the isotropic phase function; kGlowSigma is the medium.
    return gParams.bulbRadiance * acc * (kGlowSigma * 0.0795774715f * gParams.sparkGlow);
}
// The ground mist -- the marched volume. See fogTerms below for the rest.
void volumeFogTerms(float2 pixelUv, float3 dir, float dist, out float T, out float3 inscatter)
{
    T = 1.0f;
    inscatter = float3(0.0f);
    if (gParams.fogDensity <= 0.0f || gParams.volFog == 0)
        return;

    const float tNear = 0.25f;
    const float tFar = min(dist, gParams.fogFar);
    if (tFar <= tNear)
        return;

    // THE LIGHTING THAT DOES NOT VARY ALONG THE RAY, hoisted out of the loop.
    //
    // The sun's irradiance through the phase lobe for this view direction, and
    // the dome. Neither depends on where along the ray we are -- only on the
    // VISIBILITY of each, which is exactly what the volume stores. This is the
    // whole reason it can store visibility instead of radiance.
    //
    // wo points back toward the camera, which is the convention fogPhase is
    // written for; handing it the inward vector flips the lobe silently.
    const float3 wo = -dir;
    // THE APPLE ROOM'S SUNBEAMS (volFog 2 -- Tracer::roomFog, user 2026-12-03: "can you build the sunrays in the actual
    // scene?"): a short room, marched in EVEN steps fine enough to cross a shaft a few decimetres wide (the 40 geometric
    // steps are ~2 m apart ten metres out), and the sun's share scaled by fogHeight -- which no trace shader reads
    // otherwise; Tracer::roomFogSunGain rides in it -- so the shafts carry without the room's air going opaque.
    const bool fineRoom = gParams.volFog == 2;
    // THE FOREST SUNBEAMS (volFog 3 -- Tracer::forestRays, V2_FOREST_RAYS, user 2026-12-04, water.bat): the near
    // cascade's fine cells (0.35 m) marched in kRaysFine EVEN steps over the first fogHeight metres (Tracer::
    // forestRaysNearM rides in it, as the room's gain does) -- ~0.15 m apart, so a shaft through a gap in the leaves is
    // crossed, not stepped over -- then the usual geometric steps from there out. The sun's share unscaled
    const bool forestRays = gParams.volFog == 3;
    static const int kRaysFine = 144;
    const float tSplit = forestRays ? clamp(gParams.fogHeight, tNear + 0.5f, max(tFar, tNear + 0.5f)) : tNear;
    const float3 sunTerm = keyRadiance(gParams.sky) * keySolidAngle(gParams.sky) *
                           fogPhase(wo, keyDir(gParams.sky), gParams.fogAniso) * (fineRoom ? gParams.fogHeight : 1.0f);
    const float3 skyTerm = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(0.0f, 1.0f, 0.0f)) * gParams.fogAmbient;

    // A SPATIAL DITHER, AND DELIBERATELY NOT A TEMPORAL ONE.
    //
    // The geometric steps have to be broken up per pixel or they print
    // themselves on the screen as concentric shells. What they must NOT be
    // broken up by is TIME, and doing that was a bug that showed as the fog
    // ghosting through the trees whenever the camera moved quickly.
    //
    // The march writes its result into Lemit, which is handed to Ray
    // Reconstruction. RR accumulates temporally along the SURFACE motion
    // vectors -- but fog lives in the volume in FRONT of the surface, and its
    // parallax is not the surface's. Feed that a fresh white-noise value every
    // frame and RR has to reproject noise it cannot place: the error trails
    // behind, and it trails worst exactly where motion vectors are least
    // reliable and disocclusion is constant, which is a canopy. With the
    // denoiser off the accumulator simply averaged the noise away, which is why
    // the artefact vanished with upscaling disabled and looked like an
    // upscaler bug rather than a fog one.
    //
    // The temporal filtering this medium needs already exists, in the right
    // place: the VOLUME is blended over frames in VolFogInject. The march on
    // top of it should be a deterministic function of where the camera is, so
    // that a still camera yields a still image and a moving one yields only the
    // change that actually moved.
    //
    // Interleaved gradient noise: high frequency, well distributed, and fixed
    // per pixel. It breaks the shells as well as the hash did and gives RR a
    // signal that holds still.
    const float2 pixf = pixelUv * float2(gParams.dim);
    const float jitter =
        frac(52.9829189f * frac(0.06711056f * pixf.x + 0.00583715f * pixf.y));

    const float ratio = tFar / tNear;
    float3 scattering = float3(0.0f);
    float trans = 1.0f;
    float tPrev = 0.0f;

    // (forest rays: the fine run to tSplit, then kFogSteps geometric steps from tSplit to tFar -- none if the ray ends
    //  inside the fine run)
    const bool rayFar = forestRays && tFar > tSplit + 0.01f;
    const int nSteps = fineRoom ? 224 : forestRays ? kRaysFine + (rayFar ? kFogSteps : 0) : kFogSteps;
    const float tFineEnd = min(tSplit, tFar), ratioFar = tFar / max(tFineEnd, 1e-3f);
    for (int i = 1; i <= nSteps; ++i) {
        const float t = fineRoom    ? tNear + (tFar - tNear) * (float(i) / float(nSteps))
                        : forestRays ? (i <= kRaysFine ? tNear + (tFineEnd - tNear) * (float(i) / float(kRaysFine))
                                                       : tFineEnd * pow(ratioFar, float(i - kRaysFine) / float(kFogSteps)))
                                     : tNear * pow(ratio, float(i) / float(kFogSteps));
        const float ds = t - tPrev;
        const float3 p = gParams.cam.pos + dir * (tPrev + ds * jitter);
        tPrev = t;

        float4 s;
        if (!fogSampleVolume(p, s))
            continue;

        const float density = s.a;
        if (density <= 1e-6f)
            continue;

        const float stepT = exp(-density * ds);

        // THE ANALYTIC INTEGRAL OF THE STEP, not radiance times thickness.
        // Scattering and absorption happen together: light scattered at the far
        // end of a step is attenuated by the near end of the same step. The
        // closed form saturates, where multiplying through would let the fog
        // gain energy with density instead.
        const float3 stepL = sunTerm * s.r + skyTerm * s.g;

        scattering += stepL * (1.0f - stepT) * trans;
        trans *= stepT;

        // Nothing behind this is going to be seen through it.
        if (trans < 0.003f)
            break;
    }

    inscatter = scattering;
    T = trans;
}

// ---------------------------------------------------------------------------
// THE DISTANCE HAZE -- the air between the eye and a far surface.
//
// (user 2026-09-27: "double the render distance ... make sure it still looks
//  good at a distance".)
//
// THE VOLUME ABOVE CANNOT DO THIS, for two reasons that each suffice. Its far
// cascade is 512 m across centred on the camera, so past ~256 m it has nothing
// to sample; and its density is ground mist with a 30 m e-folding height, so
// up a granite face a few hundred metres above the datum it is zero anyway.
// With the far ring out to 768 m, a ridge there came back exactly as crisp as
// one at 50 m -- a cut-out against the sky, which is what "flat" looks like.
//
// SO IT IS THE CLASSIC TERM: extinction exp(-sigma d), and in-scatter equal to
// the sky's own radiance in that direction just above the horizon times what
// was extinguished. That colour is the integral the sky itself already
// computed for an infinitely long ray, so a far surface fades INTO the sky
// behind it -- blue by day, orange at dusk, dark at night -- with no second
// atmosphere to keep in agreement with the first. The clouds fade into the
// same colour for the same reason (see hazeC in the miss branch).
//
// AND IT FINISHES AT THE EDGE. Over the last 7% of the drawn radius the
// haze runs to completion, so where the far ring stops the terrain has already
// become sky -- the rim reads as distance, never as a cut.
//
// MISSES ARE SKIPPED: the sky already IS the atmosphere.
// ---------------------------------------------------------------------------
void aerialTerms(float3 dir, float dist, out float T, out float3 inscatter)
{
    T = 1.0f;
    inscatter = float3(0.0f);
    // (NO 10 km CUT-OFF any more -- 2026-10-10, the Kebler prototype, user: "the
    // image doesnt look right": everything past 10 km came back with NO haze at all,
    // a crisp saturated ridge pasted over a milky valley, the haze ending in a hard
    // line. The ground now reaches 26 km and the haze must run all the way out.)
    if (dist >= 9.0e4f || (gParams.aerialSigma <= 0.0f && gParams.farEdge <= 0.0f))   // (the sky is 1e5: never hazed -- its clouds are in it)
        return;
    const float Ta = exp(-max(gParams.aerialSigma, 0.0f) * dist);
    // THE LAST 7% ONLY, not the last 20% (user 2026-09-27: "there are missing
    // gaps in the terrain", with a video from a hundred metres up). Seen from
    // above, a wide fade dissolved whole valleys at 590-740 m into sky while
    // the nearer ridges stood -- patches of blue in the middle of the land,
    // which is exactly what a hole looks like. Only the rim itself needs it.
    //
    // AND MEASURED ACROSS THE GROUND, NOT ALONG THE RAY. The rings are discs:
    // what ends at farEdge is HORIZONTAL distance. From a summit 430 m up, a
    // lake 550 m off is 700 m down the ray, and the 3D test faded it out as if
    // it stood at the rim -- the higher the eye, the more of the land it ate.
    // That was the rest of the "gaps".
    const float distXZ = dist * length(dir.xz);
    float e = gParams.farEdge > 0.0f
                  ? smoothstep(0.93f * gParams.farEdge, gParams.farEdge, distXZ)
                  : 0.0f;
    // PAST THE DATA'S OWN EDGE (gClip7: the streamed ground's measured rectangle, local
    // metres): the flat plain the ground eases down to out there fades into the sky
    // over 600 m, so the block's rim reads as horizon, not as a featureless sheet
    if (gClip7.z > gClip7.x)
    {
        const float2 hp = gParams.cam.pos.xz + dir.xz * dist;
        const float2 out2 = max(max(gClip7.xy - hp, hp - gClip7.zw), 0.0f);
        e = max(e, smoothstep(0.0f, 600.0f, length(out2)));
    }
    if (Ta * (1.0f - e) >= 0.9999f)
        return;
    // TWO COLOURS, measured 2026-09-27 from the summit at (3516, 747). The haze
    // goes to the sky just ABOVE the horizon, which is what air in front of a
    // far hillside really looks like. The edge fade does not: it goes to
    // exactly what a PRIMARY miss in this direction draws -- the sky mirrored
    // below the horizon, abs(d.y), see the miss branch -- because that is what
    // shows past the rim. Fading the rim to the horizon white left a white
    // band of ridge; fading it to skyDome's own below-horizon stand-in (not
    // what a primary miss draws) left a brown one.
    const float3 hazeC =
        skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, normalize(float3(dir.x, max(dir.y, 0.02f), dir.z)));
    const float3 voidC = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, float3(dir.x, abs(dir.y), dir.z));
    T = Ta * (1.0f - e);
    inscatter = hazeC * (1.0f - Ta) * (1.0f - e) + voidC * e;
}

// The ground mist, then the distance haze behind it: what the haze adds is seen
// THROUGH the mist, and what the surface sends is dimmed by both.
void fogTerms(float2 pixelUv, float3 dir, float dist, out float T, out float3 inscatter)
{
    volumeFogTerms(pixelUv, dir, dist, T, inscatter);
    float Ta;
    float3 Sa;
    aerialTerms(dir, dist, Ta, Sa);
    inscatter += Sa * T;
    T *= Ta;
}

float3 applyFog(float2 pixelUv, float3 L, float3 dir, float dist)
{
    float T;
    float3 inscatter;
    fogTerms(pixelUv, dir, dist, T, inscatter);
    return L * T + inscatter;
}
