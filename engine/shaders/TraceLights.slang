// ---------------------------------------------------------------------------
// TraceLights.slang -- part of Trace.cs.slang: next event estimation: the bulb, the sun and the sky dome.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// NEXT EVENT ESTIMATION: THE BULB.
//
// A POINT LIGHT, which makes this the shortest estimator in the file: there is
// exactly one direction to the light, so there is no light pdf, no cone to
// sample and no MIS partner -- a BSDF bounce can never find a point by chance,
// so nothing it returns can be double counted.
//
// THE SHADOW RAY STOPS SHORT OF THE GLASS. The bulb is real geometry in the
// BLAS (that is what the camera sees glowing), so a ray aimed at its centre
// would hit it and report the whole room occluded -- the light shadowing
// itself, and a room that stays black for a subtler reason than before. tmax is
// pulled back past the voxel sphere's corners rather than to its radius,
// because a blocky sphere is proud of the smooth one it approximates.
//
// THE FALLOFF HAS A FLOOR AT THE RADIUS. Inside the bulb, 1/d^2 goes to
// infinity; a point light is a fiction that stops being true at the surface of
// the thing it stands for, so it is clamped there rather than allowed to
// produce one white pixel if the player ever flies into it.
// ---------------------------------------------------------------------------
void sampleBulbSplit(Hit h, Frame fr, float3 wo, bool inWater, out float3 sumDiff,
                     out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);
    // -- THE LIST IS THE SWITCH NOW, NOT THE MATERIAL --------------------
    //
    // (user 2026-09-17: "can you make the spark voxel emit volumetric light
    //  like the lightbulbs?")
    //
    // This used to return unless bulbMtl named a material, which was right
    // while every point light in the game was a pendant with glass on it. A
    // SPARK HAS NO SUCH MATERIAL -- it is an emitter (see V6Params::emitters)
    // and it lives in the wood, where bulbMtl is deliberately kNoBulb so a
    // level's id cannot light a pine. Gated on the material, a spark could
    // never light anything anywhere it actually exists.
    //
    // So the LIST decides: a filled slot is a light, whatever drew it.
    if (isBlack(gParams.bulbRadiance))
        return;
    if (gParams.bulbMtl == kNoBulb && gParams.bulbs[0].w < 0.0f)
        return;

    // WHICH LAMP LIGHTS THIS POINT: the nearest one to the SHADING POINT, and
    // not to the camera -- see kBulbSlots, where the difference is the whole
    // bug this array exists to fix. The loop only CHOOSES; there is still
    // exactly one shadow ray below, and a place with no array set falls back to
    // the single bulbPos the pause room used.
    float3 bulbAt = gParams.bulbPos;
    // ...AND HOW BRIGHT THAT ONE IS. w is a per-light gain now (see
    // V6Params::bulbs): 1 for a lamp, a fraction for an ember. Carried out of
    // the loop with the position, or the nearest light would be chosen from
    // the list and then lit at the lamp's intensity.
    float bulbGain = 1.0f;
    {
        float best = 1e30f;
        for (int bi = 0; bi < kBulbSlots; ++bi)
        {
            if (gParams.bulbs[bi].w < 0.0f)
                break;   // filled from 0 up; the first empty slot ends the list
            const float3 dq = gParams.bulbs[bi].xyz - h.p;
            // WEIGHTED BY THE GAIN, so a dim ember three metres away does not
            // outvote the lamp overhead simply by being closer. This is the
            // one shadow ray in the frame; it should be spent on whichever
            // light actually delivers the most here.
            const float qd = dot(dq, dq) / max(gParams.bulbs[bi].w, 1e-4f);
            if (qd < best)
            {
                best = qd;
                bulbAt = gParams.bulbs[bi].xyz;
                bulbGain = gParams.bulbs[bi].w;
            }
        }
    }

    const float3 toL = bulbAt - h.p;
    const float d2 = dot(toL, toL);
    if (d2 < 1e-8f)
        return;
    const float dist = sqrt(d2);
    const float3 wWorld = toL / dist;
    const float3 wi = fr.toLocal(wWorld);
    if (wi.z <= 0.0f && h.mat.translucency <= 0.0f)
        return;

    float pdf = 0.0f;
    float3 fD, fS;
    evalOpaqueSplit(h.mat, wo, wi, fD, fS, pdf);
    if (pdf <= 0.0f || (isBlack(fD) && isBlack(fS)))
        return;

    // -- THE LAMP DOES NOT SHADOW WHAT IT IS SCREWED TO --------------------
    //
    // (user 2026-09-17: "theres a circlular shadow caused by the bulb on the
    // cieling, remove it".)
    //
    // The shadow ray stops short of the light so the glass does not occlude
    // itself -- that is what the radius term has always been for. But a pendant
    // is not just glass: it has a CAP and a fitting sitting between the bulb and
    // the slab it hangs from, and the ceiling's rays to the light pass straight
    // through them. Every lamp in the map printed a dark disc on the ceiling
    // directly above it.
    //
    // A PHYSICAL SHADOW, AND STILL WRONG. A real ceiling rose does shade the
    // plaster it is bolted to, by a few millimetres and invisibly; here the cap
    // is a 10 cm voxel 40 cm from a point light, so it throws a ring you can
    // read across the room.
    //
    // So the last kBulbSelfClearM of the ray is ignored -- enough to clear the
    // whole fitting rather than just the glass. The cost is that a real
    // occluder within half a metre of a bulb stops casting, and in a room lit by
    // a pendant there is nothing that close to it but the pendant.
    const float tmax = dist - max(gParams.bulbRadius * 1.9f, kBulbSelfClearM);
    // STANDING INSIDE THE CLEARANCE IS NOT THE SAME AS BEING IN SHADOW.
    // `tmax <= 0` means the shading point is within the self-clear distance of
    // the bulb -- closer to it than the fitting is wide -- and returning there
    // dropped the light entirely, so walking up to a pendant turned it off. It
    // is the one place there is certainly nothing between you and the filament,
    // so the occlusion test is what gets skipped, not the light.
    if (tmax > 0.0f && traceOccluded(offsetRay(h.p, h.ng, wWorld), wWorld, tmax, inWater, -1.0f, heldSkip(h)))
        return;

    const float r = gParams.bulbRadius;
    const float3 E = gParams.bulbRadiance * bulbGain * (abs(wi.z) / max(d2, r * r));
    sumDiff = fD * E;
    sumSpec = fS * E;
}

