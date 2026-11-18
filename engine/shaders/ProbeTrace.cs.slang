// ---------------------------------------------------------------------------
// ProbeTrace.cs.slang -- PHASE A, the rays that feed the irradiance probes.
//
// One thread per (probe, ray). Each casts a ray from a probe's position in a
// direction from the volume's rotated spherical Fibonacci set, shades whatever
// it hits exactly as the camera path would, and writes radiance and distance
// into the ray-data texture. RTXGI's blend pass reads that texture and folds it
// into the octahedral irradiance atlas; nothing here ever touches the atlas.
//
// THE SHADING HERE IS DELIBERATELY ONE BOUNCE AND NO MORE. A probe ray is
// allowed to see direct sunlight, the sky, and the irradiance already stored in
// the probes -- and that last part is the entire trick. Feeding last frame's
// probes back into this frame's probe rays is what makes the cache
// MULTI-BOUNCE: light that took two bounces to arrive was one bounce last
// frame, and one the frame before. The series converges to the full transport
// without any single ray ever going more than one segment. That is why the
// camera path can stop at its first bounce and ask the probes instead.
//
// ---------------------------------------------------------------------------
// EVERY INDEXING CONVENTION IN THIS FILE BELONGS TO RTXGI, NOT TO v2, and each
// one is wrong in a way that does not look wrong.
//
// The probe order, the ray-data layout and the backface encoding are all read
// back by RTXGI's blend shader, which was compiled for RIGHT HAND, Y-UP (the
// -D RTXGI_COORDINATE_SYSTEM=2 in compile_ddgi_shaders.bat). Transposing an
// axis here does not produce a black screen -- it produces a wood lit from
// somewhere plausible but wrong, which is far harder to notice and far harder
// to find. So each convention below is written out with the SDK function it
// mirrors named beside it.
// ---------------------------------------------------------------------------
#include "Shared.slang"
#include "Vecmath.slang"
#include "Material.slang"
#include "Sky.slang"
#include "Ddgi.slang"

RaytracingAccelerationStructure gScene;
// THE FAR TREES' OWN STRUCTURE (World's split, world.h at treePacked_): built only when they change, never
// updated -- gScene holds what moves, the ground and the trees near the eye. Every ray asks both.
RaytracingAccelerationStructure gSceneFar;
ByteAddressBuffer gTriPool;
StructuredBuffer<V6Instance> gInstances;
StructuredBuffer<V6Material> gMaterials;

// RGB radiance in xyz, distance in w. Unpacked float4 rather than RTXGI's
// packed two-channel form -- see the note on probeRayDataFormat in ddgi.h.
RWTexture2DArray<float4> gProbeRayData;

// Last frame's irradiance, so a probe ray can terminate into the cache instead
// of stopping at one bounce. Sampled, not written.
Texture2DArray<float4> gProbeIrradiance;
Texture2DArray<float4> gProbeDistance;
Texture2DArray<float4> gProbeDataTex;
SamplerState gProbeSampler;

// The sky-view table, when the atmosphere path is on. Bound unconditionally --
// atmosphere.h creates the texture whether the feature is enabled or not -- so
// there is no unbound-resource case to guard; sky.atmoOn decides whether
// skyDome() actually reads it.
Texture2D<float4> gProbeAtmoSky;
SamplerState gProbeAtmoSamp;

cbuffer gProbeCB
{
    V6DdgiConsts gDdgi;
    V6Sky gProbeSky;
    uint gProbeSeed;
    uint gProbeTick;
    int gProbeUseCache;   // sample last frame's probes on the far end of a ray
    float gProbePad;
};

