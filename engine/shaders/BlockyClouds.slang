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
static const float BC_ROUND = 0.3f;     // (rounder than 0.125 -- the bitclient shot's cubes are pillows)   // the blend band, each side of a cell's edge (a quarter of a cell in all)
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
static const float BC_OVER_GROUND = 3.515625f;   // (1.5, then "make the boxy clouds 50% higher still" -- 1.5 x 1.5, then 12-07 "make the clouds 25% higher in the sky" -- x 1.25, then 12-09 "also raise the clouds on the y axis by 25%" -- x 1.25 again)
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
    // (smootherstep -- its bend, too, starts from nothing at the band's ends: no crease where a rounded edge meets a face)
    const float2 g = saturate((f - (0.5f - BC_ROUND)) / (2.0f * BC_ROUND));
    const float2 w = g * g * g * (g * (g * 6.0f - 15.0f) + 10.0f);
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

// ROUNDED BOXES (user 2026-12-07: "we just want rounded rectangular prism and cube shaped clouds"), then COMBINED ("make
// more variants of clouds still using the cube and rectangular prism. just like it was earlier. combine shapes to make new
// shaped clouds"). Each region of BC_REGION x BC_REGION cells holds one cloud or none, at a spot and a height of its own
// (+-BC_LIFT half-depths, as before), made of up to BC_PARTS rounded boxes: a main box (sides 1-4 cells, or a cube ~a
// cell each way) and 0-3 more (prisms or cubes) set half into the side of the main box or of the box before them -- so
// L's, T's, crosses, chains, a cube on a slab's end; now and then one a step higher. Every box as thick as the clouds were
// (0.84 of a cell), every edge rounded over BC_RADIUS as a squircle (the 3-norm: its bend starts from nothing where it
// meets a flat face, so no crease -- "those are obvious edges"), the boxes joined with a fillet BC_BLEND wide (no seam).
// Every box keeps BC_MARGIN clear of its region's edge, so a distance to the nearest cloud is cheap (the own cloud, or
// the way out of the region plus the margin) and the ray steps by it -- no skipped edges.
static const float BC_REGION = 8.0f;    // (cells a side; 7 until 12-07 -- see BC_MARGIN)
static const float BC_MARGIN = 1.0f;    // (cells; 0.3 until 12-07: two clouds at different heights sat ~0.6 cell apart, and from above the lower one tucked under the higher one's edge -- user "theres a gap here ... remove this")
static const float BC_HALF_Y = 0.42f;   // (cells: half the thickness)
static const float BC_RADIUS = 0.3f;    // (cells: the rounding, under the half thickness)
// [L]'S CLOUDS PAGE (user 2026-12-07: "can you give me a cloud setting on the l panel. list all the cloud toggles there"):
// each switch a bit of gBcOff -- SET MEANS OFF, so 0 is every one on (CumulusComposite sets it from gBlocky's upper bits;
// ui/app_gui.cpp's clouds page and render/tracer.cpp's gBlockyCloudOff)
static const uint BC_OFF_SEE = 1u;       // see-through (25%)
static const uint BC_OFF_ROUND = 2u;     // rounded edges
static const uint BC_OFF_COMBINE = 4u;   // combined shapes (else one box each)
static const uint BC_OFF_GROW = 8u;      // grow and shrink
static const uint BC_OFF_LIFT = 16u;     // height variety
static const uint BC_OFF_UNDER = 32u;    // dark undersides
static const uint BC_OFF_RIM = 64u;      // sun rim
static const uint BC_OFF_SHADE = 128u;   // sun shading (the cloud toward the sun)
static const uint BC_OFF_SOFT = 256u;    // sky blend (bitclient's softness)
static const uint BC_OFF_FOG = 512u;     // fly-through fog
static uint gBcOff = 0u;
float bcR() { return (gBcOff & BC_OFF_ROUND) != 0u ? 0.04f : BC_RADIUS; }
static const float BC_BLEND = 0.25f;    // (cells: the fillet where two boxes meet)
static const float BC_COVER = 1.0f;     // (the share of regions with a cloud; 0.65 until 12-07 -- user: "can you add more clouds to the sky" / "increase cloud density by 25% in earth.bat": x1.25 = 0.8125; 12-09 "increase the cloud density by 25%" again: 1.0, every region -- x1.23, as far as this goes; the clouds already there stay put)
static const float BC_CUBES = 0.3f;     // (the share of boxes that are cubes)
static const float BC_STEP_UP = 0.0f;   // (0.2 was: a box one unit higher -- seen from above its side read as a gap, user 12-07 "theres a gap here ... remove this")
static const int BC_PARTS = 4;
// GROWING AND SHRINKING (user 2026-12-07: "Clouds that grow and shrink: every minute or so a cloud gains or loses one cube,
// so the sky slowly changes shape ... do this"): every cloud has BC_GROW spots for one more unit cube, each out of a side
// of one of its boxes (one unit into it, no seam; never a spot already cloud, nor one that would only touch another box or
// spot -- a groove). Every BC_TURN_S one spot takes its turn and is rolled again, a cube or none (half and half) -- so a
// cloud changes about once a minute -- and the cube slides out of the side, or back into it, over BC_GROW_S. Each cloud's
// turns are its own (a start of its own); the clock is the clouds' wind clock (the day cycle's: seconds at 1 x, still
// when the clock is paused).
// EVERY MINUTE, ONE, TWO OR THREE (user 2026-12-07: "remove the 50/50. have the cloud change every once a minute. add more
// variety to the change, it can change one cube or 3 cubes at once. you can also when one cube retracts another grows, not
// always but sometimes"): BC_GROW spots now, and every BC_TURN_S the cloud ALWAYS changes -- one cube in or out (45%), a
// pair (30%: a swap -- one in as the other goes -- when one is out and the other in, else two together), or three (25%).
// Closed form, no history to keep: which are out is a start of the cloud's own, XOR a Gray count (one spot each step) and
// a Gray count over three pairs of spots (a pair each step); the minute's kind says which count steps (one: the first,
// a pair: the second, three: both), the kinds repeating every BC_PLAN minutes per cloud
static const int BC_GROW = 6;
static const int BC_PLAN = 8;
static const int BC_BOXES = BC_PARTS + BC_GROW;
static const float BC_TURN_S = 60.0f;
static const float BC_GROW_S = 4.0f;
static float gBcTime = 0.0f;   // (blockyMarch sets it)

