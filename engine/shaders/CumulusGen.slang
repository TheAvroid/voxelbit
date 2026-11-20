// ---------------------------------------------------------------------------
// CumulusGen.slang -- the GENERATION half of the Cumulus port (see Cumulus.slang): the noises and the SDF clouds.
// Only CumulusFill.cs.slang includes it; the trace never evaluates any of this.
//
// The noises are Cumulus's own MIT ports:
//   psrdnoise -- Stefan Gustavson and Ian McEwan, 2021, MIT (github.com/stegu/psrdnoise), HLSL by Dom Portera (MIT,
//   github.com/domportera/hlsl-noise), as Cumulus Raymarch_Common.hlsli carries it: the PERLINGRID + FASTROTATION path.
// The SDF primitives are Inigo Quilez's (iquilezles.org/articles/distfunctions, MIT), as Cumulus UpdateNVDF uses them.
// ---------------------------------------------------------------------------
#pragma once

#include "Cumulus.slang"

float4 cuMod4(float4 x, float y) { return x - y * floor(x / y); }
float4 cuPermute(float4 x)
{
    const float4 xm = cuMod4(x, 289.0f);
    return cuMod4(((xm * 34.0f) + 10.0f) * xm, 289.0f);
}

// psrdnoise3: tiling simplex noise with rotating gradients and its analytic gradient. period: per axis, 0 = no wrap;
// with Perlin's rotated grid the periods must be multiples of 3, at most 288.
float cuPsrd(float3 x, float3 period, float alpha, out float3 gradient)
{
    const float third = 1.0f / 3.0f;
    const float sixth = 1.0f / 6.0f;
    const float3 uvw = x + dot(x, float3(third, third, third));
    float3 i0 = floor(uvw);
    const float3 f0 = uvw - i0;
    const float3 g_ = step(f0.xyx, f0.yzz);
    const float3 l_ = 1.0f - g_;
    const float3 g = float3(l_.z, g_.xy);
    const float3 l = float3(l_.xy, g_.z);
    const float3 o1 = min(g, l);
    const float3 o2 = max(g, l);
    float3 i1 = i0 + o1;
    float3 i2 = i0 + o2;
    float3 i3 = i0 + float3(1.0f, 1.0f, 1.0f);
    float3 v0 = i0 - dot(i0, float3(sixth, sixth, sixth));
    float3 v1 = i1 - dot(i1, float3(sixth, sixth, sixth));
    float3 v2 = i2 - dot(i2, float3(sixth, sixth, sixth));
    float3 v3 = i3 - dot(i3, float3(sixth, sixth, sixth));
    const float3 x0 = x - v0;
    const float3 x1 = x - v1;
    const float3 x2 = x - v2;
    const float3 x3 = x - v3;
    if (any(period > float3(0.0f, 0.0f, 0.0f)))
    {
        float4 vx = float4(v0.x, v1.x, v2.x, v3.x);
        float4 vy = float4(v0.y, v1.y, v2.y, v3.y);
        float4 vz = float4(v0.z, v1.z, v2.z, v3.z);
        if (period.x > 0.0f) vx = cuMod4(vx, period.x);
        if (period.y > 0.0f) vy = cuMod4(vy, period.y);
        if (period.z > 0.0f) vz = cuMod4(vz, period.z);
        v0 = float3(vx.x, vy.x, vz.x);
        v1 = float3(vx.y, vy.y, vz.y);
        v2 = float3(vx.z, vy.z, vz.z);
        v3 = float3(vx.w, vy.w, vz.w);
        i0 = floor(v0 + dot(v0, float3(third, third, third)) + 0.5f);
        i1 = floor(v1 + dot(v1, float3(third, third, third)) + 0.5f);
        i2 = floor(v2 + dot(v2, float3(third, third, third)) + 0.5f);
        i3 = floor(v3 + dot(v3, float3(third, third, third)) + 0.5f);
    }
    const float4 hash = cuPermute(cuPermute(cuPermute(float4(i0.z, i1.z, i2.z, i3.z)) + float4(i0.y, i1.y, i2.y, i3.y)) +
                                  float4(i0.x, i1.x, i2.x, i3.x));
    const float4 theta = hash * 3.883222077f;
    const float4 sz = hash * -0.006920415f + 0.996539792f;
    float4 psi = hash * 0.108705628f;
    const float4 Ct = cos(theta);
    const float4 St = sin(theta);
    const float4 szp = sqrt(1.0f - sz * sz);
    const float4 qx = St;
    const float4 qy = -Ct;
    const float4 px = sz * qy;
    const float4 py = -sz * qx;
    const float4 pz = szp;
    psi += alpha;
    const float4 Sa = sin(psi);
    const float4 Ca = cos(psi);
    const float4 gx = Ca * px + Sa * qx;
    const float4 gy = Ca * py + Sa * qy;
    const float4 gz = Ca * pz;
    const float3 g0 = float3(gx.x, gy.x, gz.x);
    const float3 g1 = float3(gx.y, gy.y, gz.y);
    const float3 g2 = float3(gx.z, gy.z, gz.z);
    const float3 g3 = float3(gx.w, gy.w, gz.w);
    float4 w = 0.5f - float4(dot(x0, x0), dot(x1, x1), dot(x2, x2), dot(x3, x3));
    w = max(w, 0.0f);
    const float4 w2 = w * w;
    const float4 w3 = w2 * w;
    const float4 gdotx = float4(dot(g0, x0), dot(g1, x1), dot(g2, x2), dot(g3, x3));
    const float n = dot(w3, gdotx);
    const float4 dw = -6.0f * w2 * gdotx;
    gradient = 39.5f * (w3.x * g0 + dw.x * x0 + w3.y * g1 + dw.y * x1 + w3.z * g2 + dw.z * x2 + w3.w * g3 + dw.w * x3);
    return 39.5f * n;
}

