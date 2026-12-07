// ---------------------------------------------------------------------------
// BlockyClouds.slang -- THE BLOCKY CLOUDS (test.bat only, [J] flips them with the Cumulus ones -- render/tracer.cpp).
//
// User 2026-12-06: "can you import these clouds into our c++ voxelbit" -- bitclient's blocky clouds (Complementary
// Reimagined's style with Rethinking Voxels' map, double thick). Their code and map are Complementary's (Complementary
// License Agreement: shader packs only, everything else "All Rights Reserved"), so NONE of it is here. This is our own
// code and our own map, made to look like them:
// - A GRID OF CELLS, each cloud or clear (render/tracer.cpp makeBlockyMap: 512 x 512, R8, wrapping -- 11% cloud and
//   clumped over ~3 cells like the bitclient sky, from our own value noise + white noise);
// - each cloud cell a slab of the deck, 0.84 of a cell thick, centred 0.42 cells over the Cumulus floor (cuLo);
// - ROUNDED where a cloud cell meets a clear one: the cells' values are blended across a band 1/4 of a cell wide at
//   every edge, and the cloud is where the blend beats a threshold that rises toward the slab's top and bottom -- the
//   edges round over, neighbouring cloud cells merge into one cloud;
// - a coarse field (~6 cells) makes some clouds' edges rounder than others';
// - lit by height in the cloud (dark base, bright top), shaded where more cloud lies toward the sun, faded into the
//   horizon haze by distance (Cumulus.slang's fade) and out at 30 km.
// Opaque: the first surface the ray meets, found by marching and then halving the last step.
// ---------------------------------------------------------------------------
#pragma once

Texture2D<float2> gBlockyMap;   // x: 1 = a cloud cell; y: its cloud's height, 0..1 (512 x 512, wraps -- tracer.cpp makeBlockyMap)
static const int BC_MAP = 512;
static const float BC_ROUND = 0.2f;     // (rounder than 0.125 -- the bitclient shot's cubes are pillows)   // the blend band, each side of a cell's edge (a quarter of a cell in all)
// THE CELL (user 2026-12-06, a bitclient shot: "here a reference image of what we want"): 250 m -- a sixth of the deck's
// height over the lake, as bitclient's 20-block cells sit ~120 blocks over the player (400 m looked far too big)
static const float BC_CELL_M = 250.0f;
float bcCellM(float given) { return given > 1.0f ? given : BC_CELL_M; }
// gone by 160 cells out (bitclient's 4000 blocks over 20-block cells is 200; the haze has most of them by then)
static const float BC_FADE_CELLS = 160.0f;
static const float BC_GAIN = 0.45f;   // the cloud's own light, before the sky is mixed in

float bcCell(int2 c) { return gBlockyMap.Load(int3(c & (BC_MAP - 1), 0)).x; }

// THE CLOUD'S HEIGHT (user 2026-12-06: "give the clouds more height variation instead of being on the same y level" /
// "keep the shape of the clouds, just move the entire object up or down the y axis" / "dont change the shape"): every cell
// of one cloud carries the same height (the map's second byte), so the whole cloud moves up or down, its shape untouched.
// Any 2 x 2 cells round a point are one cloud's or clear (makeBlockyMap joins corners too), so the height is any cloud
// cell's among them. -1..1, times BC_LIFT half-depths.
// THE DECK'S HEIGHT (user 2026-12-06: "I want you to put the clouds 50% higher in the sky" / "the blocky ones"): its
// middle 1.5 x as high over the map's median ground (Cumulus's floor, cuLo, is 160 m over it -- tracer.cpp kDeckOverMidM)
static const float BC_OVER_GROUND = 2.25f;   // (1.5, then "make the boxy clouds 50% higher still" -- 1.5 x 1.5)
float bcDeckMid(float cuFloor, float cell) { const float g = cuFloor - 160.0f; return g + BC_OVER_GROUND * (cuFloor + 0.42f * cell - g); }
static const float BC_LIFT = 2.6f;   // (h is 0.42 of a cell -- so +-1.1 cells, ~270 m)
float bcLift(float2 u)
{
    const int2 c = int2(floor(u - 0.5f));
    float l = 0.0f;
    [unroll]
    for (int j = 0; j < 4; ++j)
    {
        const float2 m = gBlockyMap.Load(int3((c + int2(j & 1, j >> 1)) & (BC_MAP - 1), 0));
        if (m.x > 0.5f) l = m.y;
    }
    return l > 0.0f ? l * 2.0f - 1.0f : 0.0f;
}

