// ---------------------------------------------------------------------------
// TraceOverlay.slang -- part of Trace.cs.slang: what is drawn INTO the scene rather than lit by it: the pause room's words and the falling snow.
//
// NOT A MODULE. Trace.cs.slang #includes this once, at the point its text used
// to sit (split 2026-10-04 -- the shader was 4,904 lines), so it sees every
// binding and helper declared above that point and nothing is compiled twice.
// Edit it like the rest of Trace.cs.slang; the live shader watcher reloads it.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// THE WORDS STANDING IN THE PAUSE ROOM.
//
// A label is a rectangle of light at world coordinates with a bitmap cut out of
// it -- see V2Holo in Shared.slang. This is the intersection: a ray-plane test,
// a division into glyph cells, and one bit looked up. There is no texture, no
// sampler and no filter; a glyph pixel is 2.5 cm of world and the camera's own
// jitter antialiases its edges over the accumulation exactly as it does the
// edge of a voxel.
//
// WHAT IT IS PORTED FROM. v1 draws the x{n} beside the held tool this way --
// its GLYPH5 is eleven 25-bit masks and its blit asks `(GLYPH5[g] >> (y*5+x)) &
// 1` per pixel, which is the same question the last line below asks. The
// difference is the coordinate it is asked in: v1 has a raymarcher that shades
// one hit and stops, so its badge is rasterised on the CANVAS at a projected
// anchor and given a tilt and a shear to fake the angle. Here the quad is a
// real surface and the ray finds it, which is where the perspective, the
// occlusion, the depth and the motion vector all come from for nothing.
//
// PRIMARY RAYS ONLY, and that is deliberate rather than a saving. A label is
// not in the acceleration structure, so a bounce or a shadow ray that "hit" one
// would be an emitter no light sampler knows about -- fireflies on every
// diffuse bounce that happened to find a 2.5 cm letter, and a soft black shadow
// under every word, since nothing would pay for the light it stopped. Down the
// camera ray it is exactly what it looks like: a bright thing in front of a
// wall.
// ---------------------------------------------------------------------------
struct HoloHit
{
    bool hit;
    float t;
    float3 p;
    float3 n;
    float3 emit;
};

// The bitmap of glyph `gi`, written out rather than indexed. A constant buffer
// holds these four to a row (see V2Holo::bits) and a dynamic index into a vector
// is the one thing HLSL will happily compile into a scratch array in memory.
uint holoGlyphBits(V2Holo hg, int gi)
{
    const uint4 w = hg.bits[gi >> 2];
    const int k = gi & 3;
    return (k == 0) ? w.x : ((k == 1) ? w.y : ((k == 2) ? w.z : w.w));
}

// ---------------------------------------------------------------------------
// FALLING SNOW -- v1's flake lattice, ported.
//
// (user 2026-09-20: "the snow is supposed to come from the sky in the form of
//  one voxel snowflakes. make it snow, then the snow lands on the ground".)
//
// A FLAKE IS A REAL PRIMARY HIT, which is v1's own decision and the reason the
// weather sits in the world instead of on top of it: "flakes are REAL VOXELS
// in the primary trace: grain, the jittered sun ray, AO, fog and the denoiser
// treat them exactly like the static world". Here that means the march runs
// after the world trace and OVERWRITES the hit when a flake is nearer -- so a
// flake is lit by the sun and the sky through the ordinary path, casts into
// the guides, is fogged at its own depth and is reprojected like anything
// else. Nothing downstream knows it is weather.
//
// IT IS A LATTICE, NOT A PARTICLE SYSTEM. One flake per cell of a fixed grid,
// its position and phase hashed from the cell's integer coordinates -- so the
// field is infinite, costs no memory, needs no spawning or recycling, and is
// identical from every camera without anything being synchronised. The CPU
// never hears about it.
//
// A DDA AND NOT A FIXED-STEP MARCH, and the arithmetic is the argument: a
// flake is one voxel in a cell nearly nine times its width, so a step fine
// enough to land on one would be ~260 per pixel. Walking cell to cell and
// testing each flake EXACTLY is about thirty iterations for the same answer.
//
// THE FALL IS INSIDE THE CELL. Each flake descends through its own cell and
// wraps, so the lattice itself never moves -- which is what keeps the field
// seamless and stops the whole sky shearing when the clock wraps.
// ---------------------------------------------------------------------------
static const float kFlakeCellM = 0.85f;   // one flake to this much air
static const float kFlakeHalfM = 0.05f;   // ...and it is ONE VOXEL across: 10 cm
static const float kFlakeRangeM = 22.0f;  // past this the march stops
static const int kFlakeSteps = 30;        // cells walked at most
static const float kFlakeFallMS = 1.7f;   // metres a second, straight down
static const float kFlakeDriftM = 0.35f;  // ...and how far the wind leans it
// ...AND HOW MANY CELLS CARRY ONE. Raised from a quarter once the march
// stopped testing each cell's NEIGHBOURS: that sweep was finding flakes in
// cells the ray never entered, so it was inflating the apparent density by
// about three. Removing it was right -- the DDA is exact -- and this is the
// density that sweep had been faking, asked for honestly.
// ...AND A THIRD OF THEM. 0.70 was measured on screen and is a blizzard you
// cannot see the wood through; a third is heavy snow with the hillside still
// legible behind it.
static const float kFlakeFull = 0.22f;
// HOW CLOSE A FLAKE MAY BE DRAWN -- see the cull that reads it.
static const float kFlakeNearM = 1.0f;

