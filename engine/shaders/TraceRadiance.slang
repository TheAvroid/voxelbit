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
Hit traceRadiance(float3 o, float3 d, uint mask = 0xFFu, bool waterGrid = true)
{
    Hit h;
    h.hit = false;
    h.t = 0.0f;
    h.p = float3(0.0f);
    h.ng = float3(0.0f, 1.0f, 0.0f);
    h.ns = float3(0.0f, 1.0f, 0.0f);
    h.held = false;
    h.mtl = 0u;
    h.privateColour = false;
    h.noEmit = true;
    h.foam = 0.0f;
    h.waterTop = 0.0f;
    h.mat.type = MAT_OPAQUE;
    h.mat.albedo = float3(0.0f);
    h.mat.roughness = 1.0f;
    h.mat.specular = 0.0f;
    h.mat.translucency = 0.0f;
    h.mat.alpha = 1.0f;   // a miss is opaque; nothing may see through nothing
    h.mat.ior = 1.0f;

    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 1e-5f;
    ray.TMax = INF;

    // FORCE_OPAQUE IS A PROMISE, NOT A CHANGE. Every geometry in this scene is
    // already built with RtGeometryFlags::Opaque, so no any-hit shader can ever
    // run and not one ray behaves differently -- but the flag has to be on the
    // QUERY for the compiler to know that. Given it, the whole any-hit path
    // disappears: Proceed() is known to complete in one go, the state machine
    // it would otherwise have to keep for a re-entrant traversal is gone, and
    // the registers that state machine occupied go back to the shader.
    RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, mask, ray);
    q.Proceed(); // opaque by construction: nothing to run, one call is enough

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
        const bool blasHit = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
        float tEnd = blasHit ? q.CommittedRayT() : 2.0e4f;
        if (blasHit)
        {
            const V6Instance wi = gInstances[q.CommittedInstanceID()];
            const uint wm = triMaterial(loadPackedTri(wi.triOffset, q.CommittedPrimitiveIndex()));
            if (wm == kWater || wm == kFoam)
                tEnd += min((2.0f * gParams.oceanInfo.y + 1.0f) / max(abs(d.y), 0.05f), 120.0f);
        }
        // debug 7: lid hits painted by what the grid holds right there
        if (gParams.oceanInfo.w > 6.5f && blasHit && tEnd > q.CommittedRayT() + 1e-3f)
        {
            const float3 pl = o + d * q.CommittedRayT();
            const float top = gridTopAt(pl.xz);
            float tW;
            float3 nW;
            const bool found = traceWaterGrid(o, d, 1e-4f, tEnd, tW, nW);
            Hit dh = waterColumnHit(o, d, q.CommittedRayT(), float3(0.0f, 1.0f, 0.0f), h, tEnd);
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

    if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return h;

    const V6Instance inst = gInstances[q.CommittedInstanceID()];
    const uint packed = loadPackedTri(inst.triOffset, q.CommittedPrimitiveIndex());

    h.hit = true;
    h.t = q.CommittedRayT();
    h.p = o + d * h.t;

    // Object to world for a normal. Every transform in this scene is a quarter
    // turn about Y plus a translation, so the 3x3 is orthonormal and IS its own
    // inverse transpose -- no adjugate needed, which is the other thing the
    // quarter-turn-only rule buys besides keeping the voxel silhouette crisp.
    const float3x4 o2w = q.CommittedObjectToWorld3x4();
    const float3 nObj = faceNormal(triDir(packed));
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
    h.ng = ng;
    h.ns = ng;
    h.held = (inst.kind == KIND_HELD);
    h.hurt = inst.hurt;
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
        const float3x4 o2w = q.CommittedObjectToWorld3x4();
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
        const float3 op = mul(q.CommittedWorldToObject3x4(), float4(h.p, 1.0f));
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
        // THE QUAD IS THE STILL SURFACE, and it is recorded BEFORE the march
        // moves h.p off it -- see Hit::waterTop for what reading the global
        // instead cost.
        h.waterTop = h.p.y;
        // A DUCKWEED MAT IS NOT WATER TO LOOK AT: opaque, rough, flat -- no
        // swell, no ripple, no mirror. Only on the swamp's still water, only
        // from above. See duckweedAt.
        if (topFace && d.y < 0.0f && swampStillAt(h.p.x) > 0.5f)
        {
            const float dw = duckweedAt(float2(h.p.x, h.p.z), h.t, triMat == kFoam);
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
        if (triMat == kFoam && topFace && waterOn(kWFFoam) && !oceanOn() && !foamMap)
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
            if (foamNear && !marched && d.y < -0.01f)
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
        else if (triMat == kFoam && topFace && !wSide && waterOn(kWFFoam))
            // (water lying level with the ground -- a flat of wet sand at the line --
            // is not water to foam on: the foam forms where real water begins)
            h.foam = foamVox ? 1.0f : ((!foamMap && foamWater) ? foamMix(float2(h.p.x, h.p.z), gParams.waterTime, foamBank) : 0.0f);
        return h;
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
    h.noEmit = inst.kind != KIND_FLYER;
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

        // -- SNOW ON THE BOUGHS (user 2026-09-27: "can you put snow on the
        //    trees as well on top of the mountains where the snow currently
        //    is") --------------------------------------------------------------
        //
        // treeFlags BIT 2, set on the host for a tree whose foot stands in the
        // peaks' snowpack (World::makeInstance asks VoxelTerrain::snowDepthM).
        // Snow lies where it can LAND: on the upward face of a voxel, not on
        // its sides or under it -- so this looks only at faces whose world
        // normal points up, which on a conifer is the top of every whorl and
        // every bough, and that is exactly the white-shelved look of a snowy
        // fir. Per VOXEL, not per face, and not all of them: about five in six,
        // so the load is lumpy and the green shows through in places, as it
        // does on a real tree. Bark and needles alike -- a limb carries snow.
        if ((inst.treeFlags & 4u) != 0u && ng.y > 0.5f)
        {
            const int3 sv = int3(floor((h.p - ng * (0.5f * kVoxelM)) / kVoxelM));
            const uint sh = hashVoxel(sv + int3(7919, 104729, 1299709));
            if ((sh & 255u) < 214u)
            {
                const float v = 0.93f + float((sh >> 8) & 255u) * (0.05f / 255.0f);
                h.mat.albedo = float3(0.90f, 0.92f, 0.95f) * v;
                h.mat.translucency = 0.0f;
                h.mat.roughness = max(h.mat.roughness, 0.75f);
            }
        }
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
    if (inst.hurt > 0.0f) h.mat.albedo = kHurtRed;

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
bool traceOccluded(float3 o, float3 d, float tmax, bool passWater)
{
    RayDesc ray;
    ray.Origin = o;
    ray.Direction = d;
    ray.TMin = 1e-5f;
    ray.TMax = tmax;

    if (!passWater)
    {
        RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(gScene,
                         RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE, 0xFF,
                         ray);
        q.Proceed();
        return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    }

    // A lake is a shell, not a solid: the mesher emits its top, its bed-facing
    // underside and its sides, so a ray leaving the bed crosses at most a few
    // water faces before it is in open air. Four is generous; running out
    // means calling the point LIT, which errs towards the bug this fixes
    // rather than back into it.
    for (int i = 0; i < 4; ++i)
    {
        RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
        q.TraceRayInline(gScene, RAY_FLAG_FORCE_OPAQUE, 0xFF, ray);
        q.Proceed();
        if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
            return false;

        const V6Instance inst = gInstances[q.CommittedInstanceID()];
        const uint m = triMaterial(loadPackedTri(inst.triOffset, q.CommittedPrimitiveIndex()));
        if (m != kWater && m != kFoam)
            return true;  // something that really does block the sun

        ray.TMin = q.CommittedRayT() + 1e-3f;
        if (ray.TMin >= ray.TMax)
            return false;
    }
    return false;
}
