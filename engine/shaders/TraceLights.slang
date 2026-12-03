// THE SELF-TEST'S SWITCHES (voxelbit.exe --diagnose, 2026-11-26 -- the AMD friend's camera-pass hang): V2_DIAG_OFF, from
// the env var of that name (render/tracer.cpp), a mask of parts of the trace taken away -- 1 the ground, 2 the water,
// 4 the objects (trees, rocks, houses, life, tools), 8 the shadow rays, 16 the lamps. 0, the game, unless a test sets it.
#ifndef V2_DIAG_OFF
#define V2_DIAG_OFF 0
#endif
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
// ONE LIGHT'S SHARE AT THIS POINT, ADDED: its BRDF, its falloff and its one shadow ray (sampleBulbSplit below chooses
// which -- the body of what was sampleBulbSplit's second half)
// A LIGHT'S COLOUR (user 2026-10-27: "Im not 100 percent sure that the purple crystals are emmitting any light like the
// berries are off the vines"): a slot's w is its gain + 100 x its TINT (ForestApp::publishCaveLights) -- 0 the list's
// own bulbRadiance (a fire, a cap, a berry), 1 the amethyst's violet at the same brightness, 2 the diamonds' cyan
// (user 2026-10-28: "make them glow a cyan color similar to the purple crystals")
float bulbGainOf(float w) { return w - 100.0f * floor(w / 100.0f); }
float3 bulbTintOf(float w)
{
    // (400+: the vr showcase's RED ear ring, 500+: its LIME one -- their own brightness, not the list's: bulbWeight)
    if (w >= 400.0f && w < 500.0f)
        return float3(1.0f, 0.03f, 0.016f);
    if (w >= 500.0f && w < 600.0f)
        return float3(0.27f, 1.0f, 0.012f);
    if (w >= 600.0f && w < 700.0f)   // (600+: white at its own gain -- the showcase's studio light, no halo)
        return float3(1.0f, 1.0f, 1.0f);
    if (w >= 700.0f && w < 800.0f)   // (700+: the cliff vines' golden berries -- the list's own amber, as a cave's; coded so
        return gParams.bulbRadiance;   //  the air's glow leaves them out: TraceFog's pointLightGlow skips 300+)
    if (w < 100.0f || w >= 300.0f)   // (300+: a spotlight, its own colour -- bulbSpot)
        return gParams.bulbRadiance;
    static const float3 kLuma = float3(0.2126f, 0.7152f, 0.0722f);
    static const float3 kViolet = float3(0.62f, 0.36f, 1.0f);
    static const float3 kCyan = float3(0.28f, 0.95f, 1.0f);
    const float3 tint = w < 200.0f ? kViolet : kCyan;
    return tint * (dot(gParams.bulbRadiance, kLuma) / dot(tint, kLuma));
}
// THE LONG SHADOWS' RECEIVER TEST (sampleSunSplit): is p within kLongRecvM of the ground under it (the clipmap's finest level
// holding p, as groundUnderWater looks it up)? Off the ground's clipmap, or with no ground: yes, as before
static const float kLongRecvM = 3.0f;
bool longRecvNearGround(float3 p)
{
    if (!groundOn()) return true;
    const int levels = int(gClip0.w);
    int k = 0;
    for (; k < levels - 1; ++k)
    {
        const float4 L = gClipLevel[k];
        const float span = L.y * float(kClipN);
        if (L.w > 0.5f && p.x >= L.x && p.z >= L.z && p.x < L.x + span && p.z < L.z + span) break;
    }
    const float4 L = gClipLevel[k];
    const int2 col = (int2(floor((p.xz - L.xz) / L.y)) + int2(gClipOff[k].xy)) & (kClipN - 1);
    const uint hv = gClipH.Load(int4(col, k, 0));
    const float g = gClip0.x + float(hv & 0xFFFFu) * gClipLevel[0].y;
    return p.y - g < kLongRecvM;
}


// A SPOTLIGHT (a slot's w 300 + its gain -- the vr showcase's, vr.bat, user 2026-11-06: "just have a spotlight above it
// that the player cant see. similar to webgpu version"): pointing straight down, the page's three.js SpotLight's cone --
// angle 0.36 rad, penumbra 0.55: full inside cos(0.36 x 0.45), nothing outside cos(0.36). 1 for any other light.
float bulbSpot(float w, float3 at, float3 p)
{
    if (w < 300.0f || w >= 400.0f)
        return 1.0f;
    const float c = dot(normalize(p - at), float3(0.0f, -1.0f, 0.0f));
    return smoothstep(0.93590f, 0.98691f, c);
}

// HOW MUCH A LIGHT GIVES, against the list's own (bulbRadiance): 1 for every light that wears the list's brightness
// (tinted ones are matched to it), the ear rings' own colours' share of it -- so a ring's weak light is drawn as often
// as it deserves, and the spotlight or a lamp is not starved by a ring a metre nearer
float bulbWeight(float w)
{
    if (w < 400.0f || w >= 700.0f)
        return 1.0f;
    static const float3 kLuma = float3(0.2126f, 0.7152f, 0.0722f);
    return dot(bulbTintOf(w), kLuma) / max(dot(gParams.bulbRadiance, kLuma), 1e-4f);
}

