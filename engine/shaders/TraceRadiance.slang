// THE SELF-TEST'S SWITCHES (voxelbit.exe --diagnose, 2026-11-26 -- the AMD friend's camera-pass hang): V2_DIAG_OFF, from
// the env var of that name (render/tracer.cpp), a mask of parts of the trace taken away -- 1 the ground, 2 the water,
// 4 the objects (trees, rocks, houses, life, tools), 8 the shadow rays, 16 the lamps. 0, the game, unless a test sets it.
#ifndef V2_DIAG_OFF
#define V2_DIAG_OFF 0
#endif
// ---------------------------------------------------------------------------
// TraceRadiance.slang -- part of Trace.cs.slang: the two ray queries every bounce is made of: traceRadiance and traceOccluded.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// (foamBedDepth and foamShoreReach -- eleven inline ray queries for the flat
// foam past the foam map -- were removed 2026-10-06 in the FPS pass: compiled
// into the camera pass they cost 0.19 ms a frame at 3820x1990 whether or not
// any foam was in view. Past the map the foam is the shore band's again, as
// it was in v1.6.)

// V2_OCEAN: the voxel ocean's columns (water v3-v5) are compiled in only while
// kWFOcean is on -- Tracer::renderSample sets it. Off, the grid walk and the
// wet sand are not in the program at all (0.13 ms at 3820x1990).
#ifndef V2_OCEAN
#define V2_OCEAN 1
#endif

// `mask` is which of the two worlds this ray can see -- see MASK_WORLD and
// MASK_HELD in Shared.slang. Everything but the primary ray passes both.
// waterGrid: walk water v5's voxel columns (the camera's rays only -- see the bounce loop)
// IS THIS RAY THE EYE'S, CARRIED ON THROUGH A SURFACE (Trace.cs sets it from specularBounce before each bounce's trace,
// 2026-10-14 "the underwater is still very laggy"): a ray refracted into a lake sees the bed SHARP (the camera's cone,
// 60 m); a DIFFUSE bounce from under water carries only soft light, and walking it at the camera's cone through every
// metre of a deep lake was most of the trace 25 m down -- it takes the bounce's cone and 20 m
static bool gSharpUnderwater = true;
// THE VIEW'S OWN RAY INTO A LAKE (Trace.cs: the camera's water hit, refracted -- the segment that takes the tint floor,
// x12 its absorption and more): by kViewWaterM even the clearest water's blue is under 0.2% of what went in, and a miss
// is drawn as that same water saturated -- so the walk to the bed, and the structure's query, stop there. The deep lake
// was ~5 ms of the trace at the shore (2026-10-14 optimisation pass), nearly all of it this walk to a bed nobody sees.
// ...REMOVED (user 2026-10-14, a screenshot: "now you put a weird artifact in the middle of the lakes ... it should be
// darker in the middle of lakes"): a bed nearer than the cap was seen -- dark, through the water -- and one past it was
// drawn as the water's own colour, LIGHTER, so every lake wore a pale band along the depth contour where the cap fell and
// a pale middle inside it. It measured no gain either. The view's ray into a lake looks 60 m again, as before it.
static bool gViewWaterRay = false;
// (150 m since 2026-12-01 -- user, from over Ross Lake with the lakes made twice as deep: "there is still a pattern in the
//  middle of the lake that is noticable": its middle 45-53 m deep, a view ray in from above crossed ~90 m of water and the
//  60 m cap ended it short of the bed -- the pale band again, round the deepest strip. 150 m is where the clearest water's
//  blue is under 1%: past it nothing is seen anyway, so the bed fades into the water instead of being cut off)
static const float kUnderwaterViewM = 150.0f;   // (see traceRadiance; Trace.cs thickens the view to fade by it)
// -- A TREE'S SNOW, ONE VOXEL AT A TIME (user 2026-10-19: "it needs to be one snow voxel at a time accumulatively") ----
// The tree band's dressed copies (TreeStream::addSnowStages) carry their snow as voxels of mat::SNOW_0..2 -- the row
// over the surface it lies on, 0 lowest -- and nothing else in a model can be those ids. A voxel of it is there only
// once the cover (gParams.snowOffset.w, the ground's own -- snowPileRows) passes ITS moment (treeSnowMoment): its column's
// (the model's own x, z) arrival in the first 70% of the fall, its rows after that in order, so a
// row never stands on a gap. Continuous in the cover: the snow comes in a voxel at a time, and goes the same way.
// (the mesher's own arithmetic -- treeSnowMoment in voxelworld.h; keep the two the same)
uint treeSnowMoment(int x, int z, uint row)
{
    uint h = uint(x) * 73856093u ^ uint(z) * 19349663u;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h = (h ^ (h >> 15)) * 0x846CA68Bu;
    h ^= h >> 16;
    const uint arrive = ((h & 0xFFFFu) * 7u) / 10u;
    return 3u * arrive + row * (65536u - arrive);
}
// A TREE PAST THE MODELS' FADE (treeEdgeIn, TraceGround -- user 2026-10-30: "the outter most tree ring is still loading in
// instantly"): how far the ray jumps on past it, 0 when it stands. By the instance's own corner, hashed in WORLD metres,
// so a tree keeps its answer when its region fills again. A jump, not the next face: a ray through the fade band at 4 km
// crossed a hidden tree a face at a time and ran out of steps; 6 m there is under a pixel
float treeFarSkipM(uint instId, float3x4 o2w)
{
    const V6Instance inst = gInstances[instId];
    if (inst.kind != KIND_TREE || (inst.treeFlags & 8u) != 0u) return 0.0f;
    const float2 at = float2(o2w[0][3], o2w[2][3]);
    // THE SHORT-RANGE PLANTS FADE AT THEIR OWN EDGE (user 2026-11-22: "shadows will appear instantly or dissapear
    // instantly"): the flowers' layer, the mushrooms', the shrubs' and the boulders' come and go a whole 256 m region at
    // a time, and only the trees had a fade -- at THEIR radius, kilometres out -- so a square of bushes stood up at once
    // 140-400 m off, each with its shadow (four times its length now). Each layer's stand whole inside gPlantFade's first
    // distance and thin out to its second by a hash of the plant's own place: past it nothing of the layer is drawn or
    // shades, so a region filling or let go is never seen. The class is the slot's (World::setPlantFadeRange)
    {
        const uint cls = ((inst.treeFlags >> 6) & 3u) | ((inst.treeFlags & 4u) != 0u ? 4u : 0u);
        if (cls != 0u)
        {
            float2 fr = cls == 1u ? gPlantFade0.xy : cls == 2u ? gPlantFade0.zw : cls == 3u ? gPlantFade1.xy : gPlantFade1.zw;
            if (fr.y <= 0.0f) return 0.0f;
            // A BOULDER GOES BY ITS OWN SIZE (user 2026-11-28: "at a distance the LODs are noticable... refine them a bit"):
            // bits 8..11 its largest side in half metres (World::writeTreeSlotOn). A stone under ~1.5 pixels is a dark speck,
            // not a stone -- a 1 m one by ~600 m -- so each fades out by 600 m a metre of it (from 60% of that), the big ones
            // keeping the layer's whole reach
            const uint halfM = (inst.treeFlags >> 8) & 15u;
            if (cls == 4u && halfM != 0u)
            {
                const float e = 0.5f * float(halfM) * 600.0f;
                fr = float2(min(fr.x, 0.6f * e), min(fr.y, e));
            }
            const float d = length(at - gStrandFade.xy);
            if (d <= fr.x) return 0.0f;
            const float fp = saturate((fr.y - d) / max(1.0f, fr.y - fr.x));
            const float jump = cls == 4u ? 2.5f : cls == 3u ? 1.5f : 0.75f;   // (past it: a boulder is metres through)
            return hash01(int2(floor((at + gClip10.xy) / 0.25f)), 0x51Du) >= fp ? jump : 0.0f;
        }
    }
    const float f = treeEdgeIn(length(at - gClip4.yz));
    return f < 1.0f && hash01(int2(floor((at + gClip10.xy) / 0.5f)), 0x7EEu) >= f ? 6.0f : 0.0f;
}
bool treeSnowHidden(uint instId, uint prim, float3 objO, float3 objD, float t, float3x4 o2w)
{
    const float cover = gParams.snowOffset.w;
    if (cover >= 1.0f) return false;
    const V6Instance inst = gInstances[instId];
    // ...AND [B]'S COTTAGES, a flyer prop with treeFlags bit 4 (user 2026-10-21: "let snow land and accumulate on the
    // blue cottage just like everything else" -- World::setFlyerInstance, ForestApp::loadBuildHouse)
    if (inst.kind != KIND_TREE && !(inst.kind == KIND_FLYER && (inst.treeFlags & 16u) != 0u)) return false;
    const uint packed = loadPackedTri(inst.triOffset, prim);
    const uint m = triMaterial(packed);
    if (m < kSnow0 || m > kSnow0 + 2u) return false;
    // the voxel the face belongs to: half a voxel in from it, against its own outward normal (a face met from inside
    // -- the ray already past a hidden voxel's front -- is still that voxel's)
    const float3 pObj = objO + objD * t - faceNormal(triDir(packed)) * (0.5f * kVoxelM);
    const int3 cell = int3(floor(pObj / kVoxelM));
    return cover * 196608.0f <= float(treeSnowMoment(cell.x, cell.z, m - kSnow0));
}