// The cloud's value at a point of the deck, u in cells (world): the 2 x 2 cells around it blended across their edges
float bcValue(float2 u)
{
    const float2 v = u - 0.5f;
    const float2 i = floor(v);
    const float2 f = v - i;
    const float2 w = smoothstep(0.5f - BC_ROUND, 0.5f + BC_ROUND, f);
    const int2 c = int2(i);
    const float a = lerp(bcCell(c), bcCell(c + int2(1, 0)), w.x);
    const float b = lerp(bcCell(c + int2(0, 1)), bcCell(c + int2(1, 1)), w.x);
    return lerp(a, b, w.y);
}

// The coarse field: the map itself, blown up 6 x -- SMOOTH everywhere (user 2026-12-06, a shot of lines down a cloud's
// side: "also fix the columns in the clouds ... it should be smooth": it was read once per cell, so it stepped at every
// cell's edge and each step was a seam). Now the 2 x 2 texels round the point, blended with smoothstep weights.
float bcBig(float2 u, SamplerState samp)
{
    const float2 v = u / 6.0f + 0.31f * float(BC_MAP) - 0.5f;
    const float2 i = floor(v);
    const float2 f = v - i;
    const float2 w = f * f * (3.0f - 2.0f * f);
    const int2 c = int2(i);
    const float a = lerp(bcCell(c), bcCell(c + int2(1, 0)), w.x);
    const float b = lerp(bcCell(c + int2(0, 1)), bcCell(c + int2(1, 1)), w.x);
    return lerp(a, b, w.y);
}

// How far inside a cloud (> 0 inside): y = height over the deck's middle, h = half the deck's depth
float bcField(float2 u, float y, float h, SamplerState samp)
{
    const float n = bcValue(u) + (bcBig(u, samp) - 0.5f) * 0.5f;
    float k = max(abs(y - bcLift(u) * BC_LIFT * h) / h, 0.001f);   // (no cap: past its own top and bottom k^8 soars, the field goes negative)
    k = k * k; k = k * k; k = k * k;
    return n - (k * 0.5f + 0.25f);
}
bool bcInside(float2 u, float y, float h, SamplerState samp) { return bcField(u, y, h, samp) > 0.0f; }