float3 sampleBulb(Hit h, Frame fr, float3 wo, bool inWater)
{
    float3 a, b;
    sampleBulbSplit(h, fr, wo, inWater, a, b);
    return a + b;
}

// ---------------------------------------------------------------------------
// Next event estimation: the sun.
// ---------------------------------------------------------------------------
void sampleSunSplit(Hit h, Frame fr, float3 wo, inout Rng rng, BlueNoise bn, int depth,
                    bool inWater, out float3 sumDiff, out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);

    const float3 Lsun = keyRadiance(gParams.sky);
    if (isBlack(Lsun))
        return;

    // MORE THAN ONE RAY AT THE SAME LIGHT. The extra samples are spent only on
    // the vertices that can pay for them: by the second bounce the throughput
    // is small, roulette is already killing paths, and what those vertices
    // contribute is too dim for their variance to show.
    const int n = (depth < gParams.shadowRayDepth) ? max(1, gParams.shadowRays) : 1;

    const Frame sf = Frame.make(keyDir(gParams.sky));
    const float lightPdf = uniformConePdf(keyCosR(gParams.sky));

    for (int i = 0; i < n; ++i)
    {
        // THE SHADOW RAY IS THE DIMENSION THAT MATTERS MOST HERE. This scene
        // is sun-dominated and its noise is overwhelmingly the sun's own
        // penumbra through a canopy, so if only one sample in the whole path
        // were to get the mask it would be this one.
        const float2 uSun = bn.next2DIf(i < 8, kBnDimSun + uint(i), rng);
        const float3 wWorld = sf.toWorld(sampleUniformCone(uSun, keyCosR(gParams.sky)));
        const float3 wi = fr.toLocal(wWorld);

        // A needle transmits, so a direction on the far side is still a valid
        // light path; an opaque surface below its own horizon is not.
        if (wi.z <= 0.0f && h.mat.translucency <= 0.0f)
            continue;

        float pdf = 0.0f;
        float3 fD, fS;
        evalOpaqueSplit(h.mat, wo, wi, fD, fS, pdf);
        if (pdf <= 0.0f || (isBlack(fD) && isBlack(fS)))
            continue;

        if (traceOccluded(offsetRay(h.p, h.ng, wWorld), wWorld, INF, inWater, -1.0f, heldSkip(h)))
            continue;

        const float w = powerHeuristic(1.0f, lightPdf, 1.0f, pdf);
        const float3 common = Lsun * (abs(wi.z) * w / lightPdf);
        float3 cD = fD * common;
        float3 cS = fS * common;

        // Fireflies: a grazing specular lobe against a 10^5 sun radiance can
        // produce a single sample worth more than the rest of the pixel. Only
        // the indirect bounces are clamped -- clamping the first would visibly
        // dim every sunlit surface in the frame.
        //
        // Applied per sample rather than to the mean: the ceiling is on what a
        // single estimate may be worth, and averaging first would let one spike
        // drag the mean up to the limit and hold it there.
        //
        // The ceiling is on the SUM of the two lobes, exactly as it was before
        // they were told apart, and both are scaled by the one factor -- so
        // splitting the channels cannot change what the clamp does.
        if (depth > 0 && gParams.clampIndirect > 0.0f)
        {
            const float m = maxComp(cD + cS);
            if (m > gParams.clampIndirect)
            {
                const float k = gParams.clampIndirect / m;
                cD *= k;
                cS *= k;
            }
        }
        sumDiff += cD;
        sumSpec += cS;
    }

    // Rays that returned nothing -- below the horizon, occluded, black BSDF --
    // are zeros in the average, not skipped. Dividing by the number that got
    // through instead would turn a half-shadowed vertex into a fully lit one.
    const float inv = 1.0f / float(n);
    sumDiff *= inv;
    sumSpec *= inv;

    // UNDER WATER THE SUN IS PARTLY A GLOW (user 2026-10-06: "theres straight
    // line artifacts in the water"). The beds are 10 cm terraces, and with the
    // water still and clear every riser turned from the sun, and the strip of
    // shadow it throws, took no sun at all -- a black line round every contour
    // of the floor. Real water scatters the light it carries down, so shadows
    // on a sea floor are washed out. Part of the sun is paid as that scattered
    // glow: what a flat floor in full sun gets, given to every face alike, so a
    // sunlit flat bed is exactly as bright as before and a shaded step keeps
    // kWaterSunFill of it.
    if (inWater)
    {
        static const float kWaterSunFill = 0.45f;
        const float up = max(keyDir(gParams.sky).y, 0.0f);
        sumDiff = sumDiff * (1.0f - kWaterSunFill) +
                  h.mat.albedo * INV_PI * Lsun * (up / lightPdf) * kWaterSunFill;
        sumSpec *= 1.0f - kWaterSunFill;
    }
}