// A TIE BETWEEN THE GROUND AND A MODEL GOES TO THE MODEL (user 2026-10-21, the rocks: "the shimmering is better but its
// still happening. also it looks like these voxels between the rock and terrain are unaligned"): a boulder now stands
// on the ground's own 10 cm grid (TreeStream::fill), so where the bare-earth lump inside it reaches its surface the
// column's face and the boulder's are the SAME plane -- and two different walks (the columns' DDA, the triangles) put
// it a hair apart either way, pixel by pixel. A model hit up to kGroundTieM behind the ground wins, every time.
static const float kGroundTieM = 0.002f;
// -- THE VR HEADSET'S SMOOTH TRIANGLES (vr.bat, src/ui/vrheadset.h; user 2026-11-05: "design a headset and put it
//    inside the voxelbit lighting engine? this isnt made of voxels though") -------------------------------------------
// Every other triangle in the engine is a voxel face and its normal is one of six axes (faceNormal). The headset is a
// smooth mesh, so a triangle of it carries its own normals, in the tri pool right after its packed word: the mesher
// writes each real triangle followed by SEVEN zero-area ones (all three corners the same point -- never hit), and the
// words those seven own hold three vertex normals (octahedral, 16 bits a component) and the face normal (8 bits a
// component). Marked by strand code kSmoothStrand on a flyer: a strand is only ever read for the grass families, so
// no other reader changes -- and the packed word's own face direction is the face normal's main axis, which is what
// every pass that does not know about this (the probes, the shadow tests) shades with.
static const uint kSmoothStrand = 31u;
float3 octDecode(float2 e)
{
    float3 n = float3(e.x, e.y, 1.0f - abs(e.x) - abs(e.y));
    if (n.z < 0.0f)
    {
        const float ox = (1.0f - abs(n.y)) * (n.x >= 0.0f ? 1.0f : -1.0f);
        const float oy = (1.0f - abs(n.x)) * (n.y >= 0.0f ? 1.0f : -1.0f);
        n.x = ox;
        n.y = oy;
    }
    return normalize(n);
}
float snorm16(uint w) { return clamp(float(int(w << 16) >> 16) / 32767.0f, -1.0f, 1.0f); }
float snorm8(uint w) { return clamp(float(int(w << 24) >> 24) / 127.0f, -1.0f, 1.0f); }
void smoothTriNormals(uint triOffset, uint prim, float2 bc, out float3 nFace, out float3 nShade)
{
    const float3 n0 = octDecode(float2(snorm16(loadPackedTri(triOffset, prim + 1u)), snorm16(loadPackedTri(triOffset, prim + 2u))));
    const float3 n1 = octDecode(float2(snorm16(loadPackedTri(triOffset, prim + 3u)), snorm16(loadPackedTri(triOffset, prim + 4u))));
    const float3 n2 = octDecode(float2(snorm16(loadPackedTri(triOffset, prim + 5u)), snorm16(loadPackedTri(triOffset, prim + 6u))));
    const uint f = loadPackedTri(triOffset, prim + 7u);
    nFace = octDecode(float2(snorm8(f & 0xFFu), snorm8(f >> 8)));
    nShade = normalize(n0 * (1.0f - bc.x - bc.y) + n1 * bc.x + n2 * bc.y);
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
// A TREE CHANGED SINCE gSceneFar WAS BUILT (World::kTreeFarStale in its info): what gSceneFar holds of it is passed
// through -- the tree as it is now stands in gScene, as a copy. How far a ray jumps on past the old one (a crown's
// width: face by face it would run out of steps); 0 when the instance is as built. gSceneFar's queries only.
float treeFarStaleM(uint instId) { return (gInstances[instId].treeFlags & 32u) != 0u ? 8.0f : 0.0f; }
// WHAT A STRUCTURE'S QUERY FOUND, as plain values: the world is in two structures (gScene, gSceneFar -- Trace.cs.slang)
// and the nearer one's hit is the ray's, so everything past the queries reads this and not a query.
struct SceneHit
{
    bool hit;
    float t;
    uint inst;
    uint prim;
    float2 bary;
    float3x4 o2w;
    float3x4 w2o;
};
#define SCENE_HIT_FROM(sh, qq) \
    sh.hit = qq.CommittedStatus() == COMMITTED_TRIANGLE_HIT; \
    if (sh.hit) \
    { \
        sh.t = qq.CommittedRayT(); \
        sh.inst = qq.CommittedInstanceID(); \
        sh.prim = qq.CommittedPrimitiveIndex(); \
        sh.bary = qq.CommittedTriangleBarycentrics(); \
        sh.o2w = qq.CommittedObjectToWorld3x4(); \
        sh.w2o = qq.CommittedWorldToObject3x4(); \
    }
// THE GROUND HIT, PICKED BUT NOT YET SHADED (2026-11-17, the compile time -- see groundLodResolve): the trace below used
// to end `return groundHit(...)` at two places and `return groundLodHit(...)` at three, each an inlined copy of the
// ground's whole shading (the smooth water's waves, surf, wake and foam in it). Now each of the five says WHICH hit it
// found and returns; traceRadiance shades it with the one groundHit. Nothing runs between the pick and the shading, so
// the hit, its `h` and every global the shading reads are what they were.
struct GroundPick
{
    int kind;      // 0: not the ground. 1: the columns (groundHit). 2: a tile of the ground mesh (groundLodHit)
    float t;
    float3 n;      // kind 1: the walk's normal, column and level
    int2 c;
    int lvl;
    uint slot;     // kind 2: the mesh's triangle
    uint prim;
};
GroundPick groundPickNone()
{
    GroundPick g;
    g.kind = 0;
    g.t = 0.0f;
    g.n = float3(0.0f, 1.0f, 0.0f);
    g.c = int2(0, 0);
    g.lvl = 0;
    g.slot = 0u;
    g.prim = 0u;
    return g;
}
GroundPick groundPickColumns(float t, float3 n, int2 c, int lvl)
{
    GroundPick g = groundPickNone();
    g.kind = 1;
    g.t = t;
    g.n = n;
    g.c = c;
    g.lvl = lvl;
    return g;
}
GroundPick groundPickMesh(float t, uint slot, uint prim)
{
    GroundPick g = groundPickNone();
    g.kind = 2;
    g.t = t;
    g.slot = slot;
    g.prim = prim;
    return g;
}

// (set round the water's reflection trace -- Trace.cs.slang: it asks as the camera does, but is not the camera)
static bool gReflectTrace = false;

Hit traceRadianceCore(float3 o, float3 d, uint mask, bool waterGrid, out GroundPick gp)
{
    gp = groundPickNone();
    Hit h;
    h.hit = false;
    h.t = 0.0f;
    h.p = float3(0.0f);
    h.ng = float3(0.0f, 1.0f, 0.0f);
    h.ns = float3(0.0f, 1.0f, 0.0f);
    h.held = false;
    h.kind = KIND_TERRAIN;
    h.blade = false;
    h.voxP = float3(0.0f);
    h.voxTop = float3(0.0f);
    h.shelter = 1.0f;
    h.mtl = 0u;
    h.privateColour = false;
    h.noEmit = true;
    h.stepLift = float3(0.0f);
    h.grassShade = 0.0f;
    h.foam = 0.0f;
    h.waterTop = 0.0f;
    h.mat.type = MAT_OPAQUE;
    h.mat.albedo = float3(0.0f);
    h.mat.roughness = 1.0f;
    h.mat.specular = 0.0f;
    h.mat.translucency = 0.0f;
    h.mat.alpha = 1.0f;   // a miss is opaque; nothing may see through nothing
    h.mat.ior = 1.0f;

    // A BOUNCE FROM A CAVE'S AIR LEAVES THE GROUND'S MESH OUT (user 2026-10-26: "theres still a dark cut off at the cave
    // entrace"): the mesh (groundmesh.h) knows the dug mouth but not the hollow -- where the dug columns meet the hill's
    // own a wall of it stood across the passage, and no light from the mouth came past it: a straight dark line in.
    // The columns answer for it instead (they know the hollow, and walk none inside the cave -- traceGroundWalk).
    const bool caveAir = mask != MASK_WORLD && groundMeshOn() && inCaveHollow(o);
    if (caveAir) mask &= ~MASK_GROUND;
    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 1e-5f;
    ray.TMax = INF;
    // UNDER WATER THE VIEW ENDS (user 2026-10-14: "the deeper the player goes the laggier it is"): the camera's ray from
    // under a lake walked the clipmap out to 52 km through water -- a long way past where anything can be seen (the
    // clearest water's blue is under 1% at 150 m), and further the deeper the bed. It stops at kUnderwaterViewM; a miss
    // there is drawn as the water itself, as every other miss under water is.
    {
        float wTopCam;
        if (mask == MASK_WORLD && groundOn() && (eyeRayFrom(o) ? gEyeUnder : groundUnderWater(o, wTopCam))) ray.TMax = kUnderwaterViewM;
    }

    // FORCE_OPAQUE IS A PROMISE, NOT A CHANGE. Every geometry in this scene is
    // already built with RtGeometryFlags::Opaque, so no any-hit shader can ever
    // run and not one ray behaves differently -- but the flag has to be on the
    // QUERY for the compiler to know that. Given it, the whole any-hit path
    // disappears: Proceed() is known to complete in one go, the state machine
    // it would otherwise have to keep for a re-entrant traversal is gone, and
    // the registers that state machine occupied go back to the shader.
    // THE CAMERA WALKS THE GROUND FIRST (2026-10-14 optimisation pass, "lossless fps"): the structure's query ran to
    // infinity -- through the hill the ray had already met, out to every tree behind it -- and only then did the walk
    // find the ground a few metres off. Walked first, the ground's distance bounds the query: the same nearest hit,
    // most of a pixel's traversal never done. (A ray the structure meets nearer still wins; a walk that meets
    // nothing leaves the query unbounded, as before.) The camera's own world trace only -- every other ray keeps
    // the old order, it asks the ground mesh and the lids. kCamGroundFirst false: the old order.
    // MEASURED AND OFF (interleaved A/B, 2 rounds): the wood 4.0 -> 4.4 ms of trace -- most of its rays meet a tree before
    // the ground, and walking on to the ground behind it cost more than the bounded query saved; the shore was flat.
    static const bool kCamGroundFirst = false;
    bool walkedFirst = false, groundFirst = false;
    float gfT = 0.0f;
    float3 gfN = float3(0.0f, 1.0f, 0.0f);
    int2 gfC = int2(0, 0);
    int gfL = 0;
    if (kCamGroundFirst && mask == MASK_WORLD && groundOn() && !(gClip1.w > 1.5f) && !(groundMeshOn() && gClip5.z > 0.0f))
    {
        walkedFirst = true;
        gWalkCamRay = true;
        groundFirst = traceGround(o, d, ray.TMin, ray.TMax, groundConeCamera(), /*sheets=*/true, gfT, gfN, gfC, gfL,
                                  gClip5.x * groundConeCamera());
        if (groundFirst) ray.TMax = gfT + kGroundTieM;   // (a model's face on the ground's own plane is the model's)
    }
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    // (the camera's MASK_WORLD takes in the showcase's backdrop too -- MASK_BACKDROP; `mask` itself is left as it is,
    //  since everything below asks `mask == MASK_WORLD` to mean "the camera's ray")
    // (...and MASK_CAMONLY -- the smoke trail -- for the camera's own ray alone: not the water's reflection ray, which
    //  also asks with MASK_WORLD (gReflectTrace), nor any bounce)
    const uint instMask = mask == MASK_WORLD ? (MASK_WORLD | MASK_BACKDROP | (gReflectTrace ? 0u : MASK_CAMONLY)) : (mask & ~MASK_CAMONLY);
    // (the self-test's objects-off run, V2_DIAG_OFF bit 4 -- see TraceGround.slang: the query asks an empty span, so
    //  no tree, rock, house, animal or held tool is ever met; the far trees below are skipped with it)
    RayDesc instRay = ray;
#if (V2_DIAG_OFF & 4)
    instRay.TMax = instRay.TMin;
#endif
    q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, instMask, instRay);
    q.Proceed(); // opaque by construction: nothing to run, one call is enough
    // A TREE'S SNOW THAT HAS NOT COME YET (treeSnowHidden): the ray goes on past it, to the bough under it (the mesher
    // keeps that face -- meshAsset) or whatever is beyond. The same query again from just past it, a few times at most.
    // (24: a ray across a deep hidden drift crosses a face at each voxel -- 8 ran out and stopped on one, seen from inside)
    for (int sk = 0; sk < 24 && q.CommittedStatus() == COMMITTED_TRIANGLE_HIT; ++sk)
    {
        const float farSkip = treeFarSkipM(q.CommittedInstanceID(), q.CommittedObjectToWorld3x4());
        if (farSkip == 0.0f &&
            !treeSnowHidden(q.CommittedInstanceID(), q.CommittedPrimitiveIndex(), q.CommittedObjectRayOrigin(),
                            q.CommittedObjectRayDirection(), q.CommittedRayT(), q.CommittedObjectToWorld3x4()))
            break;
        RayDesc past = ray;
        past.TMin = q.CommittedRayT() + max(1e-4f, farSkip);
        if (past.TMin >= past.TMax) break;
        q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, instMask, past);
        q.Proceed();
    }
    // ...AND THE FAR TREES (gSceneFar): a second query AFTER the first, the first untouched (see the driver note
    // below), no further than what the first found and not inside the hole (farSpans); the same skips for a tree past
    // the fade and for snow not yet come
    SceneHit sh;
    sh.hit = false;
    sh.t = INF;
    sh.inst = 0u;
    sh.prim = 0u;
    sh.bary = float2(0.0f, 0.0f);
    sh.o2w = float3x4(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f);
    sh.w2o = sh.o2w;
    SCENE_HIT_FROM(sh, q)
    if ((instMask & MASK_WORLD) != 0u && (V2_DIAG_OFF & 4) == 0)
    {
        float2 fs0, fs1;
        const int fsN = farSpans(gClip33, o, d, ray.TMin, sh.hit ? sh.t : ray.TMax, fs0, fs1);
        RayQuery<RAY_FLAG_FORCE_OPAQUE> qf;
        bool farFound = false;
        for (int si = 0; si < fsN && !farFound; ++si)
        {
            RayDesc fr = ray;
            fr.TMin = si == 0 ? fs0.x : fs1.x;
            fr.TMax = si == 0 ? fs0.y : fs1.y;
            // (8, not 24: a far ray never hops through more -- the 11-13 crash, a frame of millions of stale trees)
            for (int sk = 0; sk < 8 && fr.TMin < fr.TMax; ++sk)
            {
                qf.TraceRayInline(gSceneFar, RAY_FLAG_FORCE_OPAQUE, instMask, fr);
                qf.Proceed();
                if (qf.CommittedStatus() != COMMITTED_TRIANGLE_HIT) break;
                const float farSkip = max(treeFarSkipM(qf.CommittedInstanceID(), qf.CommittedObjectToWorld3x4()),
                                          treeFarStaleM(qf.CommittedInstanceID()));
                if (farSkip == 0.0f &&
                    !treeSnowHidden(qf.CommittedInstanceID(), qf.CommittedPrimitiveIndex(), qf.CommittedObjectRayOrigin(),
                                    qf.CommittedObjectRayDirection(), qf.CommittedRayT(), qf.CommittedObjectToWorld3x4()))
                {
                    SCENE_HIT_FROM(sh, qf)
                    farFound = true;
                    break;
                }
                fr.TMin = qf.CommittedRayT() + max(1e-4f, farSkip);
            }
        }
    }
    if (walkedFirst && groundFirst && !sh.hit)
    {
        gp = groundPickColumns(gfT, gfN, gfC, gfL);
        return h;
    }

    // -- THE GROUND (TraceGround.slang): its columns against whatever the
    // structure found, the nearer one wins. Only for rays that see the world
    // -- the camera's held-tool trace (MASK_HELD) must not find it.
    // (gClip1.w 2: a MEASURING switch, V2_GROUND_DEBUG=2 -- only the camera's own
    // ray sees the ground; every bounce and shadow ray passes through it)
    // ...EXCEPT UNDER A LAKE: the mesh lies on the water's surface there (groundUnderWater),
    // so a ray refracted into the water would meet the lid and never the bed
    // (NOT ABOVE THE QUERY, AND NOT MASKING THE GROUND OUT OF IT: that exact change crashed the NVIDIA driver on frame 1
    //  of every launch that loaded the cached shader -- 2026-10-13, and again 2026-10-14. See nvidia-dxcache-full-crash.)
    float wTop;
    const bool wetStart = mask != MASK_WORLD && groundMeshOn() && groundUnderWater(o, wTop, /*waves=*/true);
    if (!walkedFirst && groundOn() && (mask & MASK_WORLD) != 0u && !(gClip1.w > 1.5f && mask != MASK_WORLD) &&
        !(groundMeshOn() && mask != MASK_WORLD && !wetStart && !caveAir))   // a bounce traces the ground MESH (groundmesh.h)
    {
        // ...AND FROM UNDER WATER THE MESH IS NOT THE GROUND (user 2026-10-13, a dark straight-edged band in a pond
        // at -1191 -327): the mesh lies on the hydro-flattened DEM -- the water's surface -- so a refracted ray met
        // its lid inside the water and the columns walk below stopped there, short of the bed; the lid was drawn
        // instead. Under water the columns walk on to the bed (60 m) past a mesh hit.
        const bool lidHit = wetStart && sh.hit &&
                            gInstances[sh.inst].kind == KIND_GROUNDLOD;
        float tB = (sh.hit && !lidHit) ? sh.t : INF;
        float tg;
        float3 ng;
        int2 cg;
        int lg;
        // the camera's world trace sees a pixel's worth; every other ray a bounce's
        // (...and a ray from under water is, for a bed seen through the surface, the camera's eye: the bounce's
        // coarse cone and jump walked the bed in steps -- a lattice of light lines where the lid used to stop it)
        const bool wetSharp = wetStart && gSharpUnderwater;
        // ...AND WHAT STANDS UNDER THE LID (user 2026-10-14: "the seaweed isnt showing through still"): the query's
        // nearest hit WAS the lid, so the seaweed, reeds and rocks below it were never reported -- the walk found the bed
        // behind them. The same query object goes again from the lid on, the world's instances only, as far as the walk
        // goes; the lid is kept for a ray that finds nothing there either. (A SECOND trace after the first, the first
        // untouched -- not the reorder that crashed the driver.)
        uint lidTri = 0u, lidPrim = 0u;
        float lidT = INF;
        if (lidHit)
        {
            lidT = sh.t;
            lidTri = gInstances[sh.inst].triOffset;
            lidPrim = sh.prim;
            RayDesc past = ray;
            past.TMin = lidT;
            past.TMax = wetSharp ? 60.0f : 20.0f;
            q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, MASK_WORLD, past);
            q.Proceed();
            SCENE_HIT_FROM(sh, q)
            if (sh.hit) tB = sh.t;
        }
        const float cone = (mask == MASK_WORLD || wetSharp) ? groundConeCamera() : groundConeBounce();
        // A BOUNCE sees the ground coarser with distance and not past kBounceGroundM
        // (2026-10-10, step 2: the bounce rays' walk was most of the trace); the
        // camera's ray is the 10 cm columns all the way out
        const bool camRay = mask == MASK_WORLD;
        // (UNDER A LAKE only 60 m: past that clear water has taken ~97% of the light, the deep
        // water's own in-scatter is the answer, and a walk to Tahoe's 500 m bed was the cost --
        // the perf pass 2026-10-11)
        const float tGround = camRay ? min(tB - kGroundTieM, ray.TMax)   // (the ground must be NEARER than a model to win)
                            : min(tB - kGroundTieM, wetStart ? (wetSharp ? 60.0f : 20.0f) : kBounceGroundM);
        // THE CAMERA'S BANDS TOO (2026-10-10, the Kebler gate: walking at the mountains its
        // walk was most of a 9 ms trace): a level serves a camera ray only while its column
        // is finer than gClip5.x of the pixel's footprint -- past that the next level out,
        // whose column is still under a pixel, answers the same picture in fewer steps
        const float camJump = gClip5.x * groundConeCamera();
        const float camSoft = (camRay && groundMeshOn() && gClip5.z > 0.0f) ? gClip5.z : INF;
        gWalkCamRay = camRay;   // (see gWalkCamRay: the waves are the camera's alone)
        if (traceGround(o, d, camRay ? ray.TMin : max(ray.TMin, gClip2.w), min(tGround, camSoft), cone, /*sheets=*/true, tg, ng, cg, lg, (camRay || wetSharp) ? camJump : kBounceJump))
        {
            gp = groundPickColumns(tg, ng, cg, lg);
            return h;
        }
        // ...BUT NOT FOR A SHARP RAY (user 2026-12-03, water.bat under the lake looking up: "the underwater is artifacting" -- a
        // ceiling of straight-edged rectangles with bright seams): the surface's mirror from below (total internal reflection)
        // goes down at a graze and in the deeper water meets no bed within its 60 m walk -- and the lid was drawn: the ground
        // mesh's flat tiles AT the water's surface, seen in the mirror. Every other miss under water is drawn as the water
        // itself (kUnderwaterViewM; Trace.cs ends a path still in the water that misses), and so is this one now. A diffuse
        // bounce's 20 m walk keeps the lid, as before
        if (lidHit && !sh.hit && wetSharp)
            return h;
        if (lidHit && !sh.hit)
        {
            gp = groundPickMesh(lidT, lidTri, lidPrim);
            return h;
        }
        // PAST THE CAMERA'S COLUMNS, THE MESH (V2_CAM_SOFT_M): one hardware query for the far ground
        if (camSoft < tB)
        {
            RayDesc far = ray;
            far.TMin = camSoft;
            far.TMax = tB;
            RayQuery<RAY_FLAG_FORCE_OPAQUE> qg;
            qg.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, MASK_GROUND, far);
            qg.Proceed();
            if (qg.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
            {
                const V6Instance gi = gInstances[qg.CommittedInstanceID()];
                gp = groundPickMesh(qg.CommittedRayT(), gi.triOffset, qg.CommittedPrimitiveIndex());
                return h;
            }
        }
    }

    // -- WATER v3: THE WATER IS VOXEL COLUMNS (TraceWater.slang) ------------
    //
    // Before the geometry's hit is taken, the stretch of ray in front of it is
    // walked through the water grid: a column met first IS the hit. A lake's
    // flat lid in the structure no longer stands for the water -- a ray that
    // meets it looks past it, as deep as a trough can reach. Only rays that
    // start above the water where they start (a ray inside the water is the
    // medium's business) and come down as low as the highest water there is.
    // ONLY RAYS THAT SEE THE WORLD. The camera traces the held tool on its own
    // (MASK_HELD) and that trace wins the pixel whenever it hits ANYTHING --
    // so water answered there was painted in front of everything, as glass.