// Cumulus fbm_3D_BillowNoise (the puffy-sphere gallery's values): each octave displaced along the last one's gradient,
// its gradients rotating -- the cauliflower. `per` is the FIRST octave's period (x and z; 0 = none), doubled with the
// frequency while it stays within psrdnoise's 288 -- past that an octave does not wrap (and is too faint to show it)
float cuBillowFbm(float3 x, float per, int oct)
{
    float3 grad;
    float3 disp = float3(0.0f, 0.0f, 0.0f);
    float n = 0.5f, a = 0.4f, f = 1.0f;
    for (int i = 0; i < oct; ++i)
    {
        const float pf = per * f;
        const float3 period = (per > 0.0f && pf <= 288.0f) ? float3(pf, 0.0f, pf) : float3(0.0f, 0.0f, 0.0f);
        n += a * cuPsrd(f * x + disp, period, f * 2.0f, grad);
        a *= 0.5f;
        f *= 2.0f;
        disp += a * 0.6f * grad;
    }
    return n;
}

// ...a plain gradient-noise fBm (the WISPY channels), wrapping on all three axes -- the noise texture is a cube that
// tiles every way
float cuWispyFbm(float3 x, float per, int oct)
{
    float3 grad;
    float n = 0.0f, a = 0.5f, f = 1.0f, norm = 0.0f;
    for (int i = 0; i < oct; ++i)
    {
        const float pf = per * f;
        const float3 period = pf <= 288.0f ? float3(pf, pf, pf) : float3(0.0f, 0.0f, 0.0f);
        n += a * cuPsrd(f * x, period, 0.0f, grad);
        norm += a;
        a *= 0.5f;
        f *= 2.0f;
    }
    return saturate(0.5f + 0.5f * n / norm);
}
// (the billow fBm, wrapping on all three axes -- the cube's billow channels)
float cuBillowCube(float3 x, float per, int oct)
{
    float3 grad;
    float3 disp = float3(0.0f, 0.0f, 0.0f);
    float n = 0.5f, a = 0.4f, f = 1.0f;
    for (int i = 0; i < oct; ++i)
    {
        const float pf = per * f;
        const float3 period = pf <= 288.0f ? float3(pf, pf, pf) : float3(0.0f, 0.0f, 0.0f);
        n += a * cuPsrd(f * x + disp, period, f * 2.0f, grad);
        a *= 0.5f;
        f *= 2.0f;
        disp += a * 0.6f * grad;
    }
    return saturate(n);
}