float bcRand(int2 c, uint salt)
{
    uint n = (uint(c.x) * 1597334677u) ^ (uint(c.y) * 3812015801u) ^ (salt * 2654435761u);
    n = (n ^ (n >> 16)) * 2246822519u;
    n = (n ^ (n >> 13)) * 3266489917u;
    n ^= n >> 16;
    return float(n & 0xffffffu) * (1.0f / 16777215.0f);
}
// ONE UNIT IN EVERY CLOUD (user 2026-12-07, a cloud from above: "keep the clouds cubes consistent sizes within the overal
// shape" -- the boxes were any size at any offset, so steps and notches of every size): now every box is a whole number
// of BC_UNIT cubes (as wide as the cloud is thick: a 1 x 1 box is a true cube), on one grid across the region, and an
// added box runs one unit into the box it grows from (no seam) and out 1-3 units -- every step one unit. A step up is a
// box one unit higher, set on top of the one under it. Joined with a plain union (the smooth one raised a lump wherever
// two boxes overlapped).
static const float BC_UNIT = 2.0f * BC_HALF_Y;
// Region g's cloud: its boxes' middles (x, z: cells, world; y: cells over the deck's middle) and half sizes (cells, x 0 =
// none); how many
uint bcGray(uint n) { return n ^ (n >> 1); }
// which of region g's BC_GROW spots are out at minute e (a bit each)
uint bcGrowMask(int2 g, int e)
{
    int cA = 0, cC = 0, pA = 0, pC = 0;
    const int q = e / BC_PLAN, rem = e - q * BC_PLAN;
    [unroll]
    for (int j = 0; j < BC_PLAN; ++j)
    {
        const float r = bcRand(g, 600u + uint(j));
        const int a = r < 0.45f || r >= 0.75f ? 1 : 0;   // (one, or three)
        const int c = r >= 0.45f ? 1 : 0;                 // (a pair, or three)
        cA += a, cC += c;
        if (j >= 1 && j <= rem) pA += a, pC += c;
    }
    const uint nA = uint(q * cA + pA), nC = uint(q * cC + pC);
    const uint ga = bcGray(nA & 63u), gc = bcGray(nC & 7u);   // (the count wrapped first: Gray stays one step apart across the wrap)
    const uint mA = bcRand(g, 610u) < 0.5f ? 1u : 5u, oA = min(uint(bcRand(g, 611u) * 6.0f), 5u);
    const uint mC = bcRand(g, 612u) < 0.5f ? 1u : 5u, oC = min(uint(bcRand(g, 613u) * 6.0f), 5u);
    uint m = min(uint(bcRand(g, 614u) * 64.0f), 63u);
    [unroll]
    for (uint i = 0u; i < 6u; ++i)
        if (((ga >> i) & 1u) != 0u) m ^= 1u << ((i * mA + oA) % 6u);
    [unroll]
    for (uint k = 0u; k < 3u; ++k)
        if (((gc >> k) & 1u) != 0u) m ^= (1u << ((2u * k * mC + oC) % 6u)) | (1u << (((2u * k + 1u) * mC + oC) % 6u));
    return m;
}
int bcPartsMake(int2 g, out float3 pc[BC_BOXES], out float3 pb[BC_BOXES])
{
    [unroll]
    for (int k = 0; k < BC_BOXES; ++k) { pc[k] = float3(0.0f, 0.0f, 0.0f); pb[k] = float3(0.0f, 0.0f, 0.0f); }
    if (bcRand(g, 1u) >= BC_COVER) return 0;
    const int N = int((BC_REGION - 2.0f * BC_MARGIN) / BC_UNIT);   // (units a side, 7)
    const float2 base = float2(g) * BC_REGION + 0.5f * (BC_REGION - float(N) * BC_UNIT);
    const float lift = (gBcOff & BC_OFF_LIFT) != 0u ? 0.0f : (bcRand(g, 2u) * 2.0f - 1.0f) * BC_LIFT * BC_HALF_Y;
    int4 fp[BC_PARTS];   // (each box's units: x0, z0, x1, z1)
    [unroll]
    for (int k = 0; k < BC_PARTS; ++k) fp[k] = int4(0, 0, 0, 0);
    int n = 0;
    [unroll]
    for (int k = 0; k < BC_PARTS; ++k)
    {
        const uint s = 16u * uint(k + 1);
        // (each added box less likely than the one before: 0.65, 0.45, 0.25 -- so ~a third of the clouds are one cube or
        //  one prism: user "sometimes clouds will only be a cube. other times clouds will form a rectangular prism, etc")
        if (k > 0 && ((gBcOff & BC_OFF_COMBINE) != 0u || bcRand(g, s) > 0.85f - 0.2f * float(k))) break;
        const bool cube = bcRand(g, s + 1u) < BC_CUBES;
        const int most = k == 0 ? 5 : 3;
        int w = cube ? 1 : 1 + min(int(bcRand(g, s + 2u) * float(most)), most - 1);
        int d = cube ? 1 : 1 + min(int(bcRand(g, s + 3u) * float(most)), most - 1);
        int4 f;
        float y = lift, hy = BC_HALF_Y;
        if (k == 0)
        {
            const int x0 = min(int(bcRand(g, s + 4u) * float(N - w + 1)), N - w);
            const int z0 = min(int(bcRand(g, s + 5u) * float(N - d + 1)), N - d);
            f = int4(x0, z0, x0 + w, z0 + d);
        }
        else
        {
            const int4 pf = fp[(bcRand(g, s + 6u) < 0.4f) ? k - 1 : 0];
            const int pw = pf.z - pf.x, pd = pf.w - pf.y;
            const float ra = bcRand(g, s + 7u);
            if (bcRand(g, s + 9u) < BC_STEP_UP && pw >= 2 && pd >= 2)
            {
                // a step up: smaller than the box under it, on top of it (reaching down to its middle: no seam)
                w = min(w, pw - 1);
                d = min(d, pd - 1);
                const int x0 = pf.x + min(int(ra * float(pw - w + 1)), pw - w);
                const int z0 = pf.y + min(int(bcRand(g, s + 10u) * float(pd - d + 1)), pd - d);
                f = int4(x0, z0, x0 + w, z0 + d);
                y = lift + BC_HALF_Y;
                hy = 2.0f * BC_HALF_Y;
            }
            else
            {
                // out of a side, one unit into it, sharing at least one unit of that side
                const uint side = min(uint(bcRand(g, s + 8u) * 4.0f), 3u);
                const int z0 = pf.y - (d - 1) + min(int(ra * float(pd + d - 1)), pd + d - 2);
                const int x0 = pf.x - (w - 1) + min(int(ra * float(pw + w - 1)), pw + w - 2);
                if (side == 0u)      f = int4(pf.z - 1, z0, pf.z + w, z0 + d);
                else if (side == 1u) f = int4(pf.x - w, z0, pf.x + 1, z0 + d);
                else if (side == 2u) f = int4(x0, pf.w - 1, x0 + w, pf.w + d);
                else                 f = int4(x0, pf.y - d, x0 + w, pf.y + 1);
            }
        }
        f = clamp(f, int4(0, 0, 0, 0), int4(N, N, N, N));
        // (touching an earlier box without overlapping it -- grown off one box, it can land flush against another -- left a
        //  groove between their rounded edges and a pit where corners met: user "theres a gap here ... remove this". Now it
        //  reaches one unit into that box; a corner-to-corner touch too, over the passes after)
        [unroll]
        for (int pass = 0; pass < 3; ++pass)
        {
            [unroll]
            for (int j = 0; j < BC_PARTS; ++j)
            {
                if (j >= k) break;
                const int4 o = fp[j];
                if (o.z <= o.x || o.w <= o.y) continue;
                const int ox = min(f.z, o.z) - max(f.x, o.x), oz = min(f.w, o.w) - max(f.y, o.y);
                if (ox == 0 && oz >= 0) { if (f.x == o.z) f.x -= 1; else f.z += 1; }
                else if (oz == 0 && ox > 0) { if (f.y == o.w) f.y -= 1; else f.w += 1; }
            }
        }
        fp[k] = f;
        n = k + 1;
        if (f.z <= f.x || f.w <= f.y) continue;   // (clipped away at the region's edge)
        const float2 lo2 = base + float2(f.xy) * BC_UNIT, hi2 = base + float2(f.zw) * BC_UNIT;
        pc[k] = float3(0.5f * (lo2.x + hi2.x), y, 0.5f * (lo2.y + hi2.y));
        pb[k] = float3(0.5f * (hi2.x - lo2.x), hy, 0.5f * (hi2.y - lo2.y));
    }

    // THE CUBES THAT COME AND GO (above)
    if ((gBcOff & BC_OFF_GROW) != 0u) return n;
    // (each spot: a unit out of a side of one of the boxes, one unit into it -- tried in up to three places: never on
    //  cloud already, nor only touching a box or an earlier spot -- a groove)
    int4 cf[BC_GROW];
    uint sd[BC_GROW];
    [unroll]
    for (int c = 0; c < BC_GROW; ++c) cf[c] = int4(0, 0, 0, 0), sd[c] = 0u;
    [unroll]
    for (int c = 0; c < BC_GROW; ++c)
    {
        [unroll]
        for (int tr = 0; tr < 3; ++tr)
        {
            const uint s = 300u + 16u * uint(c) + 128u * uint(tr);
            const int pi = min(int(bcRand(g, s) * float(n)), n - 1);
            const int4 pf = fp[pi];
            if (pf.z <= pf.x || pf.w <= pf.y) continue;
            const uint side = min(uint(bcRand(g, s + 1u) * 4.0f), 3u);
            const float ra = bcRand(g, s + 2u);
            const int az = pf.y + min(int(ra * float(pf.w - pf.y)), pf.w - pf.y - 1);
            const int ax = pf.x + min(int(ra * float(pf.z - pf.x)), pf.z - pf.x - 1);
            int4 add;   // (the unit it adds, outside the box it grows from)
            if (side == 0u)      add = int4(pf.z, az, pf.z + 1, az + 1);
            else if (side == 1u) add = int4(pf.x - 1, az, pf.x, az + 1);
            else if (side == 2u) add = int4(ax, pf.w, ax + 1, pf.w + 1);
            else                 add = int4(ax, pf.y - 1, ax + 1, pf.y);
            if (add.x < 0 || add.y < 0 || add.z > N || add.w > N) continue;
            bool ok = true;
            [unroll]
            for (int j = 0; j < BC_PARTS + BC_GROW; ++j)
            {
                int4 o;
                if (j < BC_PARTS) { if (j >= n || j == pi) continue; o = fp[j]; }
                else { if (j - BC_PARTS >= c) continue; o = cf[j - BC_PARTS]; }
                if (o.z <= o.x || o.w <= o.y) continue;
                const int ox = min(add.z, o.z) - max(add.x, o.x), oz = min(add.w, o.w) - max(add.y, o.y);
                if (ox >= 0 && oz >= 0) ok = false;   // (already cloud there, or only touching it)
            }
            if (!ok) continue;
            cf[c] = add, sd[c] = side;
            break;
        }
    }
    // (which are out this minute and the last -- see EVERY MINUTE -- and how far the change has slid)
    const float tt = gBcTime + bcRand(g, 200u) * BC_TURN_S * float(BC_PLAN);
    const int e = max(int(floor(tt / BC_TURN_S)), 1);
    const uint now = bcGrowMask(g, e), was = bcGrowMask(g, e - 1);
    const float slide = smoothstep(0.0f, BC_GROW_S, tt - float(e) * BC_TURN_S);
    [unroll]
    for (int c = 0; c < BC_GROW; ++c)
    {
        if (cf[c].z <= cf[c].x) continue;
        const float a = lerp(float((was >> uint(c)) & 1u), float((now >> uint(c)) & 1u), slide);
        if (a < 0.002f) continue;
        // (the box: the unit of the box it grows from, and as much of the new unit as has slid out)
        const float4 fa = float4(cf[c]);
        const uint side = sd[c];
        float4 fb;
        if (side == 0u)      fb = float4(fa.x - 1.0f, fa.y, fa.x + a, fa.w);
        else if (side == 1u) fb = float4(fa.z - a, fa.y, fa.z + 1.0f, fa.w);
        else if (side == 2u) fb = float4(fa.x, fa.y - 1.0f, fa.z, fa.y + a);
        else                 fb = float4(fa.x, fa.w - a, fa.z, fa.w + 1.0f);
        const float2 lo2 = base + fb.xy * BC_UNIT, hi2 = base + fb.zw * BC_UNIT;
        pc[BC_PARTS + c] = float3(0.5f * (lo2.x + hi2.x), lift, 0.5f * (lo2.y + hi2.y));
        pb[BC_PARTS + c] = float3(0.5f * (hi2.x - lo2.x), BC_HALF_Y, 0.5f * (hi2.y - lo2.y));
    }
    return n;
}
// THE LAST REGION'S CLOUD, KEPT (the march asks the same region over and over: its boxes -- and the minute's sums -- made
// once a pixel, not at every step)
static int2 gBcCacheG = int2(0x7fffffff, 0x7fffffff);
static float3 gBcCachePc[BC_BOXES];
static float3 gBcCachePb[BC_BOXES];
int bcParts(int2 g, out float3 pc[BC_BOXES], out float3 pb[BC_BOXES])
{
    if (any(g != gBcCacheG))
    {
        bcPartsMake(g, gBcCachePc, gBcCachePb);
        gBcCacheG = g;
    }
    pc = gBcCachePc;
    pb = gBcCachePb;
    return 0;
}
// (the 3-norm of the part outside: the squircle round; never more than the true distance, so safe to step by)
float bcBoxDist(float3 q, float3 b)
{
    const float R = bcR();
    const float3 d = abs(q) - (b - R);
    const float3 o = max(d, 0.0f);
    return pow(dot(o * o * o, float3(1.0f, 1.0f, 1.0f)) + 1e-12f, 1.0f / 3.0f) + min(max(d.x, max(d.y, d.z)), 0.0f) - R;
}
// (the boxes joined with a fillet: a smooth minimum, never more than the plain one)
float bcJoin(float a, float b)
{
    const float h = max(BC_BLEND - abs(a - b), 0.0f) / BC_BLEND;
    return min(a, b) - h * h * BC_BLEND * 0.25f;
}
// Region g's cloud: how far from it, cells (< 0 inside); p = (u.x, y, u.y)
float bcCloud(int2 g, float3 p)
{
    float3 pc[BC_BOXES], pb[BC_BOXES];
    bcParts(g, pc, pb);
    float d = 1e9f;
    [unroll]
    for (int k = 0; k < BC_BOXES; ++k)
        if (pb[k].x > 0.0f) d = min(d, bcBoxDist(p - pc[k], pb[k]));
    return d;
}
// How far to the nearest cloud, cells (< 0 inside): u = cells (world), y = cells over the deck's middle
float bcDist(float2 u, float y)
{
    const int2 g = int2(floor(u / BC_REGION));
    const float2 f = u - float2(g) * BC_REGION;
    return min(min(min(f.x, f.y), min(BC_REGION - f.x, BC_REGION - f.y)) + BC_MARGIN, bcCloud(g, float3(u.x, y, u.y)));
}
// How much of a point's column is under a cloud, softly (0..1) -- for the cloud toward the sun
float bcFoot(float2 u)
{
    float3 pc[BC_BOXES], pb[BC_BOXES];
    bcParts(int2(floor(u / BC_REGION)), pc, pb);
    float best = 0.0f;
    [unroll]
    for (int k = 0; k < BC_BOXES; ++k)
    {
        if (pb[k].x <= 0.0f) continue;
        const float2 d = abs(u - pc[k].xz) - (pb[k].xz - bcR());
        const float dd = length(max(d, 0.0f)) + min(max(d.x, d.y), 0.0f) - bcR();
        best = max(best, saturate(0.5f - dd / 0.3f));
    }
    return best;
}