// A LAMP WITH NO SHADOW RAY (set round addOneBulb by sampleBulbSplit): the cliff vines' berries, 700+ -- see there
static bool gBulbNoShadow = false;
// A FIRE IS NOT A POINT (user 2026-12-03, a campfire: "theres a small circle of light above it... remove it" -- "theres a
// circle light without the steak too"): the light falls off as 1 / d^2 floored only at the 5 cm bulb, so whatever stood
// within a few cm of it -- the flame's own see-through voxels at its tip, a steak's top -- burned a bright disc, up to
// 400x what it gets at a metre. A lamp in the wood (bulbMtl none: the campfires, the torches, a stick burning) is floored
// at kFireNearM, a fire's own size (16x at most); the sparks and a room's pendants keep the bulb's. Set by sampleBulbSplit
static const float kFireNearM = 0.25f;
static float gBulbNearM = 0.0f;

void addOneBulb(Hit h, Frame fr, float3 wo, bool inWater, float3 bulbAt, float3 bulbE, inout float3 sumDiff,
                inout float3 sumSpec)
{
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
    if (!gBulbNoShadow && gShadowCfg2.y > 0.5f && tmax > 0.0f && traceOccluded(offsetRay(h.p, h.ng, wWorld), wWorld, tmax, inWater, -1.0f, heldSkip(h)))
        return;

    const float r = max(gParams.bulbRadius, gBulbNearM);   // (a fire's size, not the bulb's -- gBulbNearM)
    const float3 E = bulbE * (abs(wi.z) / max(d2, r * r));
    sumDiff += fD * E;
    sumSpec += fS * E;
}

void sampleBulbSplit(Hit h, Frame fr, float3 wo, inout Rng rng, bool inWater, out float3 sumDiff,
                     out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);
    // (the self-test's lamps-off run: V2_DIAG_OFF bit 16 -- see TraceGround.slang's V2_DIAG_OFF)
#if (V2_DIAG_OFF & 16)
    return;
