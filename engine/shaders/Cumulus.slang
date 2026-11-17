// ---------------------------------------------------------------------------
// Cumulus.slang -- THE CLOUDS, ported from Cumulus (github.com/rubenaryo/Cumulus, MIT per its README -- the repo has no
// LICENSE file; Eli Asimow, Avi Serebrenik, Ruben Young et al., 2025), itself an extension of Guerrilla Games' Nubis 3
// (Schneider, "Nubis Cubed", 2023). User 2026-11-17: "port the cumulus library to our engine to replace our clouds",
// after a photo of towering cumulus -- "I want to get clouds that look more realisitc that look like this".
//
// WHAT CAME ACROSS (Assets/Shaders/Raymarch_Common.hlsli, Raymarch.cs.hlsl, RaymarchCache.cs.hlsl, UpdateNVDF.cs.hlsl):
// - the NVDF: per voxel a DIMENSIONAL PROFILE (the cloud's body, 0 outside) and a DETAIL TYPE (wispy 0 .. billowy 1),
//   made procedurally from SDF clouds -- a round cone with vesica "towers" welded on with smooth-min (SDF_Cloud) --
//   whose outline is a billowy psrdnoise fBm eased out past the SDF surface (UpdateNVDF's g channel);
// - an SDF for EMPTY-SPACE SKIPPING: the march takes the distance as its step until it is near a cloud;
// - GetUprezzedVoxelCloudDensity, verbatim: the profile ERODED by a 4-channel noise (low/high wispy, low/high billow),
//   the billow kept at 0.3 of its strength, the density scale's pow-4 and the sharpening pow;
// - the LIGHT CACHE (RaymarchCache): per voxel the optical depth to the sun and straight up, marched once, so the
//   view ray reads one texel for its lighting;
// - the LIGHTING: direct (Beer through the cached depth, a forward Henyey-Greenstein lobe), multiple scattering
//   (ComputeMultipleScattering's softened exp(-tau x factor), the factor by the view-sun angle and depth inside) and
//   ambient (exp(-tau up)).
//
// WHAT IS OURS, because Cumulus draws ONE BOX of four clouds and this is an endless sky over a 50 km map:
// - the NVDF is a TILE (CU_TILE, wrapped like Clouds.slang's deck), the clouds seeded on a jittered grid of cells in
//   it (two a cell, a cumulus and a fair-weather puff, each there or not by the coverage) instead of 4..16 CPU seeds;
// - cumulus FLAT BASES (the condensation level) and towers biased upward;
// - the 4-channel detail noise is GENERATED (CumulusFill noiseMain) from the same MIT psrdnoise, NOT the
//   nubis_voxel_cloud_noise TGAs Cumulus ships (Guerrilla's; their licence could not be confirmed);
// - the light in this renderer's units (sunC / ambC as Clouds.slang's march took them) and the far fade to haze;
// - V2_CLOUDS_OLD=1: the old deck, untouched (Clouds.slang), gCloudDeck.y = 0.
// ---------------------------------------------------------------------------
#pragma once

#include "Clouds.slang"

// ---- the tile ---------------------------------------------------------------
static const float CU_TILE = 4096.0f;      // metres the NVDF tiles over (Clouds.slang's CG_TILE: the same trade)
static const int CU_CELLS = 4;             // seed cells across the tile (1024 m: a cloud's whole reach -- shape + its
                                           // billowed outline, <= 4.4 scales -- must stay within the 3 x 3 cells the
                                           // generator looks at, or it is cut off along a cell's straight edge)
static const float CU_NOISE_M = 100.0f;    // the detail noise repeats every 100 m (Cumulus NOISE_DOMAIN_SIDE_LENGTH)
// THE DECK'S DEPTH, its own: 1.8 km, not the old deck's 1120 m -- a cumulus tower stands to ~5.4 scales over its base
// (~1.5 km for the biggest), and under the old lid the tall ones were cut flat, a clear plate on top seen from a plane
static const float CU_DECK_H = 1800.0f;
float cuDeckH() { return CU_DECK_H; }
// THE DECK'S FLOOR: 700 m over the old deck's (which is 500 m over the map's highest ground) -- user 2026-11-17: "they
// seem way too low to the ground". The old deck spread its clouds up through 1.1 km; every cumulus here stands on the
// floor, so the floor itself goes up: bases ~1.2 km over the highest peak
static const float CU_LIFT = 700.0f;
float cuLo() { return cloudLo() + CU_LIFT; }
// Where a ray crosses the deck (Clouds.slang cgSlab, on this deck's depth)
bool cuSlab(float3 ro, float3 rd, out float ta, out float tb)
{
    const float lo = cuLo(), hi = cuLo() + CU_DECK_H;
    ta = 0.0f;
    tb = 0.0f;
    if (abs(rd.y) < 1e-4f)
    {
        if (ro.y < lo || ro.y > hi) return false;
        tb = 40000.0f;
        return true;
    }
    const float t0 = (lo - ro.y) / rd.y, t1 = (hi - ro.y) / rd.y;
    ta = max(min(t0, t1), 0.0f);
    tb = max(t0, t1);
    return tb > ta;
}

