// ---------------------------------------------------------------------------
// TraceSurface.slang -- part of Trace.cs.slang: what a hit IS: the build hologram, the demodulated channels, face normals, the ground shade, offsetting a ray off a surface, projecting into a camera, and the Hit itself.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// THE BUILD HOLOGRAM ([B] -- see V6Params::buildOn). gBuildVol is the model to
// be placed, one material id per voxel (0 empty), texel (x, z, y) because that
// is the engine's VoxAsset order. gHolo is what the camera sees of it --
// colour and coverage, written for EVERY pixel every frame (zero where there is
// none) and blended in by the tone map, after the denoiser.
// ---------------------------------------------------------------------------
Texture3D<uint> gBuildVol;
RWTexture2D<float4> gHolo;

// The first solid voxel of the build model along a WORLD ray, nearer than tMax.
// A 3-D DDA in the model's own voxel grid: the rows take a world point to voxel
// coordinates (rotation, scale 1/VOXEL_M, translation), so t stays a world
// distance and the face normal comes back through the transpose.
bool buildMarch(float3 o, float3 d, float tMax, out float tHit, out float3 nWorld, out uint id)
{
    tHit = 0.0f;
    nWorld = float3(0.0f, 1.0f, 0.0f);
    id = 0u;
    uint3 dims;
    gBuildVol.GetDimensions(dims.x, dims.y, dims.z);   // (sx, sz, sy)
    const float3 size = float3(float(dims.x), float(dims.z), float(dims.y));   // model x, y, z
    const float3 r0 = gParams.buildRow0.xyz, r1 = gParams.buildRow1.xyz, r2 = gParams.buildRow2.xyz;
    const float3 lo = float3(dot(r0, o) + gParams.buildRow0.w, dot(r1, o) + gParams.buildRow1.w,
                             dot(r2, o) + gParams.buildRow2.w);
    const float3 ld = float3(dot(r0, d), dot(r1, d), dot(r2, d));
    // the box [0, size)
    const float3 inv = 1.0f / select(abs(ld) > 1e-8f, ld, float3(1e-8f));
    const float3 ta = (0.0f - lo) * inv, tb = (size - lo) * inv;
    const float t0 = max(max(max(min(ta.x, tb.x), min(ta.y, tb.y)), min(ta.z, tb.z)), 0.0f);
    const float t1 = min(min(max(ta.x, tb.x), max(ta.y, tb.y)), max(ta.z, tb.z));
    if (t1 <= t0 || t0 >= tMax) return false;

    const float3 p = lo + ld * (t0 + 1e-4f);
    int3 v = int3(clamp(floor(p), float3(0.0f), size - 1.0f));
    const int3 stp = int3(sign(ld));
    const float3 next = (float3(v) + max(float3(stp), 0.0f) - lo) * inv;   // t to the next boundary
    float3 tNext = select(stp != 0, next, float3(1e30f));
    const float3 tDelta = select(stp != 0, abs(inv), float3(1e30f));
    int axis = (ta.x > ta.y && ta.x > ta.z) ? 0 : ((ta.y > ta.z) ? 1 : 2);
    if (t0 > 0.0f) axis = (min(ta.x, tb.x) >= min(ta.y, tb.y) && min(ta.x, tb.x) >= min(ta.z, tb.z)) ? 0
                       : (min(ta.y, tb.y) >= min(ta.z, tb.z)) ? 1 : 2;
    float t = t0;
    const int maxSteps = int(size.x + size.y + size.z) + 3;
    for (int s = 0; s < maxSteps; ++s)
    {
        if (any(v < 0) || any(v >= int3(size))) return false;
        if (t >= tMax) return false;
        const uint m = gBuildVol.Load(int4(v.x, v.z, v.y, 0));
        if (m != 0u)
        {
            float3 nl = float3(0.0f);
            nl[axis] = -float(stp[axis]);
            nWorld = normalize(r0 * nl.x + r1 * nl.y + r2 * nl.z);
            tHit = t;
            id = m;
            return true;
        }
        if (tNext.x < tNext.y && tNext.x < tNext.z) { v.x += stp.x; t = tNext.x; tNext.x += tDelta.x; axis = 0; }
        else if (tNext.y < tNext.z)                 { v.y += stp.y; t = tNext.y; tNext.y += tDelta.y; axis = 1; }
        else                                        { v.z += stp.z; t = tNext.z; tNext.z += tDelta.z; axis = 2; }
    }
    return false;
}

