// ---------------------------------------------------------------------------
// WaterSimClip.cs.slang -- THE SIMULATED WATER WRITTEN INTO THE GROUND'S COLUMNS.
//
// (user 2026-11-30: "I want you to simulate flowing water on water.bat" -- to clean up the walls where two waters stand at
// different levels.) The renderer reads a lake from the clip ground's texels (gClipH: a wet column's depth in voxels), in
// a dozen places -- the walk, the bed's shading, "is this ray under water", the refraction. A surface drawn from the sim
// near the camera alone left all of them on the old water: the low strip stayed a pit. So every frame, after the clip's
// uploads and the sim's step, the sim's water IS the columns' water inside its square:
//
//   toClip -- each sim column's level-0 texel: wet to the sim's surface (rounded to a voxel) where the sim holds water;
//             dry sand where the sim drained a column that had water at rest. A column the sim never had water in at rest
//             and has none in now is left exactly as the clip made it (the clip knows water the sim does not).
//   toMip  -- the max-mips over the square, one level at a time: a block's tallest top (water included, bits 0..14) is
//             raised to its children's, never lowered (a block left too tall only costs the walk a descent).
//
// (Texel layout: TraceGround.slang gTexWet / gTexWater -- ClipGround::texelWet / texelWater.)
// ---------------------------------------------------------------------------

Texture2D<float> gSimBed;      // bed surface, metres over the datum
Texture2D<float> gSimDepth;    // the water's depth now, metres
Texture2D<float> gSimRest;     // the still depth, metres
RWTexture2DArray<uint> gMipLo; // toClip: level 0's columns (mip 0, slice 0). toMip: the finer mip
RWTexture2DArray<uint> gMipHi; // toMip: the mip being raised

cbuffer ClipCB
{
    float2 gOrigin;   // the sim square's corner, local metres
    float gCell;      // metres a sim column (= a level-0 column)
    uint gRes;        // sim columns a side
    float2 gL0;       // level 0's corner, local metres
    uint gN;          // texels a side at mip 0
    uint gLoMip;      // toMip: the finer mip's number (0: columns)
    int2 gOff0;       // level 0's offset into its aligned block (gClipOff[0])
    int2 gU0;         // toMip: the first block (unmasked) of the square at the coarser mip
    uint gCount;      // toMip: blocks a side to raise
    uint gDimLo;      // toMip: texels a side at the finer mip
    uint gDimHi;      //        ...and at the coarser
    uint gPad;
};

static const uint kFamWater = 7u, kFamSand = 4u, kFamCanopy = 6u;

uint texWater(uint v) { return ((v >> 19) & 7u) == kFamWater ? (((v >> 22) & 1023u) | (((v >> 16) & 7u) << 10)) : 0u; }

[numthreads(16, 16, 1)]
void toClip(uint3 id: SV_DispatchThreadID)
{
    const int2 c = int2(id.xy);
    if (c.x >= int(gRes) || c.y >= int(gRes)) return;
    const float2 p = gOrigin + (float2(c) + 0.5f) * gCell;
    const float2 q = (p - gL0) / gCell;
    if (any(q < 0.0f) || any(q >= float(gN))) return;   // (outside level 0's square: the next level's, left alone)
    const int3 col = int3((int2(floor(q)) + gOff0) & int(gN - 1u), 0);
    const uint hv = gMipLo[col];
    const uint fam = (hv >> 19) & 7u;
    if (fam == kFamCanopy) return;
    const uint ground = hv & 0xFFFFu;
    const float d = gSimDepth.Load(int3(c, 0));
    // (the sim's bed is the top voxel's INDEX -- VoxelTerrain::heightVox, ClipGround::topVox = top - 1 -- a voxel under the
    //  ground's surface the texel holds: + 1)
    const int surf = int(round((gSimBed.Load(int3(c, 0)) + d) / gCell)) + 1;
    const int w = surf - int(ground);
    uint nv = hv;
    // (only where there was water -- the clip's or the sim's at rest: a beach column the clip keeps dry under the lake's
    //  level took the flow as puddles in the sand)
    if (d > 0.003f && w >= 1 && (fam == kFamWater || gSimRest.Load(int3(c, 0)) > 0.0f))
    {
        const uint wu = uint(min(w, 8191));
        nv = ground | (kFamWater << 19) | ((wu & 1023u) << 22) | (((wu >> 10) & 7u) << 16);
    }
    else if (fam == kFamWater && gSimRest.Load(int3(c, 0)) > 0.0f)
        nv = ground | (kFamSand << 19);   // (drained by the flow: its bed, dry)
    if (nv != hv) gMipLo[col] = nv;
}

[numthreads(16, 16, 1)]
void toMip(uint3 id: SV_DispatchThreadID)
{
    if (id.x >= gCount || id.y >= gCount) return;
    const int2 u = gU0 + int2(id.xy);
    uint best = 0u;
    [unroll]
    for (int k = 0; k < 4; ++k)
    {
        const int2 ch = (u * 2 + int2(k & 1, k >> 1)) & int(gDimLo - 1u);
        const uint v = gMipLo[int3(ch, 0)];
        const uint top = gLoMip == 0u ? (v & 0xFFFFu) + texWater(v) : (v & 0x7FFFu);
        best = max(best, top);
    }
    const int3 t = int3(u & int(gDimHi - 1u), 0);
    const uint hv = gMipHi[t];
    if (min(best, 0x7FFFu) > (hv & 0x7FFFu)) gMipHi[t] = (hv & ~0x7FFFu) | min(best, 0x7FFFu);
}