// FLYING THROUGH ONE (user 2026-12-07: "implement 2" -- "inside a cloud, fade the screen to soft white fog instead of
// clipping through a solid surface"): the eye inside a cloud sees its fog -- as opaque as the cloud is at its skin (no
// pop going in), thickening to BC_FOG_MAX BC_FOG_DEEP cells in -- and past it, out the far side, the rest of the sky
static const float BC_FOG_DEEP = 0.25f;   // (cells)
static const float BC_FOG_MAX = 0.94f;
// THE SUN'S RIM (user 2026-12-07: "implement ... 5" -- "a thin bright outline on cloud edges when you look toward the
// sun"): where the face turns away from the eye -- the outline -- and the eye looks near the sun, the edge lit up
static const float BC_RIM = 2.5f;
// (one premultiplied colour over another)
float4 bcOver(float4 front, float4 back) { return float4(front.rgb + back.rgb * (1.0f - front.a), front.a + back.a * (1.0f - front.a)); }

// The ray (ro, rd: the clip's local frame; origin = its world origin) through the deck, up to maxT. rgb premultiplied, a
// its opacity; tCloud where it met the cloud.
float4 blockyMarch(float3 ro, float3 rd, float3 sunDir, float3 sunC, float3 ambC, float3 hazeC, float windT, float dither,
                   float maxT, float2 origin, float cell, float deckMid, SamplerState samp, out float tCloud)
{
    tCloud = -1.0f;
    gBcTime = windT;
    const float h = BC_HALF_Y * cell;
    const float lo = deckMid - h * (1.0f + BC_LIFT), hi = deckMid + h * (3.0f + BC_LIFT);   // (every cloud's height, a step up too)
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
    float t = ta + dither * 0.02f * cell;
    float4 inFog = float4(0.0f, 0.0f, 0.0f, 0.0f);
    {   // (FLYING THROUGH ONE -- above)
        const float dCam = bcDist((ro.xz + off) * inv, (ro.y - deckMid) * inv);
        // (REMOVED -- user 2026-12-07: "remove fly through fog"; kBcFlyFog brings it back)
        static const bool kBcFlyFog = false;
        if (kBcFlyFog && dCam < 0.0f && (gBcOff & BC_OFF_FOG) == 0u)
        {
            const float BC_OPACITY_IN = (gBcOff & BC_OFF_SEE) != 0u ? 1.0f : 0.75f;   // (= BC_OPACITY, the skin's)
            const float deep = saturate(-dCam / BC_FOG_DEEP);
            const float a = lerp(BC_OPACITY_IN, BC_FOG_MAX, deep * deep * (3.0f - 2.0f * deep));
            // (its light: the cloud's own, middling -- half the sun's, the sky's -- softened toward the sky as the faces are)
            float3 c = (sunC * (CU_GAIN * 0.33f * 0.55f) + ambC * (CU_AMB * 0.9f)) * BC_GAIN;
            c = lerp(hazeC, c, 0.5f);
            inFog = float4(c * a, a);
            // out of it first: stepped by its depth, never past the way out; then a little on, off its far skin
            t = 0.0f;
            [loop]
            for (int j = 0; j < 64; ++j)
            {
                const float3 q = ro + rd * t;
                const float d = bcDist((q.xz + off) * inv, (q.y - deckMid) * inv) * cell;
                if (d >= 0.0f) break;
                t += max(-d, 0.5f);
            }
            t += 2.0f;
        }
    }
    float tIn = -1.0f;
    [loop]
    for (int i = 0; i < 320 && t < tb; ++i)
    {
        const float3 q = ro + rd * t;
        const float d = bcDist((q.xz + off) * inv, (q.y - deckMid) * inv) * cell;
        if (d < max(0.25f, t * 0.0004f)) { tIn = t; break; }
        t += max(d, t * 0.001f);
    }
    if (tIn < 0.0f) return inFog;
    const float3 p = ro + rd * tIn;
    const float2 u = (p.xz + off) * inv;
    const float3 q = float3(u.x, (p.y - deckMid) * inv, u.y);
    const int2 g = int2(floor(u / BC_REGION));
    const float lift = (gBcOff & BC_OFF_LIFT) != 0u ? 0.0f : (bcRand(g, 2u) * 2.0f - 1.0f) * BC_LIFT * BC_HALF_Y;

    // THE LIGHT (user 2026-12-06: "the clouds in test.bat lack depth. the shading is off" -- every face came out the same
    // white: the light went by height alone, and the sky's 1.6 x dome lit the undersides as brightly as the tops). Now:
    // - THE FACE: the cloud's surface direction (sides flat, tops up, the rounded edges between);
    // - THE SUN by how square it meets the face, less where cloud lies toward it;
    // - THE SKY by how much of it the face sees: a top all of it, a side half, an underside a little.
    const float hf = saturate((q.y - lift + BC_HALF_Y) / (2.0f * BC_HALF_Y));   // (in its own cloud; a step up counts as its top)
    const float e = 0.01f;   // (cells; the slope's step)
    const float3 grad = float3(bcCloud(g, q + float3(e, 0.0f, 0.0f)) - bcCloud(g, q - float3(e, 0.0f, 0.0f)),
                               bcCloud(g, q + float3(0.0f, e, 0.0f)) - bcCloud(g, q - float3(0.0f, e, 0.0f)),
                               bcCloud(g, q + float3(0.0f, 0.0f, e)) - bcCloud(g, q - float3(0.0f, 0.0f, e)));
    const float3 nrm = dot(grad, grad) > 1e-12f ? normalize(grad) : float3(0.0f, 1.0f, 0.0f);
    // THE CLOUD TOWARD THE SUN, read off the boxes' footprints -- not marched (every march toward the sun left marks --
    // user: "smooth the shading out", "I still see lines"): how much cloud lies 0.3-1.2 cells sunward of here, less the
    // higher up the cloud.
    const float2 sd = normalize(sunDir.xz + float2(1e-5f, 0.0f));
    float ahead = 0.0f;
    [unroll]
    for (int k = 1; k <= 4; ++k) ahead += bcFoot(u + sd * (0.3f * float(k)));
    const float vis = (gBcOff & BC_OFF_SHADE) != 0u ? 1.0f : 1.0f - 0.6f * saturate(ahead * 0.25f) * (1.0f - hf * hf);
    const float ndl = dot(nrm, sunDir);
    const float3 direct = sunC * (CU_GAIN * 0.33f * (0.04f + 0.96f * saturate(ndl * 0.85f + 0.15f) * vis));   // (no floor: the sun is strong enough that even 10% lit the undersides white)
    const float sky = lerp(0.68f, 1.0f, saturate(nrm.y * 0.5f + 0.5f)) * (0.8f + 0.2f * hf);
    // (the sky's blue on what faces up, a grey of the same strength -- the ground's bounce -- on what faces down)
    const float3 ambFace = lerp(dot(ambC, float3(0.2126f, 0.7152f, 0.0722f)).xxx, ambC, saturate(nrm.y * 0.5f + 0.5f));
    const float3 amb = ambFace * (CU_AMB * sky);
    // (THE LEVEL, against the bitclient shot: there a lit top reads ~200, a side ~168, an underside ~140 over a sky of ~125;
    //  here every face read ~225 -- clipped white, so no face showed its shade)
    float3 col = (direct + amb) * BC_GAIN;
    // THE UNDERSIDE DARKER, GREY-BLUE (user 2026-12-07: "A darker underside: shading the bottoms a bit grey-blue would make
    // each block read as solid from below"): by how much the face looks down -- the rounded edges between grading over
    static const float BC_UNDER_DARK = 0.62f;                            // (what's left of the light, straight down)
    static const float3 BC_UNDER_TINT = float3(0.84f, 0.92f, 1.10f);     // (the grey-blue)
    const float under = (gBcOff & BC_OFF_UNDER) != 0u ? 0.0f : saturate(-nrm.y);
    col *= lerp(float3(1.0f, 1.0f, 1.0f), BC_UNDER_DARK * BC_UNDER_TINT, under * under * (3.0f - 2.0f * under));
    // (THE SUN'S RIM -- above)
    const float toSun = saturate(dot(rd, sunDir));
    const float edge = 1.0f - saturate(dot(nrm, -rd));
    if ((gBcOff & BC_OFF_RIM) == 0u) col += sunC * (CU_GAIN * 0.33f * BC_RIM) * (pow(edge, 5.0f) * pow(toSun, 12.0f));

    // BITCLIENT'S SOFTNESS: every cloud half the sky behind it even up close (its colour mixed toward the sky by 0.707 x
    // its fog factor, that factor 0.707 near) -- the pale, low-contrast, faintly lilac look -- more of the sky further out,
    // and its opacity falling off over the last quarter of the reach
    const float fadeM = BC_FADE_CELLS * cell;
    const float dxz = length(rd.xz) * tIn;
    const float r = saturate((fadeM - dxz) / fadeM);
    const float fog = r * r * 0.707f;
    col = lerp(hazeC, col, (gBcOff & BC_OFF_SOFT) != 0u ? r * r : fog * 0.707f);   // (sky blend off: the distance's haze alone)
    // (25% see-through -- user 12-07: "what if we made them 25% transparent")
    const float BC_OPACITY = (gBcOff & BC_OFF_SEE) != 0u ? 1.0f : 0.75f;
    const float alpha = sqrt(min(r, 0.75f) * 1.33333f) * BC_OPACITY;
    tCloud = tIn;
    return bcOver(inFog, float4(col * alpha, alpha));
}