// THE WIRE OUTLINE (user 2026-11-29: "make the white outline not voxels, but a thin line" -- "like make the outliens wire
// outlines white"): the same march over the build volume -- here the hovered thing's OWN voxels -- and a hit counts only
// on a face's rim where the cell across that rim is empty, i.e. on the shape's outer edges, a line about a pixel and a
// half wide whatever the distance. tMax is the scene's hit plus a little: the volume IS the real thing's voxels, so
// its faces are at the scene's own depth
bool buildOutline(float3 o, float3 d, float tMax, out float tHit)
{
    tHit = 0.0f;
    uint3 dims;
    gBuildVol.GetDimensions(dims.x, dims.y, dims.z);   // (sx, sz, sy)
    const float3 size = float3(float(dims.x), float(dims.z), float(dims.y));   // model x, y, z
    const float3 r0 = gParams.buildRow0.xyz, r1 = gParams.buildRow1.xyz, r2 = gParams.buildRow2.xyz;
    const float3 lo = float3(dot(r0, o) + gParams.buildRow0.w, dot(r1, o) + gParams.buildRow1.w,
                             dot(r2, o) + gParams.buildRow2.w);
    const float3 ld = float3(dot(r0, d), dot(r1, d), dot(r2, d));
    const float3 inv = 1.0f / select(abs(ld) > 1e-8f, ld, float3(1e-8f));
    const float3 ta = (0.0f - lo) * inv, tb = (size - lo) * inv;
    const float t0 = max(max(max(min(ta.x, tb.x), min(ta.y, tb.y)), min(ta.z, tb.z)), 0.0f);
    const float t1 = min(min(max(ta.x, tb.x), max(ta.y, tb.y)), max(ta.z, tb.z));
    if (t1 <= t0 || t0 >= tMax) return false;
    const float3 p0 = lo + ld * (t0 + 1e-4f);
    int3 v = int3(clamp(floor(p0), float3(0.0f), size - 1.0f));
    const int3 stp = int3(sign(ld));
    const float3 next = (float3(v) + max(float3(stp), 0.0f) - lo) * inv;
    float3 tNext = select(stp != 0, next, float3(1e30f));
    const float3 tDelta = select(stp != 0, abs(inv), float3(1e30f));
    int axis = (min(ta.x, tb.x) >= min(ta.y, tb.y) && min(ta.x, tb.x) >= min(ta.z, tb.z)) ? 0
             : (min(ta.y, tb.y) >= min(ta.z, tb.z)) ? 1 : 2;
    float t = t0;
    const int maxSteps = int(size.x + size.y + size.z) + 3;
    for (int s = 0; s < maxSteps; ++s)
    {
        if (any(v < 0) || any(v >= int3(size))) return false;
        if (t >= tMax) return false;
        if (gBuildVol.Load(int4(v.x, v.z, v.y, 0)) != 0u)
        {
            // (the face's rim: within `lw` of an edge whose neighbour across it is empty)
            const float lw = clamp(t * 0.0024f / 0.1f, 0.02f, 0.35f);   // (~1.5 px, in voxels)
            const float3 p = lo + ld * t;
            bool edge = false;
            [unroll] for (int a = 0; a < 3; ++a)
            {
                if (a == axis) continue;
                const float f = p[a] - float(v[a]);
                int3 e = int3(0, 0, 0);
                e[a] = 1;
                const int3 lo3 = v - e, hi3 = v + e;
                const bool emptyLo = any(lo3 < 0) || gBuildVol.Load(int4(lo3.x, lo3.z, lo3.y, 0)) == 0u;
                const bool emptyHi = any(hi3 >= int3(size)) || gBuildVol.Load(int4(hi3.x, hi3.z, hi3.y, 0)) == 0u;
                if ((f < lw && emptyLo) || (f > 1.0f - lw && emptyHi)) edge = true;
            }
            tHit = t;
            return edge;
        }
        if (tNext.x < tNext.y && tNext.x < tNext.z) { v.x += stp.x; t = tNext.x; tNext.x += tDelta.x; axis = 0; }
        else if (tNext.y < tNext.z)                 { v.y += stp.y; t = tNext.y; tNext.y += tDelta.y; axis = 1; }
        else                                        { v.z += stp.z; t = tNext.z; tNext.z += tDelta.z; axis = 2; }
    }
    return false;
}