#if V2_OCEAN
    if (oceanOn() && waterGrid && (mask & MASK_WORLD) != 0u)
    {
        const bool blasHit = sh.hit;
        float tEnd = blasHit ? sh.t : 2.0e4f;
        if (blasHit)
        {
            const V6Instance wi = gInstances[sh.inst];
            const uint wm = wi.kind == KIND_GROUNDLOD ? 0u : triMaterial(loadPackedTri(wi.triOffset, sh.prim));
            if (wm == kWater || wm == kFoam)
                tEnd += min((2.0f * gParams.oceanInfo.y + 1.0f) / max(abs(d.y), 0.05f), 120.0f);
        }
        // debug 7: lid hits painted by what the grid holds right there
        if (gParams.oceanInfo.w > 6.5f && blasHit && tEnd > sh.t + 1e-3f)
        {
            const float3 pl = o + d * sh.t;
            const float top = gridTopAt(pl.xz);
            float tW;
            float3 nW;
            const bool found = traceWaterGrid(o, d, 1e-4f, tEnd, tW, nW);
            Hit dh = waterColumnHit(o, d, sh.t, float3(0.0f, 1.0f, 0.0f), h, tEnd);
            dh.mat.type = MAT_OPAQUE;
            dh.mat.albedo = top <= kGridNoWater + 1.0f ? float3(0.1f, 0.1f, 0.9f)
                          : !found ? float3(1.0f, 1.0f, 1.0f)
                          : top < pl.y - 0.05f ? float3(0.9f, 0.1f, 0.1f) : float3(0.1f, 0.9f, 0.1f);
            return dh;
        }
        // debug 6: every ray's end painted by whether the shader puts its START inside level 0
        if (gParams.oceanInfo.w > 5.5f && blasHit)
        {
            const float2 s0 = gridSpan(0, o, d);
            Hit dh = waterColumnHit(o, d, tEnd, float3(0.0f, 1.0f, 0.0f), h, tEnd);
            dh.mat.type = MAT_OPAQUE;
            dh.mat.albedo = (s0.x <= 1e-3f && 1e-3f < s0.y) ? float3(0.1f, 0.8f, 0.1f) : float3(0.8f, 0.1f, 0.1f);
            if (gParams.waterGrid[0].w <= 0.0f) dh.mat.albedo = float3(0.1f, 0.1f, 0.8f);
            return dh;
        }
        if ((gParams.oceanInfo.w < 1.5f || gParams.oceanInfo.w > 2.5f) && o.y > gridTopAt(o.xz) && min(o.y, o.y + d.y * tEnd) <= gridMax())   // debug 2: no grid hits
        {
            float tW;
            float3 nW;
            if (traceWaterGrid(o, d, 1e-4f, tEnd, tW, nW))
                return waterColumnHit(o, d, tW, nW, h, tEnd);
        }
    }