#endif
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
    // ...AND THE EMBERS APART FROM THE LAMPS (user 2026-10-27, a pick on a cave wall: "the spark voxels are creating these
    // circular shadows" -- then "they should still emmit light like they usually do"). One light a point, chosen from
    // all of them, let a spark against the rock it struck outbid the cave's own bulb for every point within a metre: a
    // dark disc lit by an ember at grazing angles, its edge where the bulb won again. Now the best LAMP (w >= 0.5: a
    // pendant, a campfire, a cave's light) and the best EMBER (w < 0.5: a spark, a round, a firefly) each light it, one
    // shadow ray each, ADDED -- a spark is a warm flash over the wall's own light, never a hole in it. An ember further
    // than kEmberReachM lights nothing worth a ray (0.2 / 9 at 3 m), which keeps the scan's early stop below.
    // ...AND THE LAMP DRAWN, NOT THE NEAREST (user 2026-10-29, a cave: "theres still some dark shadows in the caves with
    // a hard cut off"): the nearest lamp by d^2 / gain lit each point, one shadow ray -- where that lamp stood behind
    // rock the point went black though another lamp saw it plainly, and the line where "nearest" changed hands is a
    // plane between two lamps: a straight, hard edge across the cave wall. Now every lamp in reach is weighed by what
    // it could give this point (gain x the surface's cosine / d^2, the same falloff floor addOneBulb uses) and ONE is
    // drawn in proportion (a one-slot reservoir), its light scaled by sum / its own weight -- on average every lamp's
    // light, so no edge; the noise of the draw is the denoiser's, as every other light's sampling is.
    float3 lampAt = gParams.bulbPos;
    float lampGain = 1.0f;
    float lampW = 1.0f;   // (its slot's w as sent: the tint with it -- bulbTintOf)
    bool haveLamp = false;
    float lampSum = 0.0f;    // every weighed lamp's weight
    float lampPick = 0.0f;   // ...and the drawn one's
    const float rr = gParams.bulbRadius * gParams.bulbRadius;
    const bool bothSides = h.mat.translucency > 0.0f;
    bool listHasLamp = false;   // (a lamp in the list at all, drawn or not -- else the level's own bulbPos)
    float3 emberAt = float3(0.0f);
    float emberGain = 0.0f;
    {
        static const float kEmberReachM = 3.0f;
        // A LAMP PAST THIS SHARE OF WHAT IS ALREADY WEIGHED is not worth weighing: the scan's early stop below
        static const float kLampTail = 0.01f;
        float bestEmber = kEmberReachM * kEmberReachM;   // (d^2 itself: compared before the gain, below)
        // THE LIST IS IN ORDER OF DISTANCE FROM bulbs[0] (Tracer::render: the one nearest the eye), so a bulb dc from it
        // is at least dc - dp from this point (dp: the point from it) -- and every one after it further still: once that
        // bound, at the largest gain any bulb has, would weigh under kLampTail of the lamps already weighed, and cannot
        // reach an ember, none after it is weighed
        // (user 2026-10-26: a cave's 97 lights, each scanned at every point on the screen, were ~5 ms of the frame)
        static const float kBulbGainMax = 2.0f;   // (the cave's 1.25, a fire's 1.0 -- raise with any gain over it)
        const float3 bulbRef = gParams.bulbs[0].xyz;
        const float dpRef = length(h.p - bulbRef);
        for (int bi = 0; bi < kBulbSlots; ++bi)
        {
            if (gParams.bulbs[bi].w < 0.0f)
                break;   // filled from 0 up; the first empty slot ends the list
            {
                const float dc = length(gParams.bulbs[bi].xyz - bulbRef);
                const float lo2 = (dc - dpRef) * (dc - dpRef);
                // (never on a coded light -- 300+: the vr showcase's, whose gains run far past kBulbGainMax)
                if (gParams.bulbs[bi].w < 300.0f && dc > dpRef && lampSum > 0.0f && kBulbGainMax < kLampTail * lampSum * max(lo2, rr) &&
                    lo2 >= kEmberReachM * kEmberReachM)
                    break;
            }
            const float3 dq = gParams.bulbs[bi].xyz - h.p;
            const float d2q = dot(dq, dq);
            const float wSent = gParams.bulbs[bi].w;
            const float w = bulbGainOf(wSent);
            if (w < 0.5f)
            {   // an ember: the nearest within reach
                if (d2q < bestEmber)
                {
                    bestEmber = d2q;
                    emberAt = gParams.bulbs[bi].xyz;
                    emberGain = w;
                }
                continue;
            }
            // WEIGHED BY THE GAIN, so a dim lamp three metres away does not
            // outvote the lamp overhead simply by being closer -- and by the
            // surface's cosine, so a lamp behind the wall is not drawn for it
            const float cosG = dot(h.ng, dq) * rsqrt(max(d2q, 1e-8f));
            // A LAMP REACHES kLampReachM AND NO FURTHER (2026-11-12 night, "THE GAME IS running terrible": the cliff vines'
            // berry lights were 5.3 ms of every frame -- ANY lamp in the list sent a shadow ray from every point on the
            // screen, a hillside 300 m off included, for light of gain / d^2: nothing). An ordinary lamp (not the coded
            // 300+ ones) weighs nothing past it, fading over its last 6 m so there is no line; a point with no lamp in
            // reach draws none and traces no ray
            // ...AND A VINE'S BERRIES (700+) ONLY 10 m, WITH NO SHADOW RAY AT ALL (measured after the 30 m reach: still
            // ~3.5 ms -- the lamp hangs 0.4 m off a grooved cliff, and every shadow ray to it skims that face, the
            // ground's slowest walk): a berry's glow is a few metres of rock round it, which faces it or does not
            static const float kLampReachM = 30.0f;
            const bool berry = wSent >= 700.0f;
            const float reachM = berry ? 10.0f : kLampReachM, fadeM = berry ? 3.0f : 6.0f;
            const float reach = (wSent < 300.0f || berry) ? saturate((reachM * reachM - d2q) / (2.0f * fadeM * reachM)) : 1.0f;
            const float wq = w * (bothSides ? 1.0f : max(cosG, 0.0f)) / max(d2q, rr) * bulbSpot(wSent, gParams.bulbs[bi].xyz, h.p) *
                             bulbWeight(wSent) * reach;
            listHasLamp = true;
            if (wq <= 0.0f)
                continue;
            lampSum += wq;
            if (rng.nextFloat() * lampSum < wq)
            {
                lampPick = wq;
                lampAt = gParams.bulbs[bi].xyz;
                lampGain = w;
                lampW = wSent;
                haveLamp = true;
            }
        }
    }
    // THE VR SHOWCASE'S LIGHTS ARE SOFT BOXES, NOT POINTS (coded 300+, user 2026-11-06: "the shadows dont look very
    // good? why?" -- a point throws a knife-edged shadow, and the spot straight over the podium a hard ring round its
    // foot): each draw lights from a random point of a flat disc round the light -- kSpotArea across for the spotlight,
    // kStudioArea for the studio's -- so a shadow's edge is a soft penumbra, as a studio's is. (Unbiased: the disc's
    // light is the average over it, and each draw is one point of it.)
    if (haveLamp && lampW >= 300.0f && lampW < 700.0f)   // (not the vines' berries, 700+: points)
    {
        static const float kSpotArea = 1.1f, kStudioArea = 2.2f;   // radii, m
        const float rad = lampW < 400.0f ? kSpotArea : kStudioArea;
        const float rr = rad * sqrt(rng.nextFloat()), ph = 6.2831853f * rng.nextFloat();
        lampAt += float3(rr * cos(ph), 0.0f, rr * sin(ph));
    }
    // (no lamp in the list: the single bulbPos, where a level hangs one -- the pause room's)
    // ONE addOneBulb, RUN FOR EACH LIGHT THIS POINT GETS (2026-11-23, the camera pass's slimming): the lamp (or the
    // level's one bulb) and the ember were three pasted calls -- three shadow-ray walks of the ground in the program,
    // six with this function's two callers. The same two lights, in the same order, through one
    const bool lampOn = haveLamp || (gParams.bulbMtl != kNoBulb && !listHasLamp);
    const float3 lampE = haveLamp ? bulbTintOf(lampW) * (lampGain * lampSum / lampPick) * bulbSpot(lampW, lampAt, h.p)
                                  : bulbTintOf(lampW) * lampGain;   // (scaled by 1 / its chance of being drawn)
    [loop] for (int li = lampOn ? 0 : 1; li < (emberGain > 0.0f ? 2 : 1); ++li)
    {
        gBulbNoShadow = li == 0 && haveLamp && lampW >= 700.0f;
        gBulbNearM = (li == 0 && haveLamp && gParams.bulbMtl == kNoBulb) ? kFireNearM : 0.0f;
        addOneBulb(h, fr, wo, inWater, li == 0 ? lampAt : emberAt, li == 0 ? lampE : gParams.bulbRadiance * emberGain,
                   sumDiff, sumSpec);
    }
    gBulbNoShadow = false;
    gBulbNearM = 0.0f;
}