struct FlakeHit
{
    bool hit;
    float t;
    float3 p;
    float3 n;
};

// HOW FAR THE WIND HAS PUSHED THE WHOLE FIELD, this instant. A function of
// the clock alone, so it is the same offset for every flake in the sky --
// which is what lets the march subtract it from the RAY once instead of
// adding it to each flake and then hunting for flakes in neighbouring cells.
float2 flakeLean()
{
    return float2(sin(gParams.snowTime * 0.6f), cos(gParams.snowTime * 0.41f)) *
           kFlakeDriftM;
}

uint flakeHash(int3 c)
{
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u + uint(c.z) * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

// Where the flake belonging to this cell is, right now.
// -- A FLAKE DOES NOT MOVE. THE FIELD DOES. -------------------------------
//
// (user 2026-09-20: "stop making the snow flicker" -- twice.)
//
// EACH FLAKE USED TO FALL THROUGH ITS OWN CELL AND WRAP BACK TO THE TOP,
// which is the flicker and it is not subtle: the cell is 0.85 m and the fall
// is 1.7 m/s, so EVERY flake in the sky teleported a cell upwards twice a
// second. A motion vector cannot help with that -- the flake genuinely is
// somewhere else -- and with thousands on screen the popping never stops.
//
// So the lattice is STATIC and the ray is moved through it instead, exactly
// as the wind is handled: a flake is a fixed point, the field slides down
// past the camera for ever, and there is no wrap to see. The offset is split
// into whole cells and a remainder -- the whole cells go into the cell INDEX,
// where an int carries them exactly, and only the remainder moves the ray.
// Without that split the offset grows without bound and the field loses
// precision after a few hours of snow.
//
// jy IS WHY THEY ARE NOT ALL ON ONE SHELF. With no vertical jitter every
// flake sits at the same height in its cell and the sky comes out in layers.
float3 flakeAt(int3 c)
{
    const uint h = flakeHash(c);
    const float jx = float(h & 0xFFu) * (1.0f / 255.0f);
    const float jz = float((h >> 8) & 0xFFu) * (1.0f / 255.0f);
    const float jy = float((h >> 16) & 0xFFu) * (1.0f / 255.0f);
    const float fall = 1.0f - jy;
    // NO LEAN IN HERE -- see flakeLean. It used to be a sine of the clock AND
    // the cell's own y, which meant a flake could sit outside the cell that
    // owns it, which meant the march had to test the neighbours either side
    // of every cell it walked. That is three times the work for a wind that
    // blows every flake the same way anyway.
    return float3((float(c.x) + jx) * kFlakeCellM,
                  (float(c.y) + 1.0f - fall) * kFlakeCellM,
                  (float(c.z) + jz) * kFlakeCellM);
}

// HOW FAR A FLAKE TRAVELLED SINCE THE LAST FRAME -- see the motion vector
// note where this is used. Every flake in the sky moves by the same vector:
// the fall is a constant and the wind is a function of the clock alone, so
// this needs no knowledge of WHICH flake it is asked about.
//
// EXACT NOW, not almost. While each flake fell inside its own cell this was
// a half-truth -- right until the flake wrapped, which it did twice a second.
// The field is a rigid body: every flake in the sky moves by this one vector,
// every frame, with nothing to except.
float3 flakeMoved()
{
    const float2 now = flakeLean();
    const float dt = max(0.0f, gParams.snowStep);
    const float t0 = gParams.snowTime - dt;
    const float2 was = float2(sin(t0 * 0.6f), cos(t0 * 0.41f)) * kFlakeDriftM;
    return float3(now.x - was.x, -kFlakeFallMS * dt, now.y - was.y);
}

// The nearest flake along [0, tMax), walked cell by cell.
FlakeHit flakeNearest(float3 o, float3 d, float tMax)
{
    FlakeHit out_;
    out_.hit = false;
    out_.t = tMax;
    out_.p = float3(0.0f);
    out_.n = float3(0.0f, 1.0f, 0.0f);
    if (gParams.snowFall <= 0.0f) return out_;

    const float reach = min(tMax, kFlakeRangeM);
    if (reach <= 0.0f) return out_;

    // HOW MANY CELLS CARRY A FLAKE AT ALL. Thinning the lattice is what
    // starting and stopping a storm looks like -- see V6Params::snowFall.
    //
    // kFlakeFull IS A QUARTER AND NOT ALL OF THEM. A flake in EVERY cell is
    // one per 0.61 m^3, and looking up through twenty-six metres of that is a
    // solid ceiling -- captured, and it read as a wall rather than as
    // weather. A quarter is one flake per 2.4 m^3, which is heavy snow you
    // can still see the sky through.
    const uint keep = uint(saturate(gParams.snowFall) * kFlakeFull * 255.0f);

    // THE WIND IS TAKEN OUT OF THE RAY, NOT PUT INTO THE FIELD. Moving the
    // origin the other way is exactly equivalent -- the lattice is infinite,
    // so a field pushed east and a ray pushed west meet in the same places --
    // and it keeps every flake inside the cell that owns it, which is what
    // makes one test per step correct.
    const float2 wind = flakeLean();
    // THE FALL, SPLIT -- see flakeAt. The remainder moves the ray; the whole
    // cells are added to the index at the bottom of this function, where they
    // cost nothing and never lose precision.
    const float fallM = gParams.snowTime * kFlakeFallMS;
    const float fallCellsF = floor(fallM / kFlakeCellM);
    const int fallCells = int(fallCellsF);
    const float fallFrac = fallM - fallCellsF * kFlakeCellM;
    o -= float3(wind.x, -fallFrac, wind.y);
    int3 c = int3(floor(o / kFlakeCellM));
    const int3 stepI = int3(d.x < 0.0f ? -1 : 1, d.y < 0.0f ? -1 : 1, d.z < 0.0f ? -1 : 1);
    // A ray exactly along an axis has no crossing on the others; a huge tNext
    // is the standard way to say "never" without a branch per axis per step.
    const float3 inv = float3(abs(d.x) < 1e-6f ? 1e30f : 1.0f / d.x,
                              abs(d.y) < 1e-6f ? 1e30f : 1.0f / d.y,
                              abs(d.z) < 1e-6f ? 1e30f : 1.0f / d.z);
    float3 tNext;
    tNext.x = ((float(c.x + max(stepI.x, 0)) * kFlakeCellM) - o.x) * inv.x;
    tNext.y = ((float(c.y + max(stepI.y, 0)) * kFlakeCellM) - o.y) * inv.y;
    tNext.z = ((float(c.z + max(stepI.z, 0)) * kFlakeCellM) - o.z) * inv.z;
    const float3 tDelta = abs(float3(kFlakeCellM, kFlakeCellM, kFlakeCellM) * inv);

    float t = 0.0f;
    for (int i = 0; i < kFlakeSteps && t < reach; ++i)
    {
        // -- do/while(false), AND IT IS LOAD-BEARING --------------------
        //
        // THE TESTS BELOW BAIL WITH `continue` and there has to be something
        // for them to continue. This was a `for k = -1..1` sweep over the
        // neighbouring cells; taking the sweep out and leaving a plain block
        // silently re-pointed every one of those at the DDA loop -- so the
        // first cell that held no flake skipped the ADVANCE, and the march
        // spent all thirty steps re-testing the cell it started in. It
        // compiled, it ran, and it drew no snow at all.
        //
        // A do/while(false) is the idiom for "a block you can jump out of":
        // continue goes to the condition, the condition is false, and control
        // lands on the advance below, which is what the sweep used to do.
        do
        {
            // THE WHOLE CELLS THE FIELD HAS FALLEN, carried in the index so
            // the ray offset stays inside one cell for ever.
            const int3 cc = int3(c.x, c.y + fallCells, c.z);
            if ((flakeHash(cc) >> 24) >= keep) continue;
            const float3 fp = flakeAt(cc);
            // -- A VOXEL, NOT A BALL -------------------------------------
            //
            // (user 2026-09-20: "make the snowflakes actual 10cm voxels
            //  instead of circles.")
            //
            // A SPHERE WAS THE CHEAPER TEST AND THE WRONG SHAPE. Everything
            // else in this world is a cube of exactly this size, and a
            // rounded flake is the one object in frame that does not belong
            // to the grid -- which is the whole look. The slab test is three
            // more lines and no more expensive in any way that matters.
            //
            // AXIS-ALIGNED, LIKE EVERY OTHER VOXEL. A tumbling flake would
            // want an oriented box and a rotation per cell per step; snow
            // falling flat is what the rest of the world looks like.
            const float3 lo3 = fp - kFlakeHalfM;
            const float3 hi3 = fp + kFlakeHalfM;
            const float3 t0 = (lo3 - o) * inv;
            const float3 t1 = (hi3 - o) * inv;
            const float3 tsm = min(t0, t1);
            const float3 tbg = max(t0, t1);
            const float tEnter = max(max(tsm.x, tsm.y), tsm.z);
            const float tExit = min(min(tbg.x, tbg.y), tbg.z);
            if (tExit < tEnter || tExit <= 0.0f) continue;
            const float hitT = tEnter;
            // -- NOTHING HITS YOU IN THE FACE ------------------------
            //
            // A flake born at the eye is a 10 cm cube a hand's breadth from
            // the lens, which fills a quarter of the screen with flat white --
            // captured, and it reads as a graphical fault rather than as
            // weather. v1 culls the same case in the same place ("a flake
            // that reaches the eye hits your face"). One metre is past the
            // near plane and past anything the player can be inside of.
            if (hitT <= kFlakeNearM || hitT >= out_.t) continue;
            out_.hit = true;
            out_.t = hitT;
            // ...AND BACK INTO THE WORLD, because `o` was shifted above.
            out_.p = o + d * hitT + float3(wind.x, -fallFrac, wind.y);
            // WHICH FACE, from which slab was the last to open -- the
            // standard read, and it is what makes a cube light like a cube
            // instead of like a ball with a flat shader on it.
            out_.n = (tEnter == tsm.x) ? float3(d.x < 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f)
                   : (tEnter == tsm.y) ? float3(0.0f, d.y < 0.0f ? 1.0f : -1.0f, 0.0f)
                                       : float3(0.0f, 0.0f, d.z < 0.0f ? 1.0f : -1.0f);
        } while (false);
        // ...and on to the next cell.
        if (tNext.x < tNext.y && tNext.x < tNext.z) { t = tNext.x; tNext.x += tDelta.x; c.x += stepI.x; }
        else if (tNext.y < tNext.z)                 { t = tNext.y; tNext.y += tDelta.y; c.y += stepI.y; }
        else                                        { t = tNext.z; tNext.z += tDelta.z; c.z += stepI.z; }
        // A flake already found nearer than the next cell boundary is the
        // answer -- nothing further along the ray can beat it.
        if (out_.hit && out_.t < t) break;
    }
    return out_;
}

// The nearest lit glyph pixel along [0, tMax), or no hit.
HoloHit holoNearest(float3 o, float3 d, float tMax)
{
    HoloHit out_;
    out_.hit = false;
    out_.t = tMax;
    out_.p = float3(0.0f);
    out_.n = float3(0.0f, 0.0f, 1.0f);
    out_.emit = float3(0.0f);

    [unroll]
    for (int s = 0; s < kHoloSlots; ++s)
    {
        const V2Holo hg = gParams.holo[s];
        // cell IS the on switch -- see the note on V2Tracer::clearHolos. In the
        // wood all three are zero and this is where every camera ray turns back.
        if (hg.cell <= 0.0f || hg.count == 0u)
            continue;

        const float3 n = cross(hg.right, hg.up);
        const float dn = dot(d, n);
        // Edge on. Not a special case worth handling: a plane seen exactly edge
        // on covers no pixels, so the honest answer is that it is not there.
        if (abs(dn) < 1e-6f)
            continue;
        const float t = dot(hg.org - o, n) / dn;
        if (t <= 1e-4f || t >= out_.t)
            continue;

        // Into the block's own frame. org is the TOP-LEFT corner, so v counts
        // DOWNWARD and the glyph rows are in the order holotext.h draws them.
        const float3 lp = o + d * t - hg.org;
        const float u = dot(lp, hg.right) / hg.cell;
        const float v = -dot(lp, hg.up) / hg.cell;
        if (v < 0.0f || v >= float(kHoloRows) || u < 0.0f)
            continue;

        const int cell = int(u);
        const int gi = cell / kHoloAdvance;
        if (gi >= int(hg.count))
            continue;
        const int cx = cell - gi * kHoloAdvance;
        if (cx >= kHoloCols)
            continue;   // the blank column that separates two glyphs
        const int cy = int(v);
        if ((holoGlyphBits(hg, gi) >> uint(cy * kHoloCols + cx) & 1u) == 0u)
            continue;

        out_.hit = true;
        out_.t = t;
        out_.p = o + d * t;
        // TOWARD THE EYE, WHICHEVER SIDE IT IS. The quad is two-sided -- it is a
        // hologram, and the room is small enough to walk behind one -- and a
        // normal pointing away would hand the denoiser a back-facing surface.
        out_.n = (dn < 0.0f) ? n : -n;
        out_.emit = hg.tint;
    }
    return out_;
}
