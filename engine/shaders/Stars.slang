// ===========================================================================
// Stars.slang -- THE REAL NIGHT SKY (2026-10-06, user: "can you add stars to
// the night sky", "based off the real constellation"). render/skystars.h
// uploads the Yale Bright Star Catalogue -- every naked-eye star at its J2000
// place -- in a 1-degree grid of right ascension x declination; a sky pixel
// finds its place on the celestial sphere, looks in its cell and the eight
// round it, and draws each star as a spot one pixel across.
//
// DRAWN IN THE TONE MAP, AT DISPLAY RESOLUTION (same day, "can you increase
// the resolution of the stars in the night sky, they are a bit blurry"; "also
// make them shimmer"). In the trace a star was one RENDER pixel, which DLSS
// then upscaled and Ray Reconstruction smeared through its history -- a soft
// blob that could not twinkle, since the history averaged every flicker
// away. Tonemap.cs.slang now draws them per DISPLAY pixel, after the
// denoiser, scaled by gStarVis: how much of the sky the trace saw behind
// that pixel (clouds and haze in front of it take their share). The trace
// still uses starLight for the stars in still water.
//
// THE FRAME IS THE GAME'S SUN'S (world/daynight.h): the sun stands at azimuth
// 68 at noon, so that is south (azimuth a = (cos a, 0, sin a)); the pole is
// raised 39 degrees, Lake Tahoe's latitude, toward the north; and the sky turns
// once a game day, with the winter stars -- Orion, Taurus, Gemini, Sirius --
// high at midnight (sidereal time = the day fraction + 6 h).
// ===========================================================================
StructuredBuffer<float4> gStarDir;      // equatorial unit vector, brightness
StructuredBuffer<float4> gStarColour;
StructuredBuffer<uint2> gStarCells;     // 360 x 180: first star, count
static const float kStarLatitude = 0.680678f;   // 39 degrees
static const float kStarSouthAz = 1.186824f;    // 68 degrees: daynight.h azimuthBase
static const float kStarDaySeconds = 1200.0f;   // daynight.h DAY_SECONDS
static const float kStarScale = 0.55f;          // Sirius about the moon's disc

// THE SHIMMER: scintillation. Turbulent air bends each star's thin beam, so
// its brightness flutters several times a second and, low in the sky where
// the beam crosses the most air, its colour flashes too. Three incommensurate
// rates per star with phases from its index, so no two stars beat together;
// `wall` is a wall clock (the water's), not the day clock, so the flutter
// keeps its speed whatever the day length.
float3 starTwinkle(uint idx, float3 d, float wall)
{
    const float fi = float(idx);
    const float low = 1.0f - smoothstep(0.05f, 0.65f, d.y);   // 1 at the horizon
    const float amp = 0.22f + 0.45f * low;
    const float b = 0.5f * sin(wall * 7.3f + fi * 1.7f) + 0.3f * sin(wall * 13.1f + fi * 2.9f) +
                    0.2f * sin(wall * 22.7f + fi * 4.3f);
    const float k = max(1.0f + amp * b, 0.15f);
    const float ph = wall * 10.3f + fi * 0.77f;
    const float3 tint = 1.0f + (0.35f * amp * low) * float3(sin(ph), sin(ph + 2.094f), sin(ph + 4.189f));
    return k * max(tint, 0.0f);
}

// d: the view direction; pixRad: one pixel's angle; skyTime: the day clock
// (turns the sky); wall: the shimmer's clock; night: 0 by day, 1 at night
float3 starLight(float3 d, float pixRad, float skyTime, float wall, float night)
{
    if (night <= 0.0f || d.y <= 0.0f) return float3(0.0f);
    const float3 S = float3(cos(kStarSouthAz), 0.0f, sin(kStarSouthAz));
    const float3 E = float3(cos(kStarSouthAz - 1.5707963f), 0.0f, sin(kStarSouthAz - 1.5707963f));
    const float3 U = float3(0.0f, 1.0f, 0.0f);
    const float sl = sin(kStarLatitude), cl = cos(kStarLatitude);
    const float3 P = -S * cl + U * sl;   // the celestial pole
    const float3 Q = S * sl + U * cl;    // the equator on the meridian
    const float pz = clamp(dot(d, P), -1.0f, 1.0f);
    const float dec = asin(pz);
    const float H = atan2(dot(d, -E), dot(d, Q));   // hour angle, west positive
    const float lst = 6.2831853f * (frac(skyTime / kStarDaySeconds) + 0.25f);
    float ra = lst - H;
    ra -= 6.2831853f * floor(ra / 6.2831853f);
    const float3 e = float3(cos(dec) * cos(ra), cos(dec) * sin(ra), sin(dec));
    const int ci = min(int(ra * 57.2957795f), 359);
    const int cj = clamp(int(dec * 57.2957795f + 90.0f), 0, 179);
    // a little over half a pixel: a point, but one that does not vanish
    // between pixel centres as the sky turns
    const float sig = max(pixRad * 0.6f, 1e-6f);
    float3 c = float3(0.0f);
    for (int dj = -1; dj <= 1; ++dj)
    {
        const int j = cj + dj;
        if (j < 0 || j > 179) continue;
        for (int di = -1; di <= 1; ++di)
        {
            const int i = (ci + di + 360) % 360;
            const uint2 cell = gStarCells[uint(j * 360 + i)];
            for (uint k = 0u; k < cell.y; ++k)
            {
                const uint idx = cell.x + k;
                const float4 st = gStarDir[idx];
                const float ca = dot(e, st.xyz);
                if (ca < 0.99999f) continue;   // further than ~0.26 degrees
                const float a2 = 2.0f * (1.0f - ca);
                // the bright ones a little larger, as the eye sees them
                const float sg = sig * (1.0f + 0.55f * sqrt(min(st.w, 4.0f)));
                c += gStarColour[idx].rgb * starTwinkle(idx, d, wall) * (st.w * exp(-a2 * 0.5f / (sg * sg)));
            }
        }
    }
    // thinned by the air near the horizon, and only once the sun is down
    return c * (kStarScale * night * smoothstep(0.0f, 0.12f, d.y));
}