#endif

    if (!sh.hit)
        return h;

    const V6Instance inst = gInstances[sh.inst];
    // A TILE OF THE GROUND MESH has no packed triangles -- see groundLodHit
    if (inst.kind == KIND_GROUNDLOD)
    {
        gp = groundPickMesh(sh.t, inst.triOffset, sh.prim);
        return h;
    }
    const uint packed = loadPackedTri(inst.triOffset, sh.prim);

    h.hit = true;
    h.t = sh.t;
    h.p = o + d * h.t;

    // Object to world for a normal. Every transform in this scene is a quarter
    // turn about Y plus a translation, so the 3x3 is orthonormal and IS its own
    // inverse transpose -- no adjugate needed, which is the other thing the
    // quarter-turn-only rule buys besides keeping the voxel silhouette crisp.
    const float3x4 o2w = sh.o2w;
    float3 nObj = faceNormal(triDir(packed));
    // (the VR headset's smooth triangles -- see smoothTriNormals: the face normal for the offsets and the light's
    //  test, the interpolated one for the shading)
    const bool smoothTri = inst.kind == KIND_FLYER && triStrand(packed) == kSmoothStrand;
    float3 nsObj = nObj;
    if (smoothTri)
        smoothTriNormals(inst.triOffset, sh.prim, sh.bary, nObj, nsObj);
    // NO normalize(). Every transform in this scene is a quarter turn about Y
    // plus a translation, so the 3x3 is a signed permutation of the identity --
    // and nObj is a unit axis. The product is therefore another unit axis with
    // exactly one non-zero component of exactly +/-1, and normalising it is a
    // reciprocal square root of exactly 1.0 on every hit in the frame.
    float3 ng = mul((float3x3)o2w, nObj);
    // THE ONE INSTANCE THAT CARRIES A SCALE. Every other transform in this
    // scene is a quarter turn about Y plus a translation, which is why the
    // product above needs no normalise (see the note just made). The held item
    // is a model authored at one voxel per unit and shrunk to the few
    // millimetres a tool voxel actually measures, so its 3x3 is a rotation
    // times that scale and the transformed normal comes out the same factor
    // short of unit. Normalising only here keeps the fast path fast.
    //
    // AND THE FLYERS, for a reason of their own: a butterfly's transform is a
    // free turn about Y -- still orthonormal, so still no adjugate -- times the
    // scale it fades in through, which leaves the normal short by exactly that
    // scale.
    if (inst.kind == KIND_HELD || inst.kind == KIND_FLYER)
        ng = normalize(ng);
    // ...AND A SWAYING PLANT IS SHEARED (2026-10-11, user: "theres also still a dark black shadow
    // on one side of the grass blade when looking at it from a specific angle"): the tree band's
    // lean is a SHEAR in its transform (World::swayTrees -- the grass, the trees, the flowers), so
    // the quarter-turn rule above no longer holds there, and the matrix itself turned the faces
    // wrong: a leaning blade's sides kept pointing straight out and its top tipped downwind, so its
    // light and its shadow rays left the wrong side and the overhang shadowed itself black. A
    // normal goes by the INVERSE TRANSPOSE -- the adjugate, from the columns' cross products.
    if (inst.kind == KIND_TREE)
    {
        const float3 c0 = float3(o2w[0][0], o2w[1][0], o2w[2][0]);
        const float3 c1 = float3(o2w[0][1], o2w[1][1], o2w[2][1]);
        const float3 c2 = float3(o2w[0][2], o2w[1][2], o2w[2][2]);
        ng = normalize(nObj.x * cross(c1, c2) + nObj.y * cross(c2, c0) + nObj.z * cross(c0, c1));
    }
    h.ng = ng;
    h.ns = ng;
    if (smoothTri)
    {
        const float3 ns = normalize(mul((float3x3)o2w, nsObj));
        h.ns = dot(ns, ng) > 0.05f ? ns : ng;   // (never shaded from behind its own face)
    }
    h.held = (inst.kind == KIND_HELD);
    h.kind = inst.kind;
    h.blade = inst.kind == KIND_TREE && (inst.treeFlags & 8u) != 0u;
    // (the hit voxel, in the model's own metres: half a voxel in along the face, through the inverse placement)
    {
        const float3x4 w2o = sh.w2o;
        const float3 pIn = h.p - ng * (0.5f * kVoxelM);
        h.voxP = mul(w2o, float4(pIn, 1.0f));
        const float3 topObj = (floor(h.voxP / kVoxelM) + 0.5f) * kVoxelM + float3(0.0f, 0.5f * kVoxelM, 0.0f);
        h.voxTop = mul(o2w, float4(topObj, 1.0f));
    }
    h.hurt = inst.hurt;
    h.fade = inst.fade;
    // HOW FAR THIS SURFACE'S INSTANCE TRAVELLED SINCE THE LAST FRAME, and no
    // test on the kind: the host derives this for everything it PLACES and
    // leaves it at zero for everything it builds once, so the wood, the water
    // and the forty thousand chunks behind them read a zero here and the
    // static-world reprojection below is untouched for all of them. Asking
    // "is this a flyer?" was how a shaft in flight got a zero it should not
    // have had -- it was not a flyer, it was KIND_TERRAIN. See World::place.
    h.moved = inst.prevOffset;

    // -- ...AND HOW FAR IT TURNED, FOR A LOOSE BODY -------------------------
    //
    // (user 2026-09-22: "the trees are flickering when the player chops them
    //  down".) A felled tree and the pieces it breaks into TURN, and a turn
    // moves every surface by a different amount -- the crown of a 26 m trunk
    // going over travels metres while its butt barely moves. prevOffset alone
    // gave every surface the same vector, so Ray Reconstruction was reprojecting
    // the whole falling tree from the wrong place. For these instances the host
    // sends prevOffset as the travel of the instance ORIGIN and flap as the turn
    // since last frame, axis * angle, taking a vector of the body now back to
    // where it pointed then -- see World::SlotXf. Rotate this hit's offset from
    // the origin back through it, and the difference is how far the surface
    // itself turned. Flyers and the tool own `flap` and are excluded; every
    // other instance leaves it at zero and is untouched.
    //
    // ...EXCEPT A FLYER WITH treeFlags BIT 1, which is a creature whose
    // TRANSFORM turned -- the frog's snap, the flock's bank -- and the host has
    // put exactly this channel's pair in for it: flap = axis * angle, prevOffset
    // re-based to the origin. See World::setFlyerInstance and flyerTurn.
    const bool flyerTurned = inst.kind == KIND_FLYER && (inst.treeFlags & 2u) != 0u;
    if ((inst.kind != KIND_FLYER && inst.kind != KIND_HELD && any(inst.flap != 0.0f)) ||
        flyerTurned)
    {
        const float3x4 o2w = sh.o2w;
        const float3 r = h.p - float3(o2w[0][3], o2w[1][3], o2w[2][3]);
        const float th = length(inst.flap);
        const float3 k = inst.flap / th;
        const float ct = cos(th), st = sin(th);
        const float3 rWas = r * ct + cross(k, r) * st + k * (dot(k, r) * (1.0f - ct));
        h.moved = inst.prevOffset + (r - rWas);
    }

    // -- AND THE TOOL, WHICH IS NOT SOMEWHERE IN THE WORLD AT ALL -----------
    //
    // Everything above is a correction ON TOP of the static-world reprojection:
    // a surface sits at a world point, the eye moves around it, and prevOffset
    // says how far the point itself also went. The tool breaks that at the
    // root. It is bolted to the eye, so turning moves its world point by the
    // largest amount in the frame while its PIXEL does not move at all -- and
    // no correction expressed as "how far the point went" can undo a term that
    // has to be cancelled rather than added.
    //
    // So this one is reprojected properly: back to object space, forward
    // through the pose the tool had LAST frame. That pose was built on last
    // frame's camera, so the eye's own motion is inside it and cancels against
    // prevCam when the guide is written; what does not cancel is the bob, the
    // swing and the draw, which are the tool's own and are exactly the motion
    // the old zero left out. See V6Params::heldPrev0.
    if (inst.kind == KIND_HELD && gParams.heldPrevValid != 0)
    {
        float3 op = mul(sh.w2o, float4(h.p, 1.0f));
        // (a piece that moved inside the model since last frame -- see V6Params::heldPartLo: back by its step first)
        [unroll] for (int pk = 0; pk < 2; ++pk)
            if (gParams.heldPartLo[pk].w > 0.5f && all(op >= gParams.heldPartLo[pk].xyz - 0.01f) &&
                all(op <= gParams.heldPartHi[pk].xyz + 0.01f))
            {
                op -= gParams.heldPartD[pk].xyz;
                break;
            }
        const float3 was = float3(dot(gParams.heldPrev0, float4(op, 1.0f)),
                                  dot(gParams.heldPrev1, float4(op, 1.0f)),
                                  dot(gParams.heldPrev2, float4(op, 1.0f)));
        h.moved = h.p - was;
    }

    // -- ...AND HOW FAR THE WING UNDER IT ROSE ------------------------------
    //
    // prevOffset moved the whole instance. On a flyer mid-flap the surface
    // moved further than that: the pose changed under a transform that did
    // not, so a wing voxel is a voxel higher or lower than the one the last
    // frame drew while the body is exactly where the body was. inst.flap
    // carries that step -- see the note over it in Shared.slang -- and the
    // only question left here is which part of the model this hit is on.
    //
    // WHICH IS ANSWERED IN OBJECT SPACE, and cheaply. The 3x3 is a rotation
    // times the fade's scale, so its first COLUMN is the model's own x axis in
    // the world, of length that scale: projecting the hit onto it and dividing
    // by its square length is the object x, with the scale divided back out.
    // No inverse and no branch on the fade.
    //
    // THE QUARTER VOXEL IS NOT A FUDGE FACTOR. A hit lands ON a face, and the
    // +/-x faces of the body column sit exactly on the boundary between the
    // body's bucket and the inner wing's -- so rounding the raw coordinate
    // picks between two answers by the last bit of a subtraction. nObj is the
    // face's own outward normal in object space, so stepping back along it
    // puts the sample inside the voxel that was actually hit, which is the
    // voxel whose motion is being asked about. Every other face has a zero
    // x component here and is untouched.
    // A SPIN IN PLACE, which is the songbirds -- see V6Instance::flapPad. The
    // surface turned about a vertical axis while the instance stood still, so
    // where a point WAS is that point rotated back by the same angle about the
    // same axis. h.moved is "subtract this to get where it was", so it is the
    // difference between the two.
    //
    // Exact rather than approximate, and it costs a sin, a cos and six
    // multiplies -- there is no reason to linearise a rotation this cheap.
    if (inst.kind == KIND_FLYER && inst.flapPad != 0.0f)
    {
        const float a = -inst.flapPad;
        const float ca = cos(a), sa = sin(a);
        const float rx = h.p.x - inst.flap.x;
        const float rz = h.p.z - inst.flap.z;
        const float3 prev =
            float3(inst.flap.x + ca * rx + sa * rz, h.p.y, inst.flap.z - sa * rx + ca * rz);
        h.moved += h.p - prev;
    }
    else if (inst.kind == KIND_FLYER && !flyerTurned && any(inst.flap.xy != 0.0f))
    {
        const float3 ax = float3(o2w[0][0], o2w[1][0], o2w[2][0]);
        const float xObj = dot(h.p - float3(o2w[0][3], o2w[1][3], o2w[2][3]), ax) /
                           max(dot(ax, ax), 1e-12f);
        const float outAlong =
            abs((xObj - inst.flap.z) * (1.0f / kVoxelM) - nObj.x * 0.25f);
        // The tips are one bucket and everything past them joins it: this art
        // is five voxels across, so there is nothing past them to join.
        const float rise = (outAlong < 0.5f) ? 0.0f
                           : (outAlong < 1.5f) ? inst.flap.x
                                               : inst.flap.y;
        // h.moved is "subtract this from where it is to get where it was", so
        // a wing that ROSE this frame was lower: the rise adds.
        //
        // -- ...AND SOME WINGS DO NOT RISE, THEY SWEEP --------------------
        //
        // (user 2026-09-20: "the flys are no flying smoothly. they are very
        //  jittery.")
        //
        // The butterfly's wing steps in the model's Y and this branch was
        // written for it, so the step is added to world Y. THE HOUSEFLY IS ONE
        // VOXEL TALL: its four poses move the two wing voxels along the model's
        // OWN Z (z = 2, 1, 0, 1 over the strip, body fixed at the middle), so
        // there is no rise to add and the old branch could not describe it at
        // all. Two of its three voxels were therefore handed the body's motion
        // vector while they stepped 10 cm, 24 times a second -- which is the
        // same smear this whole field exists to stop, on a model small enough
        // that the wings ARE the animal.
        //
        // V6Instance::treeFlags bit 0 is the discriminator. It is a tree's
        // field and a flyer never had one, so this costs no space; it is
        // written for every flyer by setFlyerInstance, so it can never be read
        // stale.
        if ((inst.treeFlags & 1u) != 0u)
        {
            // The model's own +Z in the world. NORMALISED, because the 3x3
            // carries the fade's scale and the host has already put the fade
            // into `rise` -- exactly as the butterfly does with its own.
            const float3 az = float3(o2w[0][2], o2w[1][2], o2w[2][2]);
            h.moved += az * (rise / max(length(az), 1e-6f));
        }
        else
            h.moved.y += rise;
    }

    // WATER IS A MATERIAL NOW, NOT AN INSTANCE KIND.
    //
    // It used to be one world-sized quad in its own KIND_WATER instance, and
    // then briefly a per-chunk structure of its own -- which is what collided in
    // the compaction queue and replaced whole chunks of ground with a flat
    // sheet. A lake is rows of kWater in the terrain's own mesh; this branch is
    // all that is needed to shade it, and KIND_WATER is kept only so the editor
    // stage's own quad still works.
    //
    // THE RIPPLE KEYS OFF THE FACE, which is the reason one material id is
    // enough where v1 needed two. A lake's TOP is what has a wave on it; its
    // edges are vertical and a y-up ripple normal on them would tilt the
    // surface into the bank and refract sideways.
    // kFoam BELONGS IN THIS TEST. The shore band is its own material on the
    // quad so the greedy merge splits at its edge (see WaterColumns::material)
    // -- but it is still water, and without it here a shore column falls
    // through to the OPAQUE path below and is drawn as a solid white block.
    // That is the white wall in the note over foamMix, reached by a second
    // route.
    const uint triMat = triMaterial(packed);
    if (inst.kind == KIND_WATER || triMat == kWater || triMat == kFoam)
    {
        const uint fdir = (packed >> kTriDirShift) & kTriDirMask;
        const bool topFace = (inst.kind == KIND_WATER) || (fdir == 0u);   // face::POS_Y
        // the whole of it is v16WaterSurface now (TraceWater.slang) -- the streamed ground's
        // lakes call the very same (TraceGround.slang's groundHit)
        return v16WaterSurface(o, d, h, topFace, triMat == kFoam);
    }

    // THE RESOLVED SHADE, KEPT. groundShade turns a material FAMILY into the
    // exact shade this voxel wears, and until now the index was consumed on
    // the spot to look up a colour. The neural cache wants the index itself:
    // a discrete identity is a far better network input than the three floats
    // it decodes to -- see the encoding note in Nrc.slang.
    // A LOOSE PIECE ALREADY KNOWS ITS OWN COLOURS -- see KIND_LOOSE. Asking
    // the position hash again would re-roll them every frame it moves.
    const uint shade =
        (inst.kind == KIND_LOOSE) ? triMaterial(packed) : groundShade(packed, h.p, ng);
    // ...OUT OF THIS PLACE'S HALF OF THE TABLE. gMaterials holds the sandbox's
    // entries and then the arcade's; gParams.matBase says which set this frame
    // is standing in. See V6Params::matBase. `shade` itself is NOT offset --
    // h.mtl below is the neural cache's surface identity and must not move.
    // ...AND A MODEL THAT OWNS A TABLE READS ITS OWN, IN EITHER PLACE.
    //
    // See V6Instance::matBase for why this substitutes rather than adds. Zero
    // -- which is every instance in the program today -- falls through to the
    // place's offset, so this line is byte-for-byte what it was.
    const uint matBase = (inst.matBase != 0u) ? inst.matBase : gParams.matBase;
    // PRIVATE ONLY WHERE THE COLOUR IS (2026-10-04, user: "double check the spark
    // voxel ... it looks more orange now"): a model's own table is a COPY of the
    // place's with its private colours written over some slots, and the spark's
    // copy still holds the spark at the spark's slot -- "any own table" turned
    // its glow off along with the cottage's. Only a slot whose entry differs from
    // the place's is the model's own colour; there the emitter ids mean nothing.
    h.privateColour = inst.matBase != 0u &&
                      any(gMaterials[inst.matBase + shade].albedo != gMaterials[gParams.matBase + shade].albedo);
    // FLYERS AS THEY ALWAYS WERE (user, the same evening: "the flowers are ok
    // now, but the spark voxel is still wrong"): the spark model's own table
    // holds its own shade (255,202,96) at the spark's slot, which differs from
    // the place's entry, so a colour test put the spark out as well. The flyer
    // band keeps the id test it had before 2026-10-04; scenery never glows.
    // ...AND THE HAND'S, where the colour is the place's (user 2026-10-15: "make sure its using the right spark voxels
    // while in the players hand"): a held campfire's or torch's flame is forced to the spark's id (forceModelColour) and
    // was drawn lit, never glowing -- the hand was "scenery" here. Its own private colours still never glow.
    h.noEmit = !(inst.kind == KIND_FLYER || (inst.kind == KIND_HELD && !h.privateColour));
    const V6Material L = gMaterials[matBase + shade];
    h.mtl = shade;
    h.mat.type = MAT_OPAQUE;
    h.mat.albedo = L.albedo;

    h.mat.roughness = L.roughness;
    // WET SAND where the backwash has just drawn off (water v5's swash, carried
    // in the barrel texture's spare channel for dry columns): darker and glossier