// ---------------------------------------------------------------------------
// Which probe a linear index is, in grid coordinates.
//
// Mirrors DDGIGetProbeCoords() in ProbeIndexing.hlsl for the RIGHT-hand Y-up
// branch. Note that Y -- the vertical axis, the one a forest cares about --
// strides by countX*countZ, NOT by countX. Getting this the obvious way round
// stacks the wood sideways.
// ---------------------------------------------------------------------------
int3 probeCoords(int probeIndex)
{
    int3 c;
    c.x = probeIndex % gDdgi.probeCounts.x;
    c.y = probeIndex / (gDdgi.probeCounts.x * gDdgi.probeCounts.z);
    c.z = (probeIndex / gDdgi.probeCounts.x) % gDdgi.probeCounts.z;
    return c;
}

// Mirrors DDGIGetProbeWorldPosition(). The grid is centred on the origin, so a
// coordinate is measured from the middle rather than the corner; the scroll
// offsets are how a moving volume renumbers its probes without moving them.
float3 probeWorldPosition(int3 coords)
{
    const float3 half = (float3(gDdgi.probeCounts) - 1.0f) * 0.5f;
    const float3 local = (float3(coords) - half) * gDdgi.probeSpacing;
    return gDdgi.origin + local + float3(gDdgi.probeScroll) * gDdgi.probeSpacing;
}

// Mirrors RTXGISphericalFibonacci() + the volume's ray rotation.
//
// THE ROTATION IS WHY 192 RAYS IS ENOUGH. The Fibonacci set is fixed, so on its
// own a probe would sample the same 192 directions forever and never see what
// falls between them. RTXGI hands over a fresh random quaternion every frame;
// the blend pass integrates over all of them, so the effective sample count is
// 192 times however many frames the hysteresis remembers.
float3 sphericalFibonacci(float i, float n)
{
    const float b = (sqrt(5.0f) * 0.5f + 0.5f) - 1.0f;
    const float phi = TWO_PI * frac(i * b);
    const float cosTheta = 1.0f - (2.0f * i + 1.0f) * (1.0f / n);
    const float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));
    return float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta);
}

float3 rotateByQuat(float3 v, float4 q)
{
    const float3 u = q.xyz;
    return v + 2.0f * cross(u, cross(u, v) + q.w * v);
}

float3 probeRayDirection(int rayIndex)
{
    return normalize(rotateByQuat(sphericalFibonacci(float(rayIndex), float(gDdgi.numRays)),
                                  gDdgi.rayRotation));
}

// ---------------------------------------------------------------------------
// The same hit as the camera path takes, minus everything only a camera needs.
// Shares loadPackedTri / groundShade / faceNormal semantics with
// Trace.cs.slang; kept as its own small copy rather than a shared include
// because a probe never needs the water BSDF, the tint, or the guides.
// ---------------------------------------------------------------------------
uint loadPackedTri(uint triOffset, uint primitiveIndex)
{
    const uint byteOfs = (triOffset + primitiveIndex) * 2u;
    const uint dword = gTriPool.Load(byteOfs & ~3u);
    return ((byteOfs & 2u) != 0u) ? (dword >> 16) : (dword & 0xFFFFu);
}