// The composited form, for every vertex whose lobe split nobody downstream
// asks about. One implementation, so the two cannot disagree.
// PASSES A SWITCHED-OFF SAMPLER, and that is the whole reason this wrapper did
// not simply gain a parameter. It is called only from depth > 0, where a
// screen-space pattern describes nothing -- the paths reaching those vertices
// left the pixel long ago. Making that explicit here means the depth test lives
// in one place rather than being re-derived at each call site.
float3 sampleSun(Hit h, Frame fr, float3 wo, inout Rng rng, int depth, bool inWater)
{
    float3 dif, spc;
    sampleSunSplit(h, fr, wo, rng, BlueNoise.make(uint2(0u, 0u), 0u, 0u), depth, inWater, dif,
                   spc);
    return dif + spc;
}

// ---------------------------------------------------------------------------
// Next event estimation: the sky dome.
//
// WHY THIS EXISTS AT ALL, when the dome was already being collected. A path
// that escapes the canopy lands on the sky and the dome arrives at full
// weight. That is correct, and before this it was the ONLY way light ever
// reached a shadowed pixel -- under a canopy the sun is occluded by
// definition, so the dome is the whole of the light.
//
// The trouble is what reaching it that way costs. It takes a whole path
// segment, and that segment has to survive two things first:
//
//   RUSSIAN ROULETTE, which at a foliage albedo of 0.19 kills roughly four
//   paths in five at the first bounce. Unbiased, so the film converges -- but
//   what it converges FROM is a spike distribution, most pixels holding zero
//   and a few holding a large escape. A tone curve compresses the spikes and
//   leaves the zeros alone, so the eye reads the mean as far darker than it is.
//
//   THE DEPTH BUDGET, which at the last vertex draws a direction, updates the
//   throughput, and then exits the loop without ever tracing it. That one is
//   not variance at all -- it is energy the estimator simply drops, and it
//   drops it in exactly the places that are already darkest.
//
// A dome sample here is an occlusion ray and nothing more. It does not
// continue, so roulette cannot take it, and it is taken at every vertex
// INCLUDING the last one -- which is where the truncation loss lived.
//
// THE SAMPLER IS COSINE-WEIGHTED ABOUT THE SHADING NORMAL, deliberately the
// same shape the diffuse lobe draws from. As a DISTRIBUTION that buys nothing:
// MIS between two identical strategies is two half-weight copies of one
// estimator. What it buys is that the two copies are INDEPENDENT and one of
// them is unconditional, so the variance of the sky term halves and the half
// that does not depend on surviving roulette is the half the shadows were
// missing. Importance-sampling the Perez dome by luminance would do better
// still; it needs a CDF rebuilt whenever the sun moves, which this does not.
//
// THE DOME ONLY. The solar disk is next-event-sampled on its own cone in
// sampleSunSplit, and skyDome() excludes the disk entirely -- so the two light
// sources never overlap, and neither MIS pair needs to know about the other.
// ---------------------------------------------------------------------------