#if V2_OCEAN
    if (oceanOn() && ng.y > 0.5f)
    {
        int Lw;
        int2 cw;
        if (gridColumn(h.p.xz, Lw, cw) && Lw == 0)
        {
            const float2 lw = gWaterLip0.Load(int3(cw, 0));
            if (lw.x <= kGridNoWater + 1.0f && lw.y > 0.0f)
            {
                const float wet = saturate(lw.y);
                h.mat.albedo *= 1.0f - 0.45f * wet;
                h.mat.roughness *= 1.0f - 0.6f * wet;
            }
        }
    }
#endif
    h.mat.specular = L.specular;
    h.mat.translucency = L.translucency;
    h.mat.alpha = L.alpha;
    // -- ...AND A WATER-LIKE ENTRY GETS WATER'S TREATMENT ------------------
    //
    // See V6Material::ior. Everything in the world answers 0 here and pays one
    // compare; the smoke answers with its own index of refraction and is drawn
    // the way the lake is -- refracted, not stochastically skipped.
    if (L.ior > 1.0f)
    {
        h.mat.type = MAT_DIELECTRIC;
        h.mat.ior = L.ior;
    }

    if (inst.kind == KIND_TREE)
    {
        // A few percent of per-tree hue. Nine models over thousands of trees
        // would otherwise show their repeat; this is enough to break it without
        // making the stand look like a paint chart.
        h.mat.albedo *= inst.tint;
        // THE SWAYING GRASS'S BLADES TAKE THE FLOOR'S SATELLITE TINT as the turf under them does (TraceGround's
        // floorTinted -- user 2026-11-15, "do the satellite tint"): the blade and its ground, one colour
        if (h.blade)
        {
            h.mat.albedo = floorTinted(h.mat.albedo, h.p - ng * (0.5f * kVoxelM), ng, kGroundGrass, true);
            // ...AND THE TREES' GREEN, as the turf under it (TraceGround's grassTreeHue -- user 2026-11-17)
            if (!groundNoSnowAt(h.p)) h.mat.albedo = meadowHue(grassTreeHue(h.mat.albedo), h.mat.albedo, h.p);   // (+ the meadow's patches -- meadowHue)
        }

        // -- ...AND EVERY LEAF IS ITS OWN LEAF ---------------------------
        //
        // (user 2026-09-19: "could you just randomize the current oak tree
        //  foilage colors? dont touch the wood colors. I want you to do the
        //  same for the cherry trees as well".)
        //
        // THE TINT ABOVE IS PER TREE, and that was the only variation a crown
        // had: three models over a thousand trees, each wearing four authored
        // greens in fixed places, so two oaks of the same model were the same
        // oak twice. The ground has never worked that way -- groundShade picks
        // a shade per VOXEL out of the family's ramp, which is why a hillside
        // does not tile -- and this is that grammar applied to a canopy.
        //
        // TRANSLUCENCY IS WHAT A LEAF IS. The palette sets it on foliage and
        // on blossom and on nothing else on a tree, and it is already the test
        // deriveGroundFromTrees uses to tell a leaf from bark. So the bark is
        // untouched by construction rather than by a material list that would
        // need keeping in step -- which is the ask's second half, "dont touch
        // the wood colors".
        //
        // IT IS THE CURRENT COLOURS, SCATTERED, NOT NEW ONES. A multiply about
        // 1.0 keeps each shade's own hue and moves its VALUE, so the crown
        // still reads as the ramp it was authored in and the four steps stop
        // being four flat regions. +-11% is roughly the gap between two
        // neighbouring steps of the oak's own ramp, which is the most it can
        // move without inventing a fifth.
        //
        // ...AND A LITTLE HUE WITH IT, half the amplitude and on its own
        // stream, because real foliage varies in more than brightness and a
        // pure value jitter reads as noise on one colour. The cherry gets both
        // for free: a blossom is translucent too.
        //
        // THE VOXEL, NOT THE POINT. Same derivation groundShade uses -- step
        // half a voxel back along the face normal so both sides of a face
        // agree on which voxel they belong to, or a leaf changes colour as the
        // ray crosses its own edge.
        if (h.mat.translucency > 0.0f)
        {
            const int3 lv = int3(floor((h.p - ng * (0.5f * kVoxelM)) / kVoxelM));
            const uint lh = hashVoxel(lv);
            const float val = 1.0f + (float(lh & 1023u) * (1.0f / 1023.0f) - 0.5f) * 0.22f;
            const float hue = (float((lh >> 10) & 1023u) * (1.0f / 1023.0f) - 0.5f) * 0.11f;
            h.mat.albedo *= val;
            // Opposed channels, so the shift is a HUE and not a second value:
            // what leaves red it takes from blue and the luminance holds.
            h.mat.albedo.r *= 1.0f + hue;
            h.mat.albedo.b *= 1.0f - hue;
            // -- ...AND HALF THE OAKS ARE A DARKER GREEN --------------------
            //
            // INSIDE THIS BRANCH ON PURPOSE. `translucency > 0` is the test
            // the note above calls "what a leaf is" -- foliage and blossom and
            // nothing else on a tree -- so the bark is untouched and the ask
            // stays what it was: a darker GREEN, not a darker tree.
            //
            // The pick is V6Instance::treeFlags bit 1, decided once on the
            // host per tree. Doing it here off a hash would either tie two
            // trees together (the tint) or let a tree change variant when its
            // chunk streams (the instance index).
            //
            // GREEN HELD, RED AND BLUE PULLED DOWN: a flat multiply just makes
            // a dim leaf, while taking the other two channels further deepens
            // the hue as it darkens, which is what a shade-grown oak actually
            // looks like against a sunlit one.
            if ((inst.treeFlags & 1u) != 0u)
                // 50% DARKER THAN THE LIGHT HALF, not 50% of what it was.
                // (user 2026-09-20: "make the dark green oak tree 50% darker".)
                // The green channel is the one the eye reads on foliage, so it
                // is the one set to half -- 0.78 -> 0.50 -- and the other two
                // scale by the same factor so the hue-deepening ratio the note
                // above describes is preserved rather than flattened.
                h.mat.albedo *= float3(0.44f, 0.50f, 0.40f);
        }

        // (SNOW ON THE BOUGHS, treeFlags bit 2, painted the peaks' trees' upward faces white -- GONE, user 2026-10-19:
        //  "DO NOT RECOLOR VOXELS TO WHITE". The peaks' pines wear real snow voxels instead -- TreeStream::peakModel_.)
    }

    // -- ...AND AN ANIMAL THAT HAS JUST BEEN HIT IS RED ---------------------
    //
    // REPLACED, NOT MULTIPLIED. "all the voxels that make up the life turn
    // red" -- a multiply leaves a black eye black and a white wing pink, which
    // reads as a red LIGHT on the animal rather than as the animal flashing.
    // v1 mixes to the same constant for the same reason.
    //
    // THE WHOLE INSTANCE, which is what makes this cost nothing to decide: the
    // flash is a property of the animal, not of where the blow landed, so there
    // is no box to test a surface point against. v1 needs one -- its mammals
    // are stamped into the world grid and have no instance to hang this on --
    // and most of the size of its hit-flash block is that box being got right.
    // ...A DEEP, SOLID RED (user 2026-10-12: "the item will flash a solid red brefly") -- kHurtRed itself is a
    // full-strength red, and lit by the sun it blew out to salmon
    if (inst.hurt > 0.0f) h.mat.albedo = kHurtRed * 0.14f;   // (0.32 still read coral in the sun)
    // ALGAE ON WHAT LIES IN A LAKE (user 2026-10-14: "algae on near-shore rocks"): a band instance -- the bed's boulders,
    // a sunken log -- under 0.3..12 m of water wears the green-brown film on the faces that look up. Grey and brown things
    // only (a low saturation): the seaweed, reeds and clams keep their own colours.
    if (inst.kind == KIND_TREE && h.ng.y > 0.2f)
    {
        float wTopA;
        if (groundUnderWater(h.p, wTopA))
        {
            const float dep = wTopA - h.p.y;
            const float3 a0 = h.mat.albedo;
            const float sat = max(a0.r, max(a0.g, a0.b)) - min(a0.r, min(a0.g, a0.b));
            const float alg = saturate((dep - 0.3f) / 0.6f) * saturate((12.0f - dep) / 4.0f) * saturate(h.ng.y * 1.4f) *
                              saturate((0.16f - sat) * 10.0f);
            const float3 vc = floor(h.p / 0.1f);
            const float vj = frac(sin(dot(vc, float3(12.9898f, 78.233f, 37.719f))) * 43758.5453f);
            h.mat.albedo = lerp(a0, float3(0.22f, 0.29f, 0.11f), alg * (0.4f + 0.35f * vj));
        }
    }

    // Foliage is thin enough to light from behind, so its faces are treated as
    // two-sided: turn the normal to the viewer rather than letting a backfacing
    // needle voxel go black.
    if (L.translucency > 0.0f)
    {
        h.ns = faceforward3(h.ns, -d);
        h.ng = faceforward3(h.ng, -d);
    }
    return h;
}