// The ray (ro, rd: the clip's local frame; origin = its world origin) through the deck, up to maxT. rgb premultiplied, a
// its opacity; tCloud where it met the cloud.
float4 blockyMarch(float3 ro, float3 rd, float3 sunDir, float3 sunC, float3 ambC, float3 hazeC, float windT, float dither,
                   float maxT, float2 origin, float cell, float deckMid, SamplerState samp, out float tCloud)
{
    tCloud = -1.0f;
    const float h = 0.42f * cell;
    const float lo = deckMid - h * (1.0f + BC_LIFT), hi = deckMid + h * (1.0f + BC_LIFT);   // (every cloud's height)
    float ta, tb;
    if (abs(rd.y) < 1e-5f)
    {
        if (ro.y < lo || ro.y > hi) return float4(0.0f, 0.0f, 0.0f, 0.0f);
        ta = 0.0f;
        tb = BC_FADE_CELLS * cell;
    }
    else
    {
        const float t0 = (lo - ro.y) / rd.y, t1 = (hi - ro.y) / rd.y;
        ta = max(min(t0, t1), 0.0f);
        tb = max(t0, t1);
    }
    tb = min(tb, min(maxT, ta + BC_FADE_CELLS * cell));
    if (tb <= ta) return float4(0.0f, 0.0f, 0.0f, 0.0f);

    // world cells: the clip's frame + its origin, drifting with the wind along x (as Cumulus.slang's 9 m a unit)
    const float2 off = float2(origin.x + windT * 9.0f, origin.y);
    const float inv = 1.0f / cell;
    float t = ta;
    float step0 = cell / 6.0f;
    float tIn = -1.0f, tOut = ta;
    t += step0 * dither;
    [loop]
    for (int i = 0; i < 320 && t < tb; ++i)
    {
        const float3 p = ro + rd * t;
        if (bcInside((p.xz + off) * inv, p.y - deckMid, h, samp)) { tIn = t; break; }
        tOut = t;
        t += max(step0, t * 0.004f);
    }
    if (tIn < 0.0f) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    // the surface: halve the last step six times
    [unroll]
    for (int j = 0; j < 6; ++j)
    {
        const float tm = 0.5f * (tIn + tOut);
        const float3 p = ro + rd * tm;
        if (bcInside((p.xz + off) * inv, p.y - deckMid, h, samp)) tIn = tm; else tOut = tm;
    }
    const float3 p = ro + rd * tIn;
    const float2 u = (p.xz + off) * inv;

    // THE LIGHT (user 2026-12-06: "the clouds in test.bat lack depth. the shading is off" -- every face came out the same
    // white: the light went by height alone, and the sky's 1.6 x dome lit the undersides as brightly as the tops). Now:
    // - THE FACE: the surface's direction from the field's slope (sides flat, tops up, the rounded edges between);
    // - THE SUN by how square it meets the face, and only where no cloud lies between (8 steps toward it, 2 cells);
    // - THE SKY by how much of it the face sees: a top all of it, a side half, an underside a little.
    const float hf = saturate((p.y - deckMid - bcLift(u) * BC_LIFT * h + h) / (2.0f * h));   // (in its own cloud)
    const float e = 0.04f;   // (cells; the slope's step)
    const float ey = e * cell;
    const float f0 = bcField(u, p.y - deckMid, h, samp);
    // (each the change over its step, per cell)
    const float3 grad = float3(bcField(u + float2(e, 0.0f), p.y - deckMid, h, samp) - f0,
                               bcField(u, p.y + ey - deckMid, h, samp) - f0,
                               bcField(u + float2(0.0f, e), p.y - deckMid, h, samp) - f0) * (1.0f / e);
    const float3 nrm = dot(grad, grad) > 1e-10f ? -normalize(grad) : float3(0.0f, 1.0f, 0.0f);
    // THE CLOUD TOWARD THE SUN, read off the smooth map -- not marched. (Every march toward the sun left marks: counted whole
    // it banded, from a per-pixel start it speckled, summed softly it left faint lines, and the exact way out scalloped where
    // the ray skimmed a rounded edge -- user: "smooth the shading out", "I still see lines", "try again".) The map's
    // blend is smooth, so this is: how much cloud lies 0.3-1.2 cells sunward of here, less the higher up the cloud.
    const float2 sd = normalize(sunDir.xz + float2(1e-5f, 0.0f));
    float ahead = 0.0f;
    [unroll]
    for (int k = 1; k <= 4; ++k) ahead += bcValue(u + sd * (0.3f * float(k)));
    const float vis = 1.0f - 0.6f * saturate(ahead * 0.25f) * (1.0f - hf * hf);
    const float ndl = dot(nrm, sunDir);
    const float3 direct = sunC * (CU_GAIN * 0.33f * (0.04f + 0.96f * saturate(ndl * 0.85f + 0.15f) * vis));   // (no floor: the sun is strong enough that even 10% lit the undersides white)
    const float sky = lerp(0.68f, 1.0f, saturate(nrm.y * 0.5f + 0.5f)) * (0.8f + 0.2f * hf);
    // (the sky's blue on what faces up, a grey of the same strength -- the ground's bounce -- on what faces down)
    const float3 ambFace = lerp(dot(ambC, float3(0.2126f, 0.7152f, 0.0722f)).xxx, ambC, saturate(nrm.y * 0.5f + 0.5f));
    const float3 amb = ambFace * (CU_AMB * sky);
    // (THE LEVEL, against the bitclient shot: there a lit top reads ~200, a side ~168, an underside ~140 over a sky of ~125;
    //  here every face read ~225 -- clipped white, so no face showed its shade)
    float3 col = (direct + amb) * BC_GAIN;

    // BITCLIENT'S SOFTNESS: every cloud half the sky behind it even up close (its colour mixed toward the sky by 0.707 x
    // its fog factor, that factor 0.707 near) -- the pale, low-contrast, faintly lilac look -- more of the sky further out,
    // and its opacity falling off over the last quarter of the reach
    const float fadeM = BC_FADE_CELLS * cell;
    const float dxz = length(rd.xz) * tIn;
    const float r = saturate((fadeM - dxz) / fadeM);
    const float fog = r * r * 0.707f;
    col = lerp(hazeC, col, fog * 0.707f);
    const float alpha = sqrt(min(r, 0.75f) * 1.33333f);
    tCloud = tIn;
    return float4(col * alpha, alpha);
}