// ---------------------------------------------------------------------------
// PHASE B -- the demodulated channels.
//
// The guides above are what DLSS Ray Reconstruction reads, and RR does its own
// demodulation internally from them. These four are the OTHER consumer: NRD,
// and anything else that has to be handed lighting with the texture already
// divided out. They are written only when gParams.demodulate is set, so the
// Ray Reconstruction path -- which wants the composited colour and its guides,
// and nothing else -- pays nothing for them.
//
// WHY THE SPLIT HAS TO HAPPEN HERE AND NOT IN THE PASS. A demodulation pass
// downstream can divide a composited image by an albedo, but it cannot take
// radiance apart into the lobe that produced it: once diffuse and specular have
// been summed into one pixel, which fraction belonged to which is gone. That
// fraction is known exactly at the vertex where the BSDF was evaluated, and
// nowhere else -- so the SPLIT is made here and the DIVISION is the pass.
//
// gEmission is what no albedo modulates at all: sky seen directly down the
// primary ray, and the light the haze scatters in on the way. It has to be held
// out or the remultiply at the end would tint the sky with whatever surface
// happened to be behind it.
// ---------------------------------------------------------------------------
RWTexture2D<float4> gDiffRadiance; // diffuse-lobe radiance, still modulated
RWTexture2D<float4> gSpecRadiance; // specular-lobe radiance, still modulated
RWTexture2D<float4> gEmission;     // modulated by nothing: sky, and in-scatter
// The exact divisor for gDiffRadiance: the surface albedo with NO lobe weight
// folded in. Deliberately NOT gGuideAlbedo, which carries an extra (1 - kt) for
// Ray Reconstruction's benefit -- the translucency lobe is modulated by kt
// rather than (1 - kt), and both lobes land in this one channel, so the only
// factor they share is the albedo itself. Dividing by anything else would not
// invert.
RWTexture2D<float4> gDemodAlbedo;

cbuffer gParamsCB
{
    V6Params gParams;
};

// ---------------------------------------------------------------------------
// The face direction was recorded when the quad was emitted, so the normal is
// exact rather than reconstructed -- no cross product, and no need to keep a
// vertex buffer readable after the structure is built.
//
// Material in the low byte, face direction in the high byte, matching packTri()
// in voxelworld.h.
// ---------------------------------------------------------------------------
uint loadPackedTri(uint triOffset, uint primitiveIndex)
{
    // The pool is addressed in uint16 units; a ByteAddressBuffer loads 32 bits
    // from a 4-byte-aligned offset, so take the dword containing it and pick
    // the half.
    const uint byteOfs = (triOffset + primitiveIndex) * 2u;
    const uint dword = gTriPool.Load(byteOfs & ~3u);
    return ((byteOfs & 2u) != 0u) ? (dword >> 16) : (dword & 0xFFFFu);
}