// (the trace, and the ONE shading of a ground hit -- see GroundPick)
Hit traceRadiance(float3 o, float3 d, uint mask = 0xFFu, bool waterGrid = true)
{
    GroundPick gp;
    const Hit h = traceRadianceCore(o, d, mask, waterGrid, gp);
    if (gp.kind == 0) return h;
    if (gp.kind == 2) groundLodResolve(o, d, gp.t, gp.slot, gp.prim, gp.n, gp.c, gp.lvl);
    Hit r = groundHit(o, d, gp.t, gp.n, gp.c, gp.lvl, h);
    if (gp.kind == 2) r = groundLodFinish(r, gp.c, gp.lvl);
    return r;
}

// The cheapest occlusion query the hardware can express: first hit ends the
// search, and there is no shading of any kind attached to it. In a conifer
// canopy most shadow rays die inside the first metre of foliage, and this is
// most of the frame.
// WATER MUST NOT CAST A SHADOW, and until this argument existed it did.
//
// v2's lake is triangles in the chunk's own BLAS, so a shadow ray from the
// lake BED towards the sun hits the water's top face and reports occluded.
// The bed therefore received ZERO direct sun -- and nothing downstream could
// recover it, because the caustics are drawn by MULTIPLYING the bed's albedo,
// so they brighten a surface the sun never reached. v4 hit exactly this and
// its note is the better statement: "Two verification renders went looking for
// a broken refraction before this."
//
// PAYING FOR IT ONLY UNDER WATER. `passWater` is the path's own `inWater`, so
// a shadow ray dying in a canopy -- which is most of the frame -- takes the
// branch below unchanged, with ACCEPT_FIRST_HIT and one Proceed(). v4 gates
// the same work on a per-brick "this brick holds water" flag for the same
// reason.
//
// The slow path cannot use ACCEPT_FIRST_HIT: it has to know WHICH surface it
// found in order to step past it, and ACCEPT_FIRST_HIT returns any hit rather
// than the nearest, so advancing TMin past it could skip a real occluder.
// softM: how far the exact 10 cm columns answer before the ground mesh does
// (-1: the sun's gClip3.w; 0: the mesh only -- the SKY's rays, see sampleSkySplit)
// THE CAMERA'S TOOL IS NOT SHADOWED BY THE BODY BEHIND IT (user 2026-10-14: "when hitting with the hand. theres black
// artifact on the hand when swinging"): in first person the body is shadow-only (MASK_SHADOW), and a bare-hand swing
// plays its punch -- its arm and the fist's copy of the tool came forward through the drawn arm and blacked it out.
// A held hit's shadow rays leave MASK_SHADOW out (`skip`); the world still shades it.
uint heldSkip(Hit h) { return h.held ? MASK_SHADOW : 0u; }
// ONE STRUCTURE'S ANSWER TO A SHADOW RAY (traceOccluded asks gScene, then gSceneFar): anything that casts, a tree's
// snow not yet come and a tree past the fade passed through
bool occludedIn(RaytracingAccelerationStructure scene, RayDesc ray, uint kShadowMask, bool far = false)
{
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene,
                     RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE, kShadowMask,
                     ray);
    q.Proceed();
    if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
    if (treeFarSkipM(q.CommittedInstanceID(), q.CommittedObjectToWorld3x4()) == 0.0f &&
        !(far && treeFarStaleM(q.CommittedInstanceID()) > 0.0f) &&
        !treeSnowHidden(q.CommittedInstanceID(), q.CommittedPrimitiveIndex(), q.CommittedObjectRayOrigin(),
                        q.CommittedObjectRayDirection(), q.CommittedRayT(), q.CommittedObjectToWorld3x4()))
        return true;
    // ...A TREE'S SNOW NOT YET COME (treeSnowHidden) casts nothing: the nearest hits instead, in order, past it
    RayDesc sr = ray;
    const int skips = far ? 8 : 24;   // (the far structure's: at most 8 -- see traceRadiance's)
    for (int sk = 0; sk < skips; ++sk)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE> qn;
        qn.TraceRayInline(scene, RAY_FLAG_FORCE_OPAQUE, kShadowMask, sr);
        qn.Proceed();
        if (qn.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
        const float farSkip = max(treeFarSkipM(qn.CommittedInstanceID(), qn.CommittedObjectToWorld3x4()),
                                  far ? treeFarStaleM(qn.CommittedInstanceID()) : 0.0f);
        if (farSkip == 0.0f &&
            !treeSnowHidden(qn.CommittedInstanceID(), qn.CommittedPrimitiveIndex(), qn.CommittedObjectRayOrigin(),
                            qn.CommittedObjectRayDirection(), qn.CommittedRayT(), qn.CommittedObjectToWorld3x4()))
            return true;
        sr.TMin = qn.CommittedRayT() + max(1e-4f, farSkip);
        if (sr.TMin >= sr.TMax) return false;
    }
    // RUN OUT INSIDE SNOW NOT YET COME: LIT, not shadowed (user 2026-10-19: "the shadows are very black" -- a sun ray
    // up through a deep hidden drift crossed more faces than the loop had, and called the bough under it dark)
    return false;
}
// (the far trees' answer: along the ray's spans outside the hole -- farSpans)
bool occludedFar(RayDesc ray, uint kShadowMask)
{
    float2 s0, s1;
    const int n = farSpans(gClip33, ray.Origin, ray.Direction, ray.TMin, ray.TMax, s0, s1);
    for (int i = 0; i < n; ++i)
    {
        RayDesc r = ray;
        r.TMin = i == 0 ? s0.x : s1.x;
        r.TMax = i == 0 ? s0.y : s1.y;
        if (occludedIn(gSceneFar, r, kShadowMask, /*far=*/true)) return true;
    }
    return false;
}
// ...and with water passed through (a lake is a shell -- see traceOccluded)
bool occludedPastWaterIn(RaytracingAccelerationStructure scene, RayDesc ray, uint kShadowMask, bool far = false)
{
    for (int i = 0; i < 4; ++i)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(scene, RAY_FLAG_FORCE_OPAQUE, kShadowMask, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
            return false;

        const V6Instance inst = gInstances[q.CommittedInstanceID()];
        if (inst.kind == KIND_GROUNDLOD)
            return true;   // the ground mesh: it blocks the sun
        if (far && (inst.treeFlags & 32u) != 0u)   // (a tree changed since gSceneFar's build -- treeFarStaleM)
        {
            ray.TMin = q.CommittedRayT() + 8.0f;
            if (ray.TMin >= ray.TMax)
                return false;
            continue;
        }
        const uint m = triMaterial(loadPackedTri(inst.triOffset, q.CommittedPrimitiveIndex()));
        if (m != kWater && m != kFoam)
            return true;  // something that really does block the sun

        ray.TMin = q.CommittedRayT() + 1e-3f;
        if (ray.TMin >= ray.TMax)
            return false;
    }
    return false;
}
// THE LONG SHADOWS' RAY MET THE GROUND ITSELF HERE (traceOccluded's lowered pass -- INF: it did not): sampleSunSplit ends
// its own lowered ray in the structure there, so a blade behind a rise does not shade through the hill
static float gLowGroundT = 1.0e30f;
bool traceOccluded(float3 o, float3 d, float tmax, bool passWater, float softM = -1.0f, uint skip = 0u,
                   float3 lowDir = float3(0.0f, 0.0f, 0.0f), float lowMax = 0.0f)
{
    gLowGroundT = 1.0e30f;
#if (V2_DIAG_OFF & 8)
    return false;   // (the self-test's shadows-off run -- see TraceGround.slang's V2_DIAG_OFF)
#endif
    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 1e-5f;
    ray.TMax = tmax;

    // THE GROUND FIRST: its walk is cheaper than the structure's, and on open
    // ground most shadow rays end in a hillside
    if (groundOn() && gClip1.w < 1.5f)
    {
        float tg;
        float3 ng;
        int2 cg;
        int lg;
        // with the MESH up the columns answer only the first gClip3.w metres -- the
        // contact shadow a 10 cm column casts; the mesh (in gScene) does the rest
        // ...AS FAR AS THE GRASS CAN REACH (user 2026-11-22: "just make the grass blade shadow share the same shadow distance
        // as the trees. (and anything that shares the grass strands data values)"): the ground's strands answered only the
        // first gClip3.w (1 m) of the sun's ray, while the swaying disc's blades -- instances, as the trees are -- shade
        // at any distance, so the grass's shadows changed length at the disc's edge round the eye. A ray can only meet a
        // strand while it is under the grass's top, so the columns are walked until the ray has risen kGrassShadeTopM
        // (capped at kGrassShadeMaxM for a sun near the horizon): every ordinary blade's whole shadow, as a tree's is
        const float kGrassShadeTopM = gShadowCfg.y > 0.0f ? gShadowCfg.y : 1.0f;   // ([L]'s SHADOWS box)
        const float kGrassShadeMaxM = gShadowCfg.z > 0.0f ? gShadowCfg.z : 12.0f;
        const float grassReach = min(kGrassShadeMaxM, kGrassShadeTopM / max(d.y, 1e-3f));
        float tSoft = groundMeshOn() ? min(tmax, softM >= 0.0f ? softM : max(gClip3.w, grassReach)) : tmax;
        // ...FROM A CAVE'S AIR not the mesh (caveAir in traceRadiance: the mesh's wall across the passage where the dug mouth
        // meets the hill) -- and NOT the columns all the way either (the perf pass, user 2026-10-26: "the caves are
        // extrememly laggy"): walked to tmax, a sun ray from the cave's air took the camera pass from 4 to 15 ms at
        // 1280x667 (the slow rays hundreds of steps, a warp waiting on each). The columns' usual few metres, then the
        // structure -- whose cave rock is all there is between the cave's air and the sky but its mouth
        if (groundMeshOn() && softM != 0.0f && inCaveHollow(o)) skip |= MASK_GROUND;
        // UNDER A LAKE the columns answer until the ray is out of the water, and the structure
        // only past that: the mesh lies ON the surface (groundUnderWater) and shadowed the bed --
        // no sun on it, no caustics, the lake dark however clear its water
        // ...AND NOT A COLUMN OF IT WALKED (the perf pass, same day): water casts no shadow and
        // nothing stands between a lake's bed and its surface, so a ray from under the water
        // skips straight past the surface -- the walk up through it was ~19 steps on every bed
        // point a frame. (An underwater cliff's shadow is what that gives up.)
        float wTop;
        if (groundMeshOn() && d.y > 1e-3f && groundUnderWater(o, wTop))
        {
            ray.TMin = max(ray.TMin, min(tmax, (wTop - o.y) / d.y + 0.05f));
            tSoft = 0.0f;
        }
        // ...AND THE GRASS'S LONG SHADOWS, AT EVERY DISTANCE (user 2026-11-22: "its something on the long shadows... the
        // grass strands have a really small radius"): the long shadows' lowered ray (sampleSunSplit) asked only the
        // structure, where the grass is blades for 15 m round the eye and nothing past that -- so the sward threw long
        // shadows in a small disc that walked with you. The ground's own strands answer it now: a second pass of the
        // SAME walk (one call, looped -- a second call site would be compiled in whole again) down the lowered ray. It
        // shades only where it meets a STRAND -- over its column's ground -- never the ground's own steps (those striped
        // every hillside, 2026-11-20); where it meets the ground itself the ray ends (gLowGroundT)
        const int groundPasses = (lowMax > 0.0f && tSoft > 0.0f) ? 2 : 1;
        [loop]
        for (int gp = 0; gp < groundPasses; ++gp)
        {
            const float3 gd = gp == 0 ? d : lowDir;
            const float gMax = gp == 0 ? tSoft : lowMax;
            if (gMax > 0.0f && !(gWalkCamRay = false) &&
                traceGround(o, gd, max(1e-5f, gClip2.w), gMax, groundConeShadow(), /*sheets=*/false, tg, ng, cg, lg, kShadowJump))
            {
                if (gp == 0) return true;
                const uint hvL = gClipH.Load(int4(cg, lg, 0));
                const float groundY = gClip0.x + float(hvL & 0xFFFFu) * gClipLevel[0].y;
                if (lg < 3 && gTexStrand(hvL) != 0u && o.y + gd.y * tg >= groundY - 0.01f) return true;
                gLowGroundT = tg;
            }
        }
        if (ray.TMin >= ray.TMax) return false;
    }

    // NOT THE CAMERA'S TOOL (user 2026-10-13: "the hand held objects/hand does not match the shadow"): MASK_HELD is
    // bolted to the eye, so its shadow fell cut off from the body -- the tool's shadow is cast from the body's fist
    // instead (World::setHeldInstance, kMaskShadow), and the bare arm's by the body's own arm
    // ([L]'s SHADOWS page: your own shadow -- the body's pieces wear MASK_SHADOW alone -- and the far trees', each on a switch)
    const uint kShadowMask = 0xFFu & ~MASK_HELD & ~MASK_BACKDROP & ~MASK_CAMONLY & ~skip &
                             (gShadowCfg2.w > 0.5f ? 0xFFu : ~MASK_SHADOW);   // (nor the showcase's studio -- MASK_BACKDROP; nor the smoke)
    const bool farTrees = gShadowCfg2.z > 0.5f;
    // BOTH STRUCTURES (gScene: what moves, the ground, the near trees; gSceneFar: the far trees -- World's split)
    if (!passWater) return occludedIn(gScene, ray, kShadowMask) || (farTrees && occludedFar(ray, kShadowMask));

    // A lake is a shell, not a solid: the mesher emits its top, its bed-facing
    // underside and its sides, so a ray leaving the bed crosses at most a few
    // water faces before it is in open air. Four is generous; running out
    // means calling the point LIT, which errs towards the bug this fixes
    // rather than back into it.
    if (occludedPastWaterIn(gScene, ray, kShadowMask)) return true;
    if (farTrees)
    {
        float2 s0, s1;
        const int n = farSpans(gClip33, ray.Origin, ray.Direction, ray.TMin, ray.TMax, s0, s1);
        for (int i = 0; i < n; ++i)
        {
            RayDesc r = ray;
            r.TMin = i == 0 ? s0.x : s1.x;
            r.TMax = i == 0 ? s0.y : s1.y;
            if (occludedPastWaterIn(gSceneFar, r, kShadowMask, /*far=*/true)) return true;
        }
    }
    return false;
}