// ---- the look's numbers (tuned against shots -- see the notes where each is used) ----
static const float CU_SIGMA = 0.11f;       // extinction per metre per unit of uprezzed density (the view ray)
static const float CU_TAU_SUN = 0.045f;    // ...toward the sun, per metre per unit of profile (Cumulus 0.02)
static const float CU_TAU_UP = 0.010f;     // ...straight up, for the ambient (Cumulus 0.05: undersides went black here)
static const float CU_MS = 0.10f;          // multiple scattering's share of the sun (Cumulus secondaryStrength 2 in its units)
static const float CU_AMB_FLOOR = 0.35f;   // the ambient that reaches the darkest underside (the ground's bounce)
static const float CU_PHASE = 0.55f;       // the phase, scaled so side-on it matches the old deck's 0.45
static const int CU_STEPS = 128;
static const float CU_GAIN = 0.62f;        // the sun's share overall: lit sides under white, not clipped (V2_CU_GAIN tries others)
static const float CU_AMB = 1.6f;          // the sky's light on the cloud, against the old deck's 0.55 x dome
static const float CU_NOISE_MIPS = 4.0f;   // the noise cube's mip levels -- each the same noise with fewer octaves (clouds.h)
static const float CU_PIX_RAD = 0.0011f;   // ~one pixel's angle at 1080 rows, 60 degrees (the noise's level of detail)

// ---- the textures (filled by CumulusFill.cs.slang; declared by the trace -- Trace.cs.slang gCu*):
//   nvdf  (float2): x the dimensional profile, y the detail type -- (u, height, w)
//   sdf   (float):  metres to the nearest cloud's outer reach (where its profile ends), coarse
//   noise (float4): low wispy, high wispy, low billow, high billow -- 100 m, wrapping
//   light (float2): x the optical depth to the key light, y straight up
//   samp: linear, wrap across, CLAMPED up and down (the deck's floor and lid are not neighbours -- the noise has its own)
//   nsamp: linear, wrap every way (the noise cube)

// The tile's coordinates of a world point: frac across, the deck's 0..1 up. The wind is the old deck's lookup offset.
// ...IN WORLD METRES (user 2026-11-17: "when going above the clouds, they seem to dissapear and reapear"): p is the
// clip's LOCAL frame, which the engine re-bases as you travel (a fast plane: often) -- looked up in it, every re-base
// slid the whole deck by the shift and the clouds jumped, vanished and came back. `origin` is the clip's world origin
// (gClip10.xy -- the water's own world frame), so a cloud stays put over the ground whatever the re-bases do.
float3 cuUVW(float3 p, float windT, float2 origin)
{
    return float3(frac((p.x + origin.x + windT * 9.0f) / CU_TILE), (p.y - cuLo()) / cuDeckH(),
                  frac((p.z + origin.y + windT * 3.5f) / CU_TILE));
}

// THE WEATHER OVER THE MAP, NOT PERIODIC (2026-11-17, a flight over the deck: the 4 km tile's sixteen cells read as rows
// of clouds to the horizon -- the same lattice every 4 km): a slow value noise in WORLD metres (two octaves, ~9 and
// ~4.5 km), hashed on its own integer cells so it never repeats, 0 (clear) .. 1 (the tile's full field). The march
// erodes the profile by it, so one stretch of sky holds only the big clouds' cores and the next the whole field.
float cuHash2(float2 c)
{
    uint2 v = uint2(int2(c) + int2(40000, 40000));
    uint h = v.x * 0x8da6b343u ^ v.y * 0xd8163841u;
    h ^= h >> 13;
    h *= 0x2c1b3c6du;
    h ^= h >> 15;
    return float(h & 0xffffffu) / 16777216.0f;
}
float cuVal2(float2 p)
{
    const float2 i = floor(p), f = p - i;
    const float2 w = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(cuHash2(i), cuHash2(i + float2(1, 0)), w.x), lerp(cuHash2(i + float2(0, 1)), cuHash2(i + float2(1, 1)), w.x), w.y);
}
float cuRegion(float2 world)
{
    const float n = 0.65f * cuVal2(world / 9000.0f) + 0.35f * cuVal2(world / 4500.0f + 17.3f);
    return smoothstep(0.25f, 0.75f, n);
}