float3 sampleBulb(Hit h, Frame fr, float3 wo, inout Rng rng, bool inWater)
{
    float3 a, b;
    sampleBulbSplit(h, fr, wo, rng, inWater, a, b);
    return a + b;
}

// ---------------------------------------------------------------------------
// Next event estimation: the sun.
// ---------------------------------------------------------------------------
// FROM A CAVE'S AIR THE SUN AND THE SKY COME IN BY ITS MOUTH OR NOT AT ALL (caves 2 step 3, V2_CAVE_SPANS): with the
// ground drawing the cave's rock, a shadow ray from inside walks only its usual few metres of columns and never met the
// hill over the cave -- the sun lit the walls through it. The mouth's rectangle (gClip13..15) is the only way out: a ray
// through it is traced as ever, any other is in the dark
bool caveRayThroughMouth(float3 p, float3 w)
{
    if (!(gClip13.w > 0.0f)) return false;
    const float3 A = gClip14.xyz, B = gClip15.xyz;
    const float3 n = normalize(cross(A, B));
    const float dn = dot(w, n);
    if (abs(dn) < 1e-4f) return false;
    const float t = dot(gClip13.xyz - p, n) / dn;
    if (t <= 0.0f) return false;
    const float3 r = p + w * t - gClip13.xyz;
    return abs(dot(r, A)) <= dot(A, A) && abs(dot(r, B)) <= dot(B, B);
}
bool caveSealedFromSky(Hit h, float3 w)
{
    return caveSpansOn() && inCaveHollow(h.p + h.ng * 0.05f) && !caveRayThroughMouth(h.p, w);
}