// ---- the SDF primitives (Cumulus UpdateNVDF, Inigo Quilez's) -------------------
float cuSmin(float a, float b, float k)
{
    const float h = max(k - abs(a - b), 0.0f) / k;
    return min(a, b) - h * h * k * 0.25f;
}
float cuDot2(float3 v) { return dot(v, v); }
float cuVesica(float3 p, float3 a, float3 b, float w)
{
    const float3 c = (a + b) * 0.5f;
    const float l = length(b - a);
    const float3 v = (b - a) / l;
    const float y = dot(p - c, v);
    const float2 q = float2(length(p - c - y * v), abs(y));
    const float r = 0.5f * l;
    const float d = 0.5f * (r * r - w * w) / w;
    const float3 h = (r * q.x < d * (q.y - r)) ? float3(0.0f, r, 0.0f) : float3(-d, 0.0f, d + w);
    return length(q - h.xy) - h.z;
}
float cuRoundCone(float3 p, float3 a, float3 b, float r1, float r2)
{
    const float3 ba = b - a;
    const float l2 = dot(ba, ba);
    const float rr = r1 - r2;
    const float a2 = l2 - rr * rr;
    const float il2 = 1.0f / l2;
    const float3 pa = p - a;
    const float y = dot(pa, ba);
    const float z = y - l2;
    const float x2 = cuDot2(pa * l2 - ba * y);
    const float y2 = y * y * l2;
    const float z2 = z * z * l2;
    const float k = sign(rr) * rr * rr * x2;
    if (sign(z) * a2 * z2 > k) return sqrt(x2 + z2) * il2 - r2;
    if (sign(y) * a2 * y2 < k) return sqrt(x2 + y2) * il2 - r1;
    return (sqrt(x2 * a2 * il2) + y * rr) * il2 - r1;
}
float3 cuRandom3(float3 p)
{
    return frac(sin(float3(dot(p, float3(127.1f, 311.7f, 191.999f)), dot(p, float3(269.5f, 183.3f, 765.54f)),
                           dot(p, float3(420.69f, 631.2f, 109.21f)))) * 43758.5453f);
}

// ---- THE SEEDS: a jittered grid of cells across the tile, two clouds a cell ---------------------------------------
struct CuSeed
{
    float3 c;    // the base's middle, tile metres (x, base height, z) -- x/z NOT wrapped: continuous across the edge
    float s;     // its scale, metres (Cumulus's seed .w)
    float sd;    // its own random number
    bool on;
};

// `cover`: the chance a cell has its cloud -- from the deck's cut and the regional noise (see cuCover)
CuSeed cuSeed(int2 cellRaw, int k, float cover)
{
    const int2 cell = int2(cgWrap(int3(cellRaw.x, 0, cellRaw.y), CU_CELLS).xz);
    const float3 h = cgHash3(int3(cell.x, 11 + k * 7, cell.y));
    const float3 h2 = cgHash3(int3(cell.x, 53 + k * 7, cell.y));
    const float cellM = CU_TILE / float(CU_CELLS);
    CuSeed s;
    const bool big = k == 0;
    // a CUMULUS (110..290 m: ~0.5..1.5 km across, towers to ~1 km) or a FAIR-WEATHER PUFF (45..95 m)
    s.s = big ? lerp(110.0f, 260.0f, sqrt(h.z)) : lerp(45.0f, 95.0f, h.z);   // (sqrt: more of the big towering ones)   // (sqrt: more of the big towering ones)
    // ONE CONDENSATION LEVEL (user 2026-11-17, a shot: "the clouds are artifacting really bad" -- each seed had its own
    // base 30..200 m up, so clouds at different heights stacked into flat-bottomed slabs). Cumulus share their base: a
    // level that wanders slowly region to region, each cloud within +-12 m of it
    // ...AND LAYERS OVER IT (user 2026-11-19: "can you add more height variation to the clouds? they all seem to be in the
    // same level"): the region's level wanders over 70..230 m (was 70..130), and each cloud stands on one of three tiers --
    // about half on the level, ~30% 220..420 m over it, ~20% 480..760 m over it -- capped so its tallest tower (~3.8 x its
    // scale) still clears the deck's lid. The bases stay rounded (cuCloudSdf), so a lifted cloud is a whole cloud, not a slab
    const float level = 70.0f + 160.0f * cgVal(float3(float(cellRaw.x), 0.0f, float(cellRaw.y)) / float(CU_CELLS) * 2.0f +
                                               float3(17.1f, 0.0f, 3.7f), 2);
    const float3 h3 = cgHash3(int3(cell.x, 97 + k * 7, cell.y));
    const float lift = h3.x < 0.5f ? 0.0f : h3.x < 0.8f ? lerp(220.0f, 420.0f, h3.y) : lerp(480.0f, 760.0f, h3.y);
    const float baseY = min(level + lift + (h2.x - 0.5f) * 24.0f, cuDeckH() - 60.0f - 3.8f * s.s);
    s.c = float3((float(cellRaw.x) + 0.18f + 0.64f * h.x) * cellM, max(level - 12.0f, baseY),
                 (float(cellRaw.y) + 0.18f + 0.64f * h.y) * cellM);
    s.sd = h2.z;
    s.on = h2.y < (big ? cover : cover * 0.75f);
    return s;
}