// TWO COPIES OF THE FIELD (2026-11-17, still the flight: the tile repeats exactly every 4096 m, so along any line the same
// clouds came back every 4 km -- rows converging on the horizon, which no thinning hides). A second copy, shifted by a
// distance that is no multiple of the tile, and a slow world noise (~3.5 km) that says which copy a region shows -- 0
// the first, 1 the second, both only in the narrow band where it crosses over. Along a line the clouds now come from
// one copy or the other, and the 4 km repeat is broken. The light cache is the tile's, so it serves both copies.
static const float2 CU_OFF_B = float2(1531.0f, 2789.0f);
float cuSwap(float2 world)
{
    return smoothstep(0.45f, 0.55f, cuVal2(world / 3500.0f + 7.7f));
}

// Cumulus ValueErosion: the base eroded by a noise, the rest re-normalised
float cuErode(float base, float erosion)
{
    return saturate((base - erosion) / max(1e-4f, 1.0f - erosion));
}

// Cumulus GetUprezzedVoxelCloudDensity (Nubis 3's uprez), with the GPU_CLOUD path's density scale
// (clamp(detailType - 0.3, 0.2, 0.6)) -- n = the 4-channel noise sample
float cuUprez(float profile, float detailType, float4 n)
{
    const float wispy = lerp(n.x, n.y, profile);
    const float billowy = lerp(n.z * 0.3f, n.w * 0.3f, pow(profile, 0.25f));
    const float comp = lerp(wispy, billowy, detailType);
    float v = cuErode(profile, comp);
    const float pds = pow(clamp(detailType - 0.3f, 0.2f, 0.6f), 4.0f);
    v *= pds;
    return pow(v, lerp(0.3f, 0.6f, max(1e-3f, pds)));
}

float cuRemap(float x, float a, float b, float c, float d)
{
    return lerp(c, d, saturate((x - a) / (b - a)));
}

// Henyey-Greenstein x 4 pi (isotropic = 1)
float cuHGn(float c, float g)
{
    const float g2 = g * g;
    return (1.0f - g2) / pow(max(1.0f + g2 - 2.0f * g * c, 1e-4f), 1.5f);
}

// Cumulus CloudPhase's two lobes (a forward one for the silver lining, a softer fill), with a little back-scatter so the
// side away from the sun is not flat, normalised and scaled to the old deck's brightness
float cuPhase(float c)
{
    const float lobes = 0.75f * cuHGn(c, 0.75f) + 0.25f * cuHGn(c, -0.2f);
    return CU_PHASE * lerp(1.0f, lobes, 0.5f);
}