uint hashVoxel(int3 v)
{
    uint h = uint(v.x) * 374761393u + uint(v.y) * 1103515245u + uint(v.z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

uint groundShade(uint packed, float3 p, float3 ng)
{
    const uint mtl = triMaterial(packed);
    uint base, count;
    // -----------------------------------------------------------------------
    // THIS IS A COPY OF Trace.cs.slang's groundShade AND IT HAD DRIFTED.
    //
    // Its own note below says the probes "have to agree with the camera", and
    // by 2026-09-14 they did not, in two ways that both pre-date the wheat
    // ramp: the BIRCH grass and the SAND ramp were added to the camera's copy
    // and never to this one, so a birch blade and a whole beach fell through to
    // `return mtl` and bounced the darkest shade of their family flat. Both
    // families are here now.
    //
    // The third was the strand row itself -- see the note over it below.
    //
    // A THIRD COPY IS WHAT WOULD FIX THIS PROPERLY: one function in
    // Shared.slang, included by both. Not done here because that is a change to
    // the camera's hot path, and this pass is about a colour.
    // -----------------------------------------------------------------------
    if (mtl >= kGrass0 && mtl < kGrass0 + kGrassCount) { base = kGrass0; count = kGrassCount; }
    else if (mtl >= kBGrass0 && mtl < kBGrass0 + kBGrassCount) { base = kBGrass0; count = kBGrassCount; }
    else if (mtl >= kWheat0 && mtl < kWheat0 + kWheatCount) { base = kWheat0; count = kWheatCount; }
    else if (mtl >= kBWheat0 && mtl < kBWheat0 + kBWheatCount) { base = kBWheat0; count = kBWheatCount; }
    else if (mtl >= kSoil0 && mtl < kSoil0 + kSoilCount) { base = kSoil0; count = kSoilCount; }
    else if (mtl >= kLitter0 && mtl < kLitter0 + kLitterCount) { base = kLitter0; count = kLitterCount; }
    // Rock is one id and six shades, and the probes must agree with the camera
    // about which -- see the ramp note in Trace.cs.slang.
    else if (mtl == kRock) { base = kStone0; count = kStoneCount; }
    else if (mtl == kSand) { base = kSand0; count = kSandCount; }
    else return mtl;
    const int3 v = int3(floor((p - ng * (0.5f * kVoxelM)) / kVoxelM));
    // A blade takes its shade from its height above the soil rather than from
    // the hash -- see the long note in Trace.cs.slang. The probes have to agree
    // with the camera about this: a blade lit as a flat green here and shaded
    // as a gradient there is a floor whose bounce light does not match the
    // surface it came off.
    //
    // AND THE ROW HAS TO BE HALVED THE WAY THE HOST HALVED THE BASE. The camera
    // gained `>> kStrandRowShift` when STRAND_ROW_STEP went to 2 to buy 32-voxel
    // blades; this copy did not, so it was subtracting a halved base from a
    // full y and every blade in the probes read a row roughly twice what it is
    // -- which the mask then wrapped. Every blade bounced an arbitrary shade.
    const uint strand = triStrand(packed);
    if (strand != 0u &&
        (base == kGrass0 || base == kBGrass0 || base == kWheat0 || base == kBWheat0))
    {
        // MODULO kStrandPhases -- the same arithmetic the main trace uses,
        // and it has to STAY the same: this is the probe pass, so a
        // disagreement here lights the world from one ramp and draws it
        // with another. See STRAND_PHASES in voxelworld.h.
        const uint strandBase = (strand - 1u) % kStrandPhases;
        const uint row = (uint(int(v.y) >> kStrandRowShift) + kStrandPhases
                          - strandBase) % kStrandPhases;
        return base + min(row, count - 1u);
    }
    // -- ...AND THE FLOOR DOES NOT GET THE WHOLE RAMP UNDER THE OAKS ------
    //
    // (user 2026-09-17: "make the terrain in the oak forest match the same
    //  green as the grass strands.")
    //
    // The ground and the grass were ALREADY the same ramp and still did not
    // match, because the two halves of this function read it differently. The
    // gradient above walks a blade from the soil up, and short grass is 3 to 6
    // voxels -- so at one shade per STRAND_ROW_STEP a blade stops at shade 2
    // and the top three greens are ones nothing standing in the wood wears.
    // The scatter below then handed the floor all six, and half the ground
    // came out a green with no grass to match it: measured 0.3048 albedo
    // luminance against the blades' 0.2358, 29% brighter.
    //
    // So the floor scatters over what the sward REACHES. That is the gradient's
    // own argument, not a correction to it -- this ramp is a light field over
    // height, and ground between blades sits at the height of their buried
    // bases, not at their tips.
    //
    // ONLY THE SCATTER. `count` is left alone above so the gradient still has
    // the whole ramp to climb, which is what a tall blade would need if the
    // grass ceiling ever rises -- and mat::BGRASS_FLOOR_COUNT would then rise
    // with it, by construction.
    const uint scatter = (base == kBGrass0) ? kBGrassFloorCount : count;
    // -- ...AND THE FLOOR UNDER THE OAKS DEALS THEM A BLADE'S OWN ODDS -
    //
    // (user 2026-09-17: "take the terrain grass, and make it match the
    //  same colors as the grass strand grass".)
    //
    // SAME PAINTS, DIFFERENT RECIPE, DIFFERENT COLOUR. Narrowing the
    // floor to the three shades a blade can reach made the two share a
    // palette and not an appearance: a uniform scatter mixes them
    // 33/33/33 while a blade lays them down its own height, two voxels
    // per shade from the soil, so a short blade never reaches the top
    // one at all. Measured, the ground came out 15.5% brighter than the
    // grass standing in it.
    //
    // The weights are COUNTED off the blade heights the oak actually
    // grows -- see VoxelTerrain::bladeShadeWeight, which derives them at
    // compile time and is asserted against these. 8 / 7 / 3 of 18.
    if (base == kBGrass0)
    {
        const uint w = hashVoxel(v) % (kBGrassFloorW0 + kBGrassFloorW1 + kBGrassFloorW2);
        return base + (w < kBGrassFloorW0
                           ? 0u
                           : (w < kBGrassFloorW0 + kBGrassFloorW1 ? 1u : 2u));
    }
    return base + hashVoxel(v) % scatter;
}

float3 faceNormal(uint dir)
{
    switch (dir)
    {
    case 0: return float3(0.0f, 1.0f, 0.0f);
    case 1: return float3(0.0f, -1.0f, 0.0f);
    case 2: return float3(1.0f, 0.0f, 0.0f);
    case 3: return float3(-1.0f, 0.0f, 0.0f);
    case 4: return float3(0.0f, 0.0f, 1.0f);
    default: return float3(0.0f, 0.0f, -1.0f);
    }
}

float3 offsetRay(float3 p, float3 ng, float3 dir)
{
    const float scale = max(3e-5f, 2e-6f * maxComp(abs(p)));
    return p + faceforward3(ng, dir) * scale;
}

bool traceOccluded(float3 o, float3 d, float tmax)
{
    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 1e-5f;
    ray.TMax = tmax;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(gScene, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE,
                     0xFFu & ~MASK_BACKDROP & ~MASK_CAMONLY, ray);   // (the showcase's studio shadows nothing -- MASK_BACKDROP)
    q.Proceed();
    if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT) return true;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> qf;   // (the far trees -- gSceneFar)
    qf.TraceRayInline(gSceneFar, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE,
                      0xFFu & ~MASK_BACKDROP & ~MASK_CAMONLY, ray);
    qf.Proceed();
    return qf.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

[numthreads(32, 1, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    const int rayIndex = int(tid.x);
    const int probeIndex = int(tid.y);
    if (rayIndex >= gDdgi.numRays) return;

    const int numProbes = gDdgi.probeCounts.x * gDdgi.probeCounts.y * gDdgi.probeCounts.z;
    if (probeIndex >= numProbes) return;

    const int3 coords = probeCoords(probeIndex);

    // WHERE THE RESULT GOES. The ray-data texture is (rayIndex, probe-within-
    // slice, slice), and the slice is the VERTICAL axis -- mirrors
    // GetDDGIVolumeTextureDimensions(), which sets height to countX*countZ and
    // the array size to countY for a Y-up volume.
    const uint3 dst = uint3(uint(rayIndex),
                            uint(coords.x + coords.z * gDdgi.probeCounts.x),
                            uint(coords.y));

    // A probe classified as inactive is inside geometry and sees nothing worth
    // having. Skipping it is where most of the ray budget is won back -- in a
    // wood a good fraction of any grid is underground or inside a trunk.
    // THE PROBE-DATA TEXTURE IS NOT SHAPED LIKE THE RAY-DATA TEXTURE, and
    // reusing dst here was wrong. Ray data is (ray, probe-within-plane, plane)
    // -- 192 x 400 x 8 -- because GetDDGIVolumeTextureDimensions folds x and z
    // together for that one type only. Every other volume texture keeps the
    // probe grid's own shape, so probe data is 20 x 20 x 8 and is addressed
    // (x, z, y), exactly as DDGIGetProbeTexelCoords() does it.
    //
    // Indexed the old way, x ran to 399 on a texture 20 wide: a read far out of
    // bounds, which D3D12 answers with zero rather than an error -- so every
    // probe read as active with no relocation offset, and nothing anywhere said
    // so.
    const float4 pdata =
        gProbeDataTex[uint3(uint(coords.x), uint(coords.z), uint(coords.y))];
    // w < 0 marks inactive in RTXGI's probe-data encoding; the xyz is the
    // relocation offset, applied below.
    const bool inactive = (gDdgi.useClassification != 0) && (pdata.w < 0.0f);

    float3 origin = probeWorldPosition(coords) + pdata.xyz;
    const float3 dir = probeRayDirection(rayIndex);

    if (inactive)
    {
        gProbeRayData[dst] = float4(0.0f, 0.0f, 0.0f, gDdgi.maxRayDistance);
        return;
    }

    RayDesc ray;
    ray.Origin = origin;
    ray.Direction = dir;
    ray.TMin = 0.0f;
    ray.TMax = gDdgi.maxRayDistance;

    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, 0xFF, ray);
    q.Proceed();
    // ...and the far trees (gSceneFar), no further than that: the nearer hit is the ray's
    const bool nearHit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    RayDesc fr = ray;
    if (nearHit) fr.TMax = q.CommittedRayT();
    RayQuery<RAY_FLAG_FORCE_OPAQUE> qf;
    qf.TraceRayInline(gSceneFar, RAY_FLAG_FORCE_OPAQUE, 0xFF, fr);
    qf.Proceed();
    const bool farHit = qf.CommittedStatus() == COMMITTED_TRIANGLE_HIT;

    if (!nearHit && !farHit)
    {
        // Missed: the sky, at full distance. The distance matters as much as
        // the radiance -- the blend pass builds a depth map from it that later
        // lookups use to reject probes on the far side of a wall.
        gProbeRayData[dst] = float4(skyDome(gProbeSky, gProbeAtmoSky, gProbeAtmoSamp, dir), gDdgi.maxRayDistance);
        return;
    }

    const float t = farHit ? qf.CommittedRayT() : q.CommittedRayT();
    const float3 p = origin + dir * t;
    const V6Instance inst = gInstances[farHit ? qf.CommittedInstanceID() : q.CommittedInstanceID()];
    const uint packed = loadPackedTri(inst.triOffset, farHit ? qf.CommittedPrimitiveIndex() : q.CommittedPrimitiveIndex());
    float3x4 o2w = q.CommittedObjectToWorld3x4();
    if (farHit) o2w = qf.CommittedObjectToWorld3x4();
    const float3 ng = mul((float3x3)o2w, faceNormal(triDir(packed)));

    // A BACKFACE HIT IS A NEGATIVE DISTANCE, and that is a message rather than
    // a measurement. RTXGI counts the backfaces a probe sees and relocates any
    // probe that sees too many -- that is how a probe buried in a trunk climbs
    // out. The 0.2 scale is the SDK's own convention (DDGIStoreProbeRay-
    // BackfaceHit); the relocation pass expects exactly it.
    if (dot(ng, dir) > 0.0f)
    {
        gProbeRayData[dst] = float4(0.0f, 0.0f, 0.0f, -t * 0.2f);
        return;
    }

    // A loose piece carries its final shade already -- see KIND_LOOSE. The
    // table offset is this place's, exactly as in Trace.cs.slang: gMaterials
    // holds the sandbox's entries and then the arcade's. See V6Params::matBase.
    // ...AND THE SAME OVERRIDE THE CAMERA PATH TAKES, for the reason the note
    // over V6DdgiConsts::matBase already gives: a probe that lit the world out
    // of one set of albedos while the camera drew another would put the wrong
    // bounce colour on everything near it, which is the hardest kind of
    // lighting bug to attribute. See V6Instance::matBase.
    const uint matBase = (inst.matBase != 0u) ? inst.matBase : gDdgi.matBase;
    V6Material L = gMaterials[matBase + ((inst.kind == KIND_LOOSE)
                                             ? triMaterial(packed)
                                             : groundShade(packed, p, ng))];
    float3 albedo = L.albedo;
    if (inst.kind == KIND_TREE) albedo *= inst.tint;

    // -- direct sun, one shadow ray -----------------------------------------
    float3 radiance = float3(0.0f);
    const float3 sunDir = gProbeSky.sunDir;
    const float ndl = dot(ng, sunDir);
    if (ndl > 0.0f && !isBlack(gProbeSky.sunRadiance))
    {
        if (!traceOccluded(offsetRay(p, ng, sunDir), sunDir, INF))
        {
            // Lambert only. A probe stores IRRADIANCE -- a cosine-weighted
            // integral over the hemisphere -- so a specular lobe evaluated for
            // one outgoing direction would be meaningless to it, and a
            // view-dependent term stored in a view-independent cache is exactly
            // the sort of thing that makes probe GI look wrong when the camera
            // turns. Diffuse only, on purpose.
            // TIMES THE SOLAR SOLID ANGLE, and leaving it out is the single
            // most expensive mistake this shader can make.
            //
            // sky.sunRadiance is the disk's RADIANCE -- a five-figure number.
            // What a surface receives is that radiance integrated over the
            // solid angle the disk subtends, which for a half-degree sun is
            // about 6.7e-5 steradians. The camera path never has to say this
            // because its NEE divides by the sampling pdf, and 1/pdf for a cone
            // sample IS the solid angle. A probe shader does no such division,
            // so it has to write the factor down.
            //
            // Omitted, this term comes out ~15000x too large. It does not show
            // as a white image, because the irradiance atlas is a UNORM and
            // simply saturates -- so the cache pins at its maximum and the
            // wood looks merely, plausibly, far too bright.
            radiance += albedo * INV_PI * gProbeSky.sunRadiance * ndl * kSunSolidAngle;
        }
    }

    // -- sky, as ambient from the visible hemisphere -------------------------
    //
    // Irradiance from a hemisphere of uniform radiance L is PI * L, so a
    // Lambert surface leaves with albedo * L. The half is for the sky this
    // point cannot actually see: the probe traces no second ray here, and in a
    // canopy an unoccluded dome would be a large overestimate.
    radiance += albedo * skyDome(gProbeSky, gProbeAtmoSky, gProbeAtmoSamp, ng) * 0.5f;

    // -- last frame's probes: the bounce that makes the cache multi-bounce ----
    if (gProbeUseCache != 0)
    {
        const float3 E = ddgiSampleIrradiance(p, ng, dir, gDdgi, gProbeIrradiance,
                                              gProbeDistance, gProbeDataTex, gProbeSampler);
        // THE 1/PI AND THE CLAMP ARE BOTH LOAD-BEARING, and both are RTXGI's
        // own (see its probe shader). This term feeds the atlas back into
        // itself, so it is a geometric series and its RATIO is what matters,
        // not its value:
        //
        //   without the 1/PI the ratio gains a factor of PI every iteration and
        //   the cache diverges rather than converges -- brightness that climbs
        //   frame after frame and never settles;
        //
        //   the 0.9 ceiling on albedo keeps the ratio strictly below one, so a
        //   white surface in a white room cannot reach a sum that never ends.
        //
        // A DIVERGING ERROR IS A FEEDBACK GAIN BUG, not a scale bug. If this
        // wood ever brightens with every pass, look here first.
        radiance += (min(albedo, 0.9f) * INV_PI) * E;
    }

    gProbeRayData[dst] = float4(radiance, t);
}