void sampleSunSplit(Hit h, Frame fr, float3 wo, inout Rng rng, BlueNoise bn, int depth,
                    bool inWater, out float3 sumDiff, out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);

    // THE SUN'S SIZE FOR ITS SHADOWS ([L]'s SHADOWS page -- gShadowCfg2.x, its half-angle's cosine; 0 the engine's own):
    // the cone the rays are drawn from and its pdf, and the radiance scaled by the two solid angles, so the light that
    // lands is the same however soft the edges are. The moon keeps its own
    const bool sunKey = gParams.sky.sunDir.y > 0.0f;
    const float keyCos = (sunKey && gShadowCfg2.x > 0.0f && gShadowCfg2.x < 1.0f) ? gShadowCfg2.x : keyCosR(gParams.sky);
    const float3 Lsun = keyRadiance(gParams.sky) * ((1.0f - keyCosR(gParams.sky)) / max(1e-9f, 1.0f - keyCos));
    if (isBlack(Lsun))
        return;

    // MORE THAN ONE RAY AT THE SAME LIGHT. The extra samples are spent only on
    // the vertices that can pay for them: by the second bounce the throughput
    // is small, roulette is already killing paths, and what those vertices
    // contribute is too dim for their variance to show.
    const int n = (depth < gParams.shadowRayDepth) ? max(1, gParams.shadowRays) : 1;

    const Frame sf = Frame.make(keyDir(gParams.sky));
    const float lightPdf = uniformConePdf(keyCos);

    for (int i = 0; i < n; ++i)
    {
        // THE SHADOW RAY IS THE DIMENSION THAT MATTERS MOST HERE. This scene
        // is sun-dominated and its noise is overwhelmingly the sun's own
        // penumbra through a canopy, so if only one sample in the whole path
        // were to get the mask it would be this one.
        const float2 uSun = bn.next2DIf(i < 8, kBnDimSun + uint(i), rng);
        const float3 wWorld = sf.toWorld(sampleUniformCone(uSun, keyCos));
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

        // (FAR GROUND'S STEPS DO NOT SHADE EACH OTHER -- user 2026-11-19, a far mountainside of dark squares: "in the
        //  distance the rock in the mountains looks terrible ... clean this up": far off the ground is a stair of 6-25 m
        //  columns, and each step's shadow fell on the next as a dark square. A far GROUND hit -- the only kind whose
        //  shading normal is not its face's (groundHit leans it to the slope's) -- starts its sun ray lifted along that
        //  slope normal by 1% of its distance: the steps clear, a ridge (hundreds of metres) still shades the valley)
        // SHADOWS TWICE AS LONG (user 2026-11-20: "can you double the shadows caused from the grass and other objects....
        // its really short"): the shadow ray -- only it; the light still comes from the true sun -- leaves at a lower sun,
        // its rise halved against its run, so whatever stands throws a shadow twice its true length. Eased in over 5-10
        // degrees of elevation: a setting sun's shadows are already long and stay as they are
        // ...OF THINGS, NOT OF THE GROUND'S STEPS (the same day, seen headless: with the GROUND in the longer test every
        // 10 cm step of a slope shaded the next -- long dark stripes down every hillside -- and a far ridge's shadow
        // swallowed whole sunny clearings). So the true sun's ray asks everything, as before, and the lowered one only the
        // things standing on the ground (the ground's mesh skipped -- MASK_GROUND -- and its columns not walked: softM 0)
        // ...OF LOW THINGS, AND EASED OUT WITH DISTANCE (user 2026-11-21, two videos from the air: "look at the tree
        // shadows... how the dissapear and reappaer" -> "the shadows are still doing it"): the longer test ran only within
        // 150 m of the eye (its cost), so the TREES round you threw shadows twice as long as every tree past that -- a dark
        // disc of forest floor under a flyer that came and went as it climbed through 150 m, and a ring of long shadows
        // sliding with you over the forest. Now (a) the lowered ray rises at most kLowShadowRiseM: grass, flowers, bushes,
        // stones, animals, a player -- what was asked for -- still throw the long shadow, and a tree's or a house's is its
        // true one at EVERY distance (the lowered ray meets only its bottom 3 m, whose long shadow lies inside the true
        // one); (b) the lowering eases back to the true sun from 90 to 150 m, so nothing changes length at a line
        float3 wShadow = wWorld;
        const float longX = max(1.0f, gShadowCfg.x);   // ([L]'s SHADOWS box: the long shadows' length, 1 for none)
        {
            // (...AND THE SAME AT EVERY DISTANCE since 2026-11-21 -- user: "the grass seems to have 2 different types of
            //  shadows... there seems to be a shadow at a distance but another shadow that grows as a move": the long
            //  shadow eased in from 150 to 90 m, so a patch's shadow stretched as you walked up to it. Now no distance
            //  limit and no fade -- the short rise (kLowShadowRiseM) keeps it cheap)
            // (DOUBLED AGAIN, 2026-11-22 -- user: "double the long shadows of grass, flowers, stones, animals": the rise a
            //  quarter of the sun's, not half, so they lie FOUR times their true length)
            // ([L]'s SHADOWS box sets the length -- gShadowCfg.x, 1 for none; 4 as it was)
            const float k = lerp(1.0f, 1.0f / longX, saturate((wWorld.y - 0.087f) / 0.087f));
            if (wWorld.y > 0.0f && k < 1.0f && groundMeshOn()) wShadow = normalize(float3(wWorld.x, wWorld.y * k, wWorld.z));
        }
        const float3 sunO = offsetRayHit(h, wWorld);   // (far ground lifted -- TraceSurface.slang)
        // (the long shadows' lowered ray rides with it over the ground's strands -- traceOccluded's second pass: until it
        //  has risen over the tallest strand, 0.8 m, 16 m at most)
        // (...ONLY FOR WHAT LIES NEAR THE GROUND -- the optimisation pass, 2026-11-28: the lowered ray rises kLowShadowRiseM
        //  (3 m), so from a point more than that over the ground it can meet nothing low -- only the next crown over. In the
        //  near trees' cylinder that darkened the canopy itself, a ring round a flyer (user, v2_edit_003: "notice the shadow
        //  appearing and dissapearing when flying"), and paid a second ray for every crown in view. longRecvNearGround)
        const bool longOn = depth == 0 && !inWater && gShadowCfg.x > 1.001f && any(wShadow != wWorld) && longRecvNearGround(h.p);
        if (caveSealedFromSky(h, wWorld) ||
            traceOccluded(sunO, wWorld, INF, inWater, -1.0f, heldSkip(h), wShadow,
                          longOn ? min(16.0f, 0.8f / max(wShadow.y, 1e-3f)) : 0.0f))
            continue;
        const float lowGroundT = gLowGroundT;
        // (CHEAP, 2026-11-20 -- "the game is hitching in general": the full test here was ~8 ms a frame. Now what the eye sees
        //  only, within 150 m of it; the near structure only (gScene -- the far trees' shadows stay true), out 60 m; not
        //  under water)
        if (longOn)
        {
            RayDesc lr;
            lr.Origin = offsetRayHit(h, wShadow);
            lr.Direction = wShadow;
            lr.TMin = 1e-5f;
            lr.TMax = min(30.0f * longX, 3.0f / max(wShadow.y, 1e-3f));   // (kLowShadowRiseM 3: low things only -- see above; 120 m
                                                                   //  since the shadows doubled again, 2026-11-22)
            // ...NOT THE FIRST PERSON'S SHADOW-ONLY BODY (MASK_SHADOW -- user 2026-12-03: "still getting 2 shadows on screen"): it
            // has no shoes or calves, so its long shadow never met its true one at the feet -- a second whole body lay out
            // on the sand past the first. Its true shadow stays (the sun's ray above); in F5 the body is MASK_WORLD and long
            const uint lm = 0xFFu & ~MASK_HELD & ~MASK_BACKDROP & ~MASK_CAMONLY & ~MASK_GROUND & ~MASK_SHADOW & ~heldSkip(h);
            // ...BUT NOT THE SWAYING GRASS'S BLADES (user 2026-11-22: "there still seems to be a shadow growing near the
            // player... looks like its coming from grass"): the blades are instances only in the 15 m disc round the eye
            // (TreeStream::kGrassR) -- past it the grass is the ground's own, which this ray never meets -- so the disc's
            // grass alone threw the long shadow, a patch that moved and grew with you. A blade (a strand-coded triangle)
            // is passed through here; the grass keeps its true shadow everywhere (the sun's ray above), and the flowers,
            // stones, bushes and the animals keep the long one
            // ...THE BLADES AGAIN, NOW THE GROUND'S STRANDS CAST IT TOO (2026-11-22: the pass-through above never took --
            // it looked for a strand code the blades' models do not carry -- and is not wanted: near blades and far
            // strands are one grass, and both throw the long shadow now); ended where the lowered ray met the ground
            lr.TMax = min(lr.TMax, lowGroundT);
            if (lr.TMax > lr.TMin && occludedIn(gScene, lr, lm))
                continue;
        }

        const float w = powerHeuristic(1.0f, lightPdf, 1.0f, pdf);
        // (coarse grass -- Hit::grassShade: the share of the ground its blades would shade, measured off the user's own
        //  take: the bladed sward ~0.75-0.88 the brightness of the bare one beside it -- more with the long shadows)
        const float bladeCut = h.grassShade * clamp(0.18f + 0.06f * (max(1.0f, gShadowCfg.x) - 1.0f), 0.0f, 0.40f);
        const float3 common = Lsun * (abs(wi.z) * w / lightPdf) * (1.0f - bladeCut);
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
// THE CAVE'S MOUTH AS A WINDOW (user 2026-10-26: "the cave is still very noisy"). From a cave's air the sky is the
// little of it seen through the mouth, so a cosine draw found it one sample in many -- a bright blue-white speck on
// black, every speck the denoiser's blotch (the raw frame walking in: the shade was all of them). A share of the
// samples (gClip13.w) aims at a point on the mouth's rectangle instead (the cave's own air beside the dug way in --
// loadCaves) and the rest stays cosine, so wherever else the sky reaches it is still found; the pdf is the mixture of
// the two, asked the same way by the escape path's weight. Only where the point is in the hollow and some of the mouth
// is in front of its surface -- the same test both ways, so the weights agree.
float cavePortalShare(float3 p, float3 ng, float3 ns)
{
    // (asked 5 cm off the surface, in its air: the point itself is on the rock's face, and as often in the rock's
    //  column as in the hollow's -- the way traceOccluded asks it of its offset origin)
    if (!(gClip13.w > 0.0f) || !inCaveHollow(p + ng * 0.05f))
        return 0.0f;
    const float3 q = gClip13.xyz - p, A = gClip14.xyz, B = gClip15.xyz;
    if (dot(ns, q + A + B) <= 0.0f && dot(ns, q + A - B) <= 0.0f && dot(ns, q - A + B) <= 0.0f &&
        dot(ns, q - A - B) <= 0.0f)
        return 0.0f;
    return gClip13.w;
}

// the solid-angle pdf of the mouth's draw for w: where p's ray along w crosses the rectangle, its distance squared over
// the rectangle's area seen at that angle; 0 where it misses it
float cavePortalPdf(float3 p, float3 w)
{
    const float3 A = gClip14.xyz, B = gClip15.xyz;
    const float3 n = normalize(cross(A, B));
    const float dn = dot(w, n);
    if (abs(dn) < 1e-4f)
        return 0.0f;
    const float t = dot(gClip13.xyz - p, n) / dn;
    if (t <= 0.0f)
        return 0.0f;
    const float3 r = p + w * t - gClip13.xyz;
    if (abs(dot(r, A)) > dot(A, A) || abs(dot(r, B)) > dot(B, B))
        return 0.0f;
    return t * t / (4.0f * length(A) * length(B) * abs(dn));
}

// ...AND WITH THE DOME'S OWN SAMPLING OFF (gParams.skyRays 0, the default since the 2026-10-10 Kebler gate -- the sky
// left to the bounces that escape to it), the cave's air still samples its mouth: every sample through it, so out
// there nothing changes and in the cave the sky is no longer only the bounce that happened to find the way out
// (...at the surface seen and the first bounce only, with the dome's own sampling off: every vertex of every path was
//  2.7 ms of the camera pass walking in at 3840x2000, 9.0 -> 11.7; the deeper ones' sky is left to their escapes --
//  Trace.cs's skyPdfPrev asks the same depth)
static const int kCavePortalDepth = 0;

float skyDomePdf(float3 p, float3 ng, float3 ns, float3 wWorld)
{
    const float share = cavePortalShare(p, ng, ns);
    if (gParams.skyRays <= 0)
        return share > 0.0f ? cavePortalPdf(p, wWorld) : 0.0f;
    const float cosPdf = max(0.0f, dot(ns, wWorld)) * INV_PI;
    return share > 0.0f ? (1.0f - share) * cosPdf + share * cavePortalPdf(p, wWorld) : cosPdf;
}

void sampleSkySplit(Hit h, Frame fr, float3 wo, inout Rng rng, BlueNoise bn, int depth,
                    bool inWater, out float3 sumDiff, out float3 sumSpec)
{
    sumDiff = float3(0.0f);
    sumSpec = float3(0.0f);
    float portal = cavePortalShare(h.p, h.ng, h.ns);   // (in a cave: this share through its mouth)
    if (gParams.skyRays <= 0)
    {
        if (portal <= 0.0f || depth > kCavePortalDepth)
            return;
        portal = 1.0f;   // (the dome's own sampling off: the mouth only -- skyDomePdf)
    }

    // The same staircase the sun uses, and for the same reason: by the second
    // bounce the throughput is small enough that this vertex's variance does
    // not show in the frame.
    const int n = (depth < gParams.skyRayDepth) ? max(1, gParams.skyRays) : 1;

    for (int i = 0; i < n; ++i)
    {
        // Drawn in the local frame, so the sample is already the direction the
        // diffuse lobe cares about and no rotation is needed to get its pdf.
        // ...or at a point on a cave's mouth (cavePortalShare), and its pdf the two draws' mixture
        const float2 u2 = bn.next2DIf(i < 8, kBnDimSky + uint(i), rng);
        float3 wi, wWorld;
        float lightPdf;
        if (portal > 0.0f)
        {
            if (rng.nextFloat() < portal)
                wWorld = normalize(gClip13.xyz + gClip14.xyz * (2.0f * u2.x - 1.0f) + gClip15.xyz * (2.0f * u2.y - 1.0f) - h.p);
            else
                wWorld = fr.toWorld(sampleCosineHemisphere(u2));
            wi = fr.toLocal(wWorld);
            lightPdf = skyDomePdf(h.p, h.ng, h.ns, wWorld);
        }
        else
        {
            wi = sampleCosineHemisphere(u2);
            lightPdf = wi.z * INV_PI;
            wWorld = fr.toWorld(wi);
        }
        if (lightPdf <= 1e-6f)
            continue;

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
        // (from a cave's air, 150 m: what can stop a ray out of the mouth towards the sky is the hill and the trees
        //  over the way in -- not the whole forest's structure out to the horizon)
        if (caveSealedFromSky(h, wWorld) ||
            traceOccluded(offsetRayHit(h, wWorld), wWorld, portal > 0.0f ? 150.0f : INF, inWater, gClip5.w, heldSkip(h)))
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

// THE SUN'S AND THE SKY'S SAMPLES THROUGH ONE SHADOW RAY (2026-11-23, the camera pass's slimming -- see "ONE CALL SITE"
// in Trace.cs.slang): sampleSunSplit and sampleSkySplit, run one after the other at every vertex, were two pasted copies
// of traceOccluded (a ground walk each) in the program, both run every bounce. This is the two of them in one loop --
// the sun's n samples, then the sky's, in that order, each as written above (its own draws, its own tests, its own
// sum), the shadow ray between them one call. sampleSunSplit / sampleSkySplit stay for the other passes; a change to
// either is a change here too. skyOn: the caller's gate on the dome (V2_SKY_NEE_DEPTH)
void sampleSunSkySplit(Hit h, Frame fr, float3 wo, inout Rng rng, BlueNoise bn, int depth, bool inWater, bool skyOn,
                       out float3 sunDiff, out float3 sunSpec, out float3 skyDiff, out float3 skySpec)
{
    sunDiff = float3(0.0f);
    sunSpec = float3(0.0f);
    skyDiff = float3(0.0f);
    skySpec = float3(0.0f);

    // -- the sun's setup (sampleSunSplit)
    const bool sunKey = gParams.sky.sunDir.y > 0.0f;
    const float keyCos = (sunKey && gShadowCfg2.x > 0.0f && gShadowCfg2.x < 1.0f) ? gShadowCfg2.x : keyCosR(gParams.sky);
    const float3 Lsun = keyRadiance(gParams.sky) * ((1.0f - keyCosR(gParams.sky)) / max(1e-9f, 1.0f - keyCos));
    const int nSun = isBlack(Lsun) ? 0 : ((depth < gParams.shadowRayDepth) ? max(1, gParams.shadowRays) : 1);
    const Frame sf = Frame.make(keyDir(gParams.sky));
    const float sunPdf = uniformConePdf(keyCos);
    const float longX = max(1.0f, gShadowCfg.x);

    // -- the sky's (sampleSkySplit)
    float portal = cavePortalShare(h.p, h.ng, h.ns);
    bool skyGo = skyOn;
    if (skyGo && gParams.skyRays <= 0)
    {
        if (portal <= 0.0f || depth > kCavePortalDepth)
            skyGo = false;
        else
            portal = 1.0f;
    }
    const int nSky = skyGo ? ((depth < gParams.skyRayDepth) ? max(1, gParams.skyRays) : 1) : 0;

    [loop] for (int j = 0; j < nSun + nSky; ++j)
    {
        const bool isSun = j < nSun;
        const int i = isSun ? j : j - nSun;
        float3 wWorld, wi;
        float lightPdf;
        if (isSun)
        {
            const float2 uSun = bn.next2DIf(i < 8, kBnDimSun + uint(i), rng);
            wWorld = sf.toWorld(sampleUniformCone(uSun, keyCos));
            wi = fr.toLocal(wWorld);
            if (wi.z <= 0.0f && h.mat.translucency <= 0.0f)
                continue;
            lightPdf = sunPdf;
        }
        else
        {
            const float2 u2 = bn.next2DIf(i < 8, kBnDimSky + uint(i), rng);
            if (portal > 0.0f)
            {
                if (rng.nextFloat() < portal)
                    wWorld = normalize(gClip13.xyz + gClip14.xyz * (2.0f * u2.x - 1.0f) + gClip15.xyz * (2.0f * u2.y - 1.0f) - h.p);
                else
                    wWorld = fr.toWorld(sampleCosineHemisphere(u2));
                wi = fr.toLocal(wWorld);
                lightPdf = skyDomePdf(h.p, h.ng, h.ns, wWorld);
            }
            else
            {
                wi = sampleCosineHemisphere(u2);
                lightPdf = wi.z * INV_PI;
                wWorld = fr.toWorld(wi);
            }
            if (lightPdf <= 1e-6f)
                continue;
        }

        float pdf = 0.0f;
        float3 fD, fS;
        evalOpaqueSplit(h.mat, wo, wi, fD, fS, pdf);
        if (pdf <= 0.0f || (isBlack(fD) && isBlack(fS)))
            continue;
        float3 Lray = Lsun;
        if (!isSun)
        {
            Lray = skyDome(gParams.sky, gAtmoSkyView, gAtmoSamp, wWorld);
            if (isBlack(Lray))
                continue;
        }

        // the shadow ray's arguments: the sun's (the long shadows' lowered ray with it -- sampleSunSplit's notes) or the
        // sky's (the ground mesh, not the columns; 150 m out of a cave's mouth -- sampleSkySplit's)
        float3 wShadow = wWorld;
        bool longOn = false;
        float tMax = INF, softM = -1.0f, lowMax = 0.0f;
        if (isSun)
        {
            const float k = lerp(1.0f, 1.0f / longX, saturate((wWorld.y - 0.087f) / 0.087f));
            if (wWorld.y > 0.0f && k < 1.0f && groundMeshOn()) wShadow = normalize(float3(wWorld.x, wWorld.y * k, wWorld.z));
            longOn = depth == 0 && !inWater && gShadowCfg.x > 1.001f && any(wShadow != wWorld) && longRecvNearGround(h.p);   // (near the ground only -- sampleSunSplit's note)
            lowMax = longOn ? min(16.0f, 0.8f / max(wShadow.y, 1e-3f)) : 0.0f;
        }
        else
        {
            tMax = portal > 0.0f ? 150.0f : INF;
            softM = gClip5.w;
        }
        if (caveSealedFromSky(h, wWorld) ||
            traceOccluded(offsetRayHit(h, wWorld), wWorld, tMax, inWater, softM, heldSkip(h), wShadow, lowMax))
            continue;
        if (longOn)
        {
            const float lowGroundT = gLowGroundT;
            RayDesc lr;
            lr.Origin = offsetRayHit(h, wShadow);
            lr.Direction = wShadow;
            lr.TMin = 1e-5f;
            lr.TMax = min(30.0f * longX, 3.0f / max(wShadow.y, 1e-3f));
            // ...NOT THE FIRST PERSON'S SHADOW-ONLY BODY (MASK_SHADOW -- user 2026-12-03: "still getting 2 shadows on screen"): it
            // has no shoes or calves, so its long shadow never met its true one at the feet -- a second whole body lay out
            // on the sand past the first. Its true shadow stays (the sun's ray above); in F5 the body is MASK_WORLD and long
            const uint lm = 0xFFu & ~MASK_HELD & ~MASK_BACKDROP & ~MASK_CAMONLY & ~MASK_GROUND & ~MASK_SHADOW & ~heldSkip(h);
            lr.TMax = min(lr.TMax, lowGroundT);
            if (lr.TMax > lr.TMin && occludedIn(gScene, lr, lm))
                continue;
        }

        const float w = powerHeuristic(1.0f, lightPdf, 1.0f, pdf);
        const float bladeCut = isSun ? h.grassShade * clamp(0.18f + 0.06f * (max(1.0f, gShadowCfg.x) - 1.0f), 0.0f, 0.40f) : 0.0f;
        const float3 common = Lray * (abs(wi.z) * w / lightPdf) * (1.0f - bladeCut);
        float3 cD = fD * common;
        float3 cS = fS * common;
        if (depth > 0 && gParams.clampIndirect > 0.0f)
        {
            const float m = maxComp(cD + cS);
            if (m > gParams.clampIndirect)
            {
                const float kc = gParams.clampIndirect / m;
                cD *= kc;
                cS *= kc;
            }
        }
        if (isSun)
        {
            sunDiff += cD;
            sunSpec += cS;
        }
        else
        {
            skyDiff += cD;
            skySpec += cS;
        }
    }

    if (nSun > 0)
    {
        const float inv = 1.0f / float(nSun);
        sunDiff *= inv;
        sunSpec *= inv;
        if (inWater)   // (UNDER WATER THE SUN IS PARTLY A GLOW -- sampleSunSplit)
        {
            static const float kWaterSunFill = 0.45f;
            const float up = max(keyDir(gParams.sky).y, 0.0f);
            sunDiff = sunDiff * (1.0f - kWaterSunFill) + h.mat.albedo * INV_PI * Lsun * (up / sunPdf) * kWaterSunFill;
            sunSpec *= 1.0f - kWaterSunFill;
        }
    }
    if (nSky > 0)
    {
        const float inv = 1.0f / float(nSky);
        skyDiff *= inv;
        skySpec *= inv;
    }
}

float3 sampleSky(Hit h, Frame fr, float3 wo, inout Rng rng, int depth, bool inWater)
{
    float3 dif, spc;
    sampleSkySplit(h, fr, wo, rng, BlueNoise.make(uint2(0u, 0u), 0u, 0u), depth, inWater, dif,
                   spc);
    return dif + spc;
}