// Front to back through the deck -- Clouds.slang cloudMarch's contract: rgb premultiplied by a, a the coverage.
float4 cumulusMarch(Texture3D<float2> gCuNvdf, Texture3D<float> gCuSdf, Texture3D<float4> gCuNoise, Texture3D<float2> gCuLight,
                    SamplerState gCuSamp, SamplerState nsamp, float3 ro, float3 rd, float3 sunDir, float3 sunC, float3 ambC, float3 hazeC, float windT,
                    float dither, float maxT, float2 origin)
{
    float ta, tb;
    if (!cuSlab(ro, rd, ta, tb)) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    // (maxT: the surface the view ray hit -- clouds IN FRONT of the ground, below a plane, round a peak; 1e30 for sky)
    tb = min(min(tb, ta + 14000.0f), maxT);   // (past 14 km the haze has the deck -- see the fade below)
    if (tb <= ta) return float4(0.0f, 0.0f, 0.0f, 0.0f);

    const float cosT = dot(rd, sunDir);
    const float ph = cuPhase(cosT);
    float t = ta;
    float T = 1.0f;
    float3 acc = float3(0.0f, 0.0f, 0.0f);
    float empty = 0.0f;   // samples in a row inside a cloud's reach that found nothing (the step stretches over them)
    for (int i = 0; i < CU_STEPS && t < tb; ++i)
    {
        const float3 p = ro + rd * t;
        // (which copy -- see cuSwap; in the cross-over both, and the skip trusts the nearer)
        const float sw = cuSwap(p.xz + origin);
        const float3 uvw = cuUVW(p, windT, origin), uvwB = cuUVW(p, windT, origin + CU_OFF_B);
        // THE STEP (Cumulus ComputeAdaptiveStepSize: finer near the eye), never under 8 m nor over 120 -- (5 m and t x
        // 0.004 first: 3.5 ms more of trace on the 4070 than the old deck; this is ~half the steps for the same look)
        const float sdfA = sw < 0.999f ? gCuSdf.SampleLevel(gCuSamp, uvw, 0.0f) : 1e9f;
        const float sdfB = sw > 0.001f ? gCuSdf.SampleLevel(gCuSamp, uvwB, 0.0f) : 1e9f;
        const float sdf = min(sdfA, sdfB);
        // (the stretch over empty samples only OUTSIDE a cloud's reach -- inside one it stepped over thin cloud)
        const float adapt = clamp(t * 0.007f, 8.0f, 120.0f) * (sdf > 0.0f ? 1.0f + min(empty, 3.0f) : 1.0f);
        if (sdf > adapt && gCloudDeck.z != 4.0f)   // (V2_CU_DEBUG=4: no skipping -- the test of the SDF)
        {
            t += sdf;   // empty air: jump to the nearest cloud's reach
            continue;
        }
        const float3 sp = p + rd * (adapt * (dither - 0.5f));
        const float3 suvw = cuUVW(sp, windT, origin), suvwB = cuUVW(sp, windT, origin + CU_OFF_B);
        float2 nv = sw < 0.999f ? gCuNvdf.SampleLevel(gCuSamp, suvw, 0.0f) : float2(0.0f, 0.0f);
        if (sw > 0.001f) nv = lerp(nv, gCuNvdf.SampleLevel(gCuSamp, suvwB, 0.0f), sw);
        // (the weather: thinned where the region says -- see cuRegion; eroding only, so the SDF's promise still holds)
        nv.x = saturate(nv.x - 0.6f * (1.0f - cuRegion(sp.xz + origin)));
        if (nv.x > 0.004f)
        {
            // THE NOISE'S LEVEL OF DETAIL (Cumulus left it at 0 -- "TODO: plug in distance-based mip"): at kilometres its
            // 0.8 m texels are far under a pixel and sampled raw they alias into streaks; each mip is the same noise with
            // fewer octaves, so a far cloud reads the octaves a pixel can hold
            const float lod = clamp(log2(max(t * CU_PIX_RAD, 1e-3f) / (CU_NOISE_M / 128.0f)), 0.0f, CU_NOISE_MIPS - 1.0f);
            const float4 ns = gCuNoise.SampleLevel(nsamp, (sp + float3(origin.x + windT * 9.0f, 0.0f, origin.y + windT * 3.5f)) / CU_NOISE_M, lod);
            const float dens = cuUprez(nv.x, nv.y, ns);
            empty = dens > 1e-3f ? 0.0f : empty + 1.0f;
            if (dens > 1e-3f)
            {
                const float alpha = 1.0f - exp(-dens * CU_SIGMA * adapt);
                float2 lc = sw < 0.999f ? gCuLight.SampleLevel(gCuSamp, suvw, 0.0f) : float2(0.0f, 0.0f);
                if (sw > 0.001f) lc = lerp(lc, gCuLight.SampleLevel(gCuSamp, suvwB, 0.0f), sw);
                // DIRECT: Beer through the cached depth, the phase
                const float gain = gCloudDeck.w > 0.0f ? gCloudDeck.w : CU_GAIN;
                const float3 direct = sunC * (gain * exp(-lc.x) * ph);
                // MULTIPLE SCATTERING (Cumulus ComputeMultipleScattering): the same depth, softened by a factor that
                // is small looking into the sun and deep inside -- the luminous interior
                // (gCuSdf is to the cloud's outer REACH, ~1.5 scales past Cumulus's SDF surface: its -128..0 is about
                //  -400..-150 here)
                const float depthTerm = cuRemap(sdf, -400.0f, -150.0f, 0.05f, 0.25f);
                const float factor = cuRemap(cosT, 0.0f, 0.9f, 0.25f, depthTerm);
                const float3 ms = sunC * (gain * CU_MS * nv.x * exp(-lc.x * factor));
                // AMBIENT (Cumulus ComputeAmbientLighting): the sky's light through the cloud above, never all of it
                const float3 amb = ambC * (CU_AMB * lerp(CU_AMB_FLOOR, 1.0f, exp(-lc.y)));
                // (gCloudDeck.z = V2_CU_DEBUG: 1 the sun's transmittance alone, 2 the vertical one, 3 the profile)
                const float3 lit = gCloudDeck.z < 0.5f ? direct + ms + amb
                                 : gCloudDeck.z < 1.5f ? exp(-lc.x).xxx
                                 : gCloudDeck.z < 2.5f ? exp(-lc.y).xxx : nv.xxx;
                acc += T * alpha * lit;
                T *= 1.0f - alpha;
                if (T < 0.04f) break;
            }
        }
        else
            empty += 1.0f;
        t += adapt;
    }

    // THE FADE (Clouds.slang's, and for its reasons): colour toward the horizon haze with distance, coverage kept
    const float a = 1.0f - T;
    if (a <= 1e-4f) return float4(0.0f, 0.0f, 0.0f, 0.0f);
    const float3 own = acc / max(a, 1e-3f);
    const float fade = exp(-ta * 0.00030f);
    return float4(lerp(hazeC, own, fade) * a, a);
}