// Coverage: the deck's cut (clouds.h -- 0.66 by default, lower = more cloud, the snow lowers it) as the chance a cell
// is filled, varied region to region by a slow noise (regVar)
float cuCover(int2 cellRaw, float cut, float regVar)
{
    const float3 cp = float3(float(cellRaw.x), 0.0f, float(cellRaw.y)) / float(CU_CELLS) * 2.0f;
    const float reg = cgVal(cp + float3(5.3f, 0.0f, 11.9f), 2) - 0.5f;
    return clamp(1.25f - 1.1f * cut + reg * regVar * 0.55f, 0.08f, 0.96f);
}

// Cumulus SDF_Cloud, made a CUMULUS: the round cone lies on the base, its vesica segments rise from it as towers, all
// welded with smooth-min -- and a FLAT BASE (cumulus sit on the condensation level). o: metres from the base's middle.
float cuCloudSdf(float3 o, float s, float sd)
{
    const float ang = sd * 6.2831853f;
    const float3 ax = float3(cos(ang), 0.0f, sin(ang));
    // (shorter, its two ends nearer one size: Cumulus's long cone with a thin end read from above as a comet's tail)
    const float len = s * (0.9f + 1.0f * frac(sd * 7.13f));
    const float3 a = -ax * (0.5f * len) + float3(0.0f, 0.85f * s, 0.0f);
    const float3 b = ax * (0.5f * len) + float3(0.0f, 0.75f * s, 0.0f);
    float d = cuRoundCone(o, a, b, s * (0.8f + 0.3f * frac(sd * 3.31f)), s * (0.75f + 0.3f * frac(sd * 5.93f)));
    const int n = 3 + int(frac(sd * 13.7f) * 3.0f);
    for (int i = 0; i < n; ++i)
    {
        const float3 r = cuRandom3(float3(float(i) * 4.12f + sd * 17.0f, sd * 31.0f, float(i) * 0.77f) * 3.1415f);
        const float3 r2 = cuRandom3(float3(sd * 7.7f, float(i) * 9.31f + 1.0f - sd, float(i) * 347.77f) * 42.1415f);
        const float3 oa = float3((r.x * 2.0f - 1.0f) * 1.3f, 0.45f + r.y * 1.3f, (r.z * 2.0f - 1.0f) * 1.3f) * s;
        const float3 ob = oa + float3((r2.x * 2.0f - 1.0f) * 0.8f, 0.5f + r2.y * 1.4f, (r2.z * 2.0f - 1.0f) * 0.8f) * s;
        const float w = min(s * (0.45f + 0.3f * r2.x), 0.45f * length(ob - oa));
        d = cuSmin(d, cuVesica(o, oa, ob, w), 0.3f * s);
    }
    // the flat base -- ROUNDED into the body (a smooth max over a fifth of the scale), not a razor cut
    return -cuSmin(-d, o.y, 0.2f * s);
}

// The field at tile point q (metres; y up from the deck's floor): the nearest cloud's SDF over the 3 x 3 cells around
// (two seeds each), smooth-min welded; `sNear` the scale of the cloud that won (Cumulus's average scale, per cloud)
// dBound: a LOWER BOUND on the distance to every cloud left out as out of reach (its bounding cylinder) -- the SDF the
// march skips with must count them (sdfMain), or it promises empty air where a cloud stands (the stripes, 2026-11-17)
float cuField(float3 q, float cut, float regVar, out float sNear, out float baseNear, out float dBound)
{
    const float cellM = CU_TILE / float(CU_CELLS);
    const int2 ci = int2(floor(q.xz / cellM));
    float d = 1e9f;
    float best = 1e9f;
    sNear = 100.0f;
    baseNear = 0.0f;
    dBound = 1e9f;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 cr = ci + int2(dx, dz);
            const float cover = cuCover(int2(cgWrap(int3(cr.x, 0, cr.y), CU_CELLS).xz), cut, regVar);
            for (int k = 0; k < 2; ++k)
            {
                const CuSeed sd = cuSeed(cr, k, cover);
                if (!sd.on) continue;
                const float3 o = q - sd.c;
                const float rxz = length(o.xz) - (sd.s * 4.6f + 40.0f), ry = o.y - (sd.s * 6.0f + 60.0f);
                if (rxz > 0.0f || ry > 0.0f)   // (out of its reach: left out of the shape, kept as a bound for the skip)
                {
                    dBound = min(dBound, max(rxz, ry));
                    continue;
                }
                const float dc = cuCloudSdf(o, sd.s, sd.sd);
                if (dc < best) { best = dc; sNear = sd.s; baseNear = sd.c.y; }
                d = cuSmin(d, dc, 40.0f);
            }
        }
    return max(d, q.y - (cuDeckH() - 25.0f));   // (and nothing through the deck's lid)
}