// The pdf the dome sampler would have used for a direction leaving a surface
// with this shading normal.
//
// It has to be evaluable for ANY direction, not just for ones this sampler
// drew, because the escape path asks it the reverse question: "could the light
// sampler have found the direction the BSDF chose?" Without an answer to that
// there is no MIS weight, and without the weight the dome gets counted twice.
float skyDomePdf(float3 ns, float3 wWorld)
{
    return max(0.0f, dot(ns, wWorld)) * INV_PI;
}

void sampleSkySplit(Hit h, Frame fr, float3 wo, inout Rng rng, BlueNoise bn, int depth,
                    bool inWater, out float3 sumDiff, out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);
    if (gParams.skyRays <= 0)
        return;

    // The same staircase the sun uses, and for the same reason: by the second
    // bounce the throughput is small enough that this vertex's variance does
    // not show in the frame.
    const int n = (depth < gParams.skyRayDepth) ? max(1, gParams.skyRays) : 1;

    for (int i = 0; i < n; ++i)
    {
        // Drawn in the local frame, so the sample is already the direction the
        // diffuse lobe cares about and no rotation is needed to get its pdf.
        const float3 wi = sampleCosineHemisphere(bn.next2DIf(i < 8, kBnDimSky + uint(i), rng));
        const float lightPdf = wi.z * INV_PI;
        if (lightPdf <= 1e-6f)
            continue;

        const float3 wWorld = fr.toWorld(wi);

        float pdf = 0.0f;
        float3 fD, fS;
        evalOpaqueSplit(h.mat, wo, wi, fD, fS, pdf);
        if (pdf <= 0.0f || (isBlack(fD) && isBlack(fS)))
            continue;

        const float3 Lsky = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, wWorld);
        if (isBlack(Lsky))
            continue;

        // THE SKY'S RAY ASKS THE GROUND MESH, NOT THE COLUMNS (2026-10-10, the Kebler
        // gate: these go every way there is, and their 2 m of exact column walk was ~2 ms
        // a frame) -- the sun's rays keep the 10 cm contact shadow (gClip5.w: V2_GROUND_SKYSOFT)
        if (traceOccluded(offsetRay(h.p, h.ng, wWorld), wWorld, INF, inWater, gClip5.w, heldSkip(h)))
            continue;

        const float w = powerHeuristic(1.0f, lightPdf, 1.0f, pdf);
        const float3 common = Lsky * (abs(wi.z) * w / lightPdf);
        float3 cD = fD * common;
        float3 cS = fS * common;

        // The same indirect ceiling the sun term carries, applied the same way
        // -- per sample, on the sum of the two lobes. The dome is four orders
        // of magnitude below the solar disk so it will rarely reach it, but a
        // grazing specular lobe can still manufacture a spike and the clamp
        // costs nothing when it does not fire.
        if (depth > 0 && gParams.clampIndirect > 0.0f)
        {
            const float m = maxComp(cD + cS);
            if (m > gParams.clampIndirect)
            {
                const float k = gParams.clampIndirect / m;
                cD *= k;
                cS *= k;
            }
        }
        sumDiff += cD;
        sumSpec += cS;
    }

    // Occluded and below-horizon samples are zeros in the average, not skipped
    // -- the same rule as the sun, and for the same reason.
    const float inv = 1.0f / float(n);
    sumDiff *= inv;
    sumSpec *= inv;
}

float3 sampleSky(Hit h, Frame fr, float3 wo, inout Rng rng, int depth, bool inWater)
{
    float3 dif, spc;
    sampleSkySplit(h, fr, wo, rng, BlueNoise.make(uint2(0u, 0u), 0u, 0u), depth, inWater, dif,
                   spc);
    return dif + spc;
}