// ---------------------------------------------------------------------------
// WHICH SHADE OF GROUND THIS VOXEL IS.
//
// A pine's bark is half a dozen browns scattered voxel by voxel, and that
// scatter is most of why a trunk reads as bark rather than as a painted
// cylinder. The ground used to pick its shade from a three-metre noise field
// instead, so it read as patches of one green beside patches of another -- the
// same six colours, arranged like a map instead of like a material.
//
// So the mesher stores only which FAMILY a face belongs to -- grass, soil,
// litter -- and the shade is drawn here, from a hash of the voxel the ray
// landed in. That is one integer hash on a path that already has the hit point
// in hand, and it is strictly cheaper than the alternative: a material that
// changed every three metres broke the top-face merge at every patch boundary,
// so naming only the family leaves longer runs and FEWER triangles than the
// patches cost.
// ---------------------------------------------------------------------------
uint hashVoxel(int3 v)
{
    // The same avalanche as ihash3 in core/noise.h. It does not have to agree
    // with the host -- nothing on the host asks this question -- but there is
    // no reason to invent a second one.
    uint h = uint(v.x) * 374761393u + uint(v.y) * 1103515245u + uint(v.z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// TAKES THE WHOLE PACKED WORD, not just the material byte, because a grass
// blade's shade is not drawn from the same place the ground's is -- see the
// gradient below.
uint groundShade(uint packed, float3 p, float3 ng)
{
    const uint mtl = triMaterial(packed);
    uint base, count;
    if (mtl >= kGrass0 && mtl < kGrass0 + kGrassCount)
    {
        base = kGrass0;
        count = kGrassCount;
    }
    else if (mtl >= kBGrass0 && mtl < kBGrass0 + kBGrassCount)
    {
        base = kBGrass0;
        count = kBGrassCount;
    }
    else if (mtl >= kWheat0 && mtl < kWheat0 + kWheatCount)
    {
        base = kWheat0;
        count = kWheatCount;
    }
    else if (mtl >= kBWheat0 && mtl < kBWheat0 + kBWheatCount)
    {
        base = kBWheat0;
        count = kBWheatCount;
    }
    else if (mtl >= kSoil0 && mtl < kSoil0 + kSoilCount)
    {
        base = kSoil0;
        count = kSoilCount;
    }
    else if (mtl >= kLitter0 && mtl < kLitter0 + kLitterCount)
    {
        base = kLitter0;
        count = kLitterCount;
    }
    else if (mtl == kRock)
    {
        // ROCK IS ONE ID AND SIX SHADES. The mesher writes kRock for a whole
        // hillside so its faces merge into long runs; the variation is spent
        // here instead, per voxel, exactly as grass and soil already do it.
        base = kStone0;
        count = kStoneCount;
    }
    else if (mtl == kSand)
    {
        // SAND IS ONE ID AND FOUR SHADES, for the reason ROCK is -- and on a
        // beach the reason is sharper. bankShaped flattens the shore on
        // purpose, so a beach is a wide dead-level plane; one flat colour over
        // that reads as painted board, which is what "the white bank" was.
        base = kSand0;
        count = kSandCount;
    }
    else
    {
        return mtl; // water, and everything a model brought with it
    }

    // HALF A VOXEL ALONG THE NORMAL, so the sample lands INSIDE the voxel the
    // face belongs to rather than exactly on its boundary -- where the floor of
    // a coordinate is a coin toss and every edge in the frame would shimmer
    // between two shades as the camera moved.
    const int3 v = int3(floor((p - ng * (0.5f * kVoxelM)) / kVoxelM));

    // -----------------------------------------------------------------------
    // A BLADE IS A GRADIENT, NOT A SCATTER.
    //
    // The hash above is right for the ground, which is a material seen from
    // above: what varies over a lawn is the plant, and the plant changes from
    // one tuft to the next. A standing blade is the opposite case. Its base is
    // buried in its own sward and sees almost no sky; its tip sees all of it.
    // Scattering shades up a blade paints that away and leaves a green stick.
    //
    // So a strand reads the ramp ALONG ITS HEIGHT -- kGrass0 at the soil, the
    // lightest green at the tip -- and the ramp is already sorted that way,
    // being the pines' own foliage taken in order of luminance.
    //
    // MEASURED FROM THE GROUND, NOT NORMALISED PER BLADE, which is a choice
    // and not a shortcut. Normalising would make every strand span the whole
    // ramp, so a three-voxel blade and a six-voxel one standing side by side
    // would disagree about the colour of the same height -- per-blade paint
    // rather than a light field. Absolute, they agree everywhere, short blades
    // stay dark because a short blade IS in shadow, and only the ones tall
    // enough to clear the sward carry a lit tip.
    //
    // The row comes back from the three bits the mesher stored: modular
    // arithmetic, so it is right below sea level too, where v.y is negative.
    // -----------------------------------------------------------------------
    const uint strand = triStrand(packed);
    // ALL FOUR BLADE RAMPS READ ALONG THE BLADE. `base` and `count` already say
    // which one this is, so the gradient is written once for every wood and for
    // both the green and the gone-over -- the straw ramps are the same
    // mechanism on a taller blade with a longer ramp (ten shades instead of
    // six, so it reaches a tuft's tip rather than running out halfway up it).
    if (strand != 0u &&
        (base == kGrass0 || base == kBGrass0 || base == kWheat0 || base == kBWheat0))
    {
        // HALVED, THE SAME WAY THE HOST HALVED THE BASE -- see the note over
        // STRAND_MAX_ROWS in voxelworld.h. `>>` on a signed int is arithmetic,
        // so this is floor division and the two agree at every y.
        // MODULO kStrandPhases, NOT MASKED. The host encodes the blade's base
// row the same way -- see STRAND_PHASES in voxelworld.h -- because zero
// is the "not a blade" sentinel and only 31 codes are left. Masking by
// the field gave the host 1..32, and one ground row in thirty-two packed
// onto the sentinel and dropped out of this branch entirely.
        const uint strandBase = (strand - 1u) % kStrandPhases;
        uint row = (uint(int(v.y) >> kStrandRowShift) + kStrandPhases - strandBase)
                   % kStrandPhases;
        // -- ...AND THE STRAW STILL PAIRS ITS ROWS ----------------------
        //
        // Ten shades over a fifteen-to-twenty voxel tuft: at one shade per
        // voxel it would reach its lightest halfway up and stand there, which
        // is exactly what the note over these ramps argues against. The green
        // ramps are six shades over a six-voxel blade and want every voxel.
        // Both read the SAME stored base -- the host now keeps it at full
        // resolution, so the halving is free to live on this side.
        if (base == kWheat0 || base == kBWheat0) row >>= 1;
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
        const uint wt[6] = {kBGrassFloorW0, kBGrassFloorW1, kBGrassFloorW2,
                            kBGrassFloorW3, kBGrassFloorW4, kBGrassFloorW5};
        uint tot = 0u;
        for (int wi = 0; wi < 6; ++wi) tot += wt[wi];
        uint w = hashVoxel(v) % max(tot, 1u);
        uint pick = 0u;
        for (int wj = 0; wj < 6; ++wj)
        {
            if (w < wt[wj]) { pick = uint(wj); break; }
            w -= wt[wj];
        }
        return base + pick;
    }
    return base + hashVoxel(v) % scatter;
}

float3 faceNormal(uint dir)
{
    switch (dir)
    {
    case 0: return float3(0.0f, 1.0f, 0.0f);  // +Y
    case 1: return float3(0.0f, -1.0f, 0.0f); // -Y
    case 2: return float3(1.0f, 0.0f, 0.0f);  // +X
    case 3: return float3(-1.0f, 0.0f, 0.0f); // -X
    case 4: return float3(0.0f, 0.0f, 1.0f);  // +Z
    default: return float3(0.0f, 0.0f, -1.0f);
    }
}

// ---------------------------------------------------------------------------
// Push a ray start off the surface along the geometric normal, on the side it
// is leaving by.
//
// THE OFFSET IS MEASURED IN FLOAT PRECISION, NOT IN METRES, and getting that
// wrong is how a wood ends up with black grass.
//
// A constant epsilon is wrong here: the world runs to kilometres and a float
// coordinate loses precision as it grows, so an offset that clears the surface
// at the origin sits inside it a mile out. The previous form scaled with the
// point's magnitude -- correct in shape -- but at 1e-4 per metre, which is
// enormous. At a kilometre from the origin it pushed the ray start a WHOLE
// VOXEL off the surface, and at three kilometres, three voxels.
//
// In open ground nobody would notice. In grass, a blade is one voxel wide and
// its neighbours are four away, so every shadow ray was starting inside or
// behind the next blade along -- occlusion that is not there, reported as
// shadow. The floor went black, and it went blacker the further you walked from
// the origin, which is why it only appeared once the spawn stopped being fixed.
//
// What actually has to be cleared is a few units in the last place. An ULP at
// distance d is about d * 2^-23, so 17 of them is d * 2e-6: six millimetres at
// three kilometres rather than thirty centimetres, and the same 17 ULP of
// margin everywhere. The floor keeps it safe close to the origin, where the
// relative term underflows.
// ---------------------------------------------------------------------------
float3 offsetRay(float3 p, float3 ng, float3 dir)
{
    const float scale = max(3e-5f, 2e-6f * maxComp(abs(p)));
    return p + faceforward3(ng, dir) * scale;
}

// ---------------------------------------------------------------------------
// Projecting a world point back into a camera, in pixels.
//
// The exact inverse of the ray construction in main(), and it lives beside it
// so the two cannot drift: if the camera basis ever changes shape, both ends
// fail to compile together rather than one end quietly producing motion vectors
// for a camera the renderer no longer has.
//
// Returns false behind the camera, where the perspective divide flips sign and
// the answer would be a plausible-looking pixel in the wrong half of the frame.
// ---------------------------------------------------------------------------
bool projectToPixel(V6Camera c, float3 p, uint2 dim, out float2 outPix)
{
    outPix = float2(0.0f, 0.0f);
    const float3 d = p - c.pos;
    const float zc = dot(d, c.w);
    if (zc <= 1e-4f)
        return false;
    const float sx = dot(d, c.u) / (zc * c.halfW);
    const float sy = dot(d, c.v) / (zc * c.halfH);
    outPix = float2((sx + 1.0f) * 0.5f * float(dim.x), (1.0f - sy) * 0.5f * float(dim.y));
    return true;
}

// Depth as a rasteriser would have left it: the standard DirectX perspective
// mapping of view-space z into [0,1]. DLSS is told it is hardware depth, so it
// has to be that shape and not linear metres -- and because the projection is
// written out here rather than inherited from a matrix nobody owns, it is
// guaranteed to be the same projection the motion vectors were made with.
//
// NOT REVERSE-Z, AND THAT WAS MEASURED (2026-09-24). A distant creature's edge
// is ~3e-5 of depth from the ground behind it here, which looked like the cause
// of "the ghosting is worse at a distance" -- but a rabbit followed at 20 m
// ghosted identically with reverse-Z and DLSS told DepthInverted.
float ndcDepth(float viewZ, float n, float f)
{
    if (viewZ <= n)
        return 0.0f;
    return saturate((f / (f - n)) * (1.0f - n / viewZ));
}

// ---------------------------------------------------------------------------
// What a hit turned out to be. The equivalent of v2's PathVertex, except that
// it is a local variable in the caller rather than something reached through
// two payload registers holding a pointer.
// ---------------------------------------------------------------------------
struct Hit
{
    bool hit;
    float t;
    float3 p;
    float3 ng; // geometric, for offsetting the next ray
    float3 ns; // shading, for the BSDF frame
    // The tool in the player's hand, which the motion vector has to know about
    // and nothing else does. See the write in the guide block.
    bool held;
    // ...and whether this surface is an animal that has just been struck, which
    // only the emission at the bottom of the path loop reads. See
    // V6Instance::hurt.
    float hurt;
    // ...and its instance's fade (V6Instance::fade -- 0 solid): only the primary ray's see-through block reads it
    float fade;
    // ...and how far this surface's instance travelled since the last frame,
    // which the motion vector is the only reader of as well. Zero for all of
    // the wood; a butterfly is the only thing in this scene that moves through
    // it. See KIND_FLYER in Shared.slang.
    float3 moved;
    // Which material this face actually wears, after groundShade. Zero when
    // the ray hit nothing.
    uint mtl;
    // TRUE WHEN mtl IS ONE OF A MODEL'S OWN COLOURS (its V6Instance::matBase
    // table's entry differs from the place's at that slot). The emitter tests --
    // glowMtl, emitters[], bulbMtl -- name ids in the PLACE table (the sparks,
    // the fireflies, a level's bulb), and a model's own colour that only happens
    // to share the number is not a lamp: the cottage's foundation lit up yellow
    // and red, the sparks' two colours (user 2026-10-04: "theres still emitted
    // voxels on the blue cottage"). A model's own table is a COPY of the place's,
    // so a slot it did not overwrite still means what the place's does.
    bool privateColour;
    // ...AND NOTHING BUT THE FLYER BAND GLOWS AS A SPARK OR A FIREFLY. Keying on
    // the colour alone failed both ways the same evening: "any own table" put out
    // the SPARK ("it looks more orange now"), and "a differing entry" lit pale
    // yellow FLOWERS whose petals share the spark's entry ("now you have flowers
    // that are emmisive"). Sparks, embers and fireflies are flyers; scenery --
    // terrain, trees, flowers, rocks, structures, water -- never is.
    bool noEmit;
    // ...A SLOPE'S STAIR LIFT (groundHit): where a light ray from this ground hit starts, off the point -- zero but on a
    // slope's 10 cm stair, where the steps would shade each other (offsetRayHit)
    float3 stepLift;
    // ...GRASS SEEN WITHOUT ITS BLADES (groundHit): 1 when the camera's walk took a meadow column on a COARSE block -- past
    // ~160 m the walk reads the mips, which hold no blades -- so the sun is cut by what the blades would shade (sampleSunSplit)
    float grassShade;
    // -----------------------------------------------------------------------
    // THE STILL SURFACE THIS WATER HIT BELONGS TO, in world y. Only meaningful
    // when the hit IS water.
    //
    // WHY IT CANNOT BE gParams.waterY, WHICH IS WHAT IT USED TO BE. That
    // uniform is one scalar for the whole frame -- `terrain.waterAt(pos.x)`,
    // the waterline of the band the CAMERA is standing in. The world's bands
    // are 800 m wide and their lines are 33.0 m (pine) and 5.5 m (birch), so a
    // pond twenty-seven metres away in y is routinely being measured against
    // the wrong surface.
    //
    // It drew as a REGULAR LATTICE OF NEAR-BLACK BLOBS across a pond, which is
    // the artifact in the user's debug video, and the tiling is the swell's own
    // 5.2 m wavelength showing through: the crest-exit push below fires only
    // where the marched crest comes out ABOVE this number, so the wave field
    // decides which patches of water get pushed and which do not. Bisected by
    // deploying a shader that marches but does not move the hit -- 6.05% of the
    // frame against the bug, 1.5% against the swell turned off entirely.
    //
    // The quad's own y is right here and free: marchWaterVoxels already takes
    // it as `baseTop`.
    // -----------------------------------------------------------------------
    float waterTop;
    // HOW MUCH WHITE CHURN IS ON THIS BIT OF WATER. 0 everywhere that is not
    // shore, and never 1 even where it is -- see foamMix.
    //
    // On the Hit rather than folded into the albedo because foam is not a
    // colour the water IS, it is something floating ON it: the path loop has
    // to take its share of the light BEFORE the surface splits into reflection
    // and refraction. Folded into albedo it would be foam seen THROUGH the
    // water. See the foam block in the dielectric branch.
    float foam;
    // WHAT WAS HIT AND WHICH VOXEL OF IT, for the snow that lies (snowLies in Trace.cs.slang, user 2026-10-19): the
    // instance's KIND_* (KIND_TERRAIN for the marched ground), whether it is a grass BLADE (a ground strand's voxel,
    // or a swaying grass instance -- treeFlags bit 8), and a point inside the hit voxel in the MODEL's own frame
    // (the world's for the ground) -- so a swaying crown's snow stays on its own voxels instead of crawling
    uint kind;
    bool blade;
    float3 voxP;
    // ...and the middle of that voxel's TOP, in the world (through the instance's own placement, sway and all): the
    // snow asks straight up from here whether anything stands on the voxel and whether the sky is over it
    float3 voxTop;
    // ...and how much of the snow reaches it, 0..1 -- the ground's floor (the forest's litter and moss lie under
    // crowns: a quarter, like the piles -- snowPileRows), 1 for everything else
    float shelter;
    Surface mat;
};

// A RAY'S START OFF A HIT -- offsetRay, but for FAR GROUND lifted off its stair (user 2026-11-19, a far mountainside of
// squares: "in the distance the rock in the mountains looks terrible ... clean this up"): far off the ground is a stair of
// 6-25 m columns, a lit top and a riser each; a riser's sky and bounce rays ran into the step above it and came back dark,
// the sun's shadow of one step fell on the next -- squares. A far ground hit (the only kind whose shading normal is not its
// face's: groundHit leans it to the slope's) starts its next ray lifted along that slope normal by 1% of its distance --
// the steps clear each other, a ridge (hundreds of metres) still shades its valley
float3 offsetRayHit(Hit h, float3 dir)
{
    // (OFF -- tried 2026-11-19 and measured: the far squares are the stair's own GEOMETRY seen from the camera, not its
    //  light; this changed nothing visible. kFarLift true brings it back)
    const bool kFarLift = false;
    if (kFarLift && h.t > 150.0f && dot(h.ns, h.ng) < 0.9995f && all(abs(h.ng) > 0.999f || abs(h.ng) < 0.001f))
        return h.p + h.ns * (h.t * 0.01f) + h.ng * 0.05f;
    if (any(h.stepLift != 0.0f)) return offsetRay(h.p + h.stepLift, h.ng, dir);   // (a slope's stair -- groundHit)
    return offsetRay(h.p, h.ng, dir);
}

#ifdef V2_NRCSDK
// ---------------------------------------------------------------------------
// v2's Hit, described the way NVIDIA's cache wants it.
//
// LIVES HERE AND NOT IN NrcSdk.slang, because `Hit` and MAT_DIELECTRIC are the
// tracer's own types and that header is also included by NrcSdkResolve, which
// has no path tracer in it. Putting this there compiled fine from the tracer
// and then failed to link the resolve pass with "undefined identifier 'Hit'",
// out of a file that never mentions one.
//
// THE SPECULAR TERM IS A SCALAR HERE AND A COLOUR THERE. v2's materials carry
// one specular number -- this wood is dielectric bark, needles, stone and
// water, none of which is a coloured metal -- so the F0 handed over is that
// number greyed out. Inventing a tinted F0 would describe a material the engine
// does not have.
//
// isDeltaLobe IS THE WATER, and it matters more than it looks. A delta surface
// has no radiance to cache: the cache stores what leaves a point in all
// directions and a mirror leaves in exactly one. Marking it lets the library
// skip the vertex rather than fit noise to it.
// ---------------------------------------------------------------------------
NrcSurfaceAttributes nrcSdkSurface(Hit h, float3 rayDir)
{
    NrcSurfaceAttributes sa;
    sa.encodedPosition = NrcEncodePosition(h.p, gNrcConstants);
    sa.roughness = h.mat.roughness;
    sa.specularF0 = float3(h.mat.specular, h.mat.specular, h.mat.specular);
    sa.diffuseReflectance = h.mat.albedo;
    sa.shadingNormal = h.ns;
    // TOWARDS the viewer, which is the opposite of the ray. Handing over the
    // ray direction instead is a sign error the cache cannot detect: it simply
    // learns the wood lit from behind.
    sa.viewVector = -rayDir;
    sa.isDeltaLobe = (h.mat.type == MAT_DIELECTRIC);
    return sa;
}
#endif
