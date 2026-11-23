// ---------------------------------------------------------------------------
// Compass.ps.slang -- THE COMPASS ABOVE THE COORDS, INVERTING WHAT IS UNDER IT (user 2026-11-22: "can you make the font
// match the circle color? dynamic"): its ticks and letters as quads (ui/compass.h compassLayout), each pixel's coverage
// the highest of the quads over it -- a tick's rectangle, or the font atlas's alpha across a letter's -- written white
// at that coverage under the crosshair's own blend (dst' = src * (1 - dst) + dst * (1 - src)): the inverse of the frame,
// part way where a letter's edge only partly covers the pixel. Drawn by v2::drawCompassPass, cut to the strip.
// ---------------------------------------------------------------------------
cbuffer gCompassCB
{
    float4 gRect[64];   // x0 y0 x1 y1, px
    float4 gUv[64];     // u0 v0 u1 v1 in the atlas (a letter)
    float4 gInfo[64];   // x: strength (the ends fade), y: 1 = a tick (solid)
    uint gCount;
};
Texture2D<float> gAtlas;
SamplerState gSamp;

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    const float2 p = posH.xy;
    float cov = 0.0f;
    for (uint i = 0; i < gCount; ++i)
    {
        const float4 r = gRect[i];
        if (p.x < r.x || p.y < r.y || p.x >= r.z || p.y >= r.w)
            continue;
        float c = gInfo[i].x;
        if (gInfo[i].y < 0.5f)
        {
            const float2 t = (p - r.xy) / max(r.zw - r.xy, float2(1e-4f, 1e-4f));
            const float4 uv = gUv[i];
            c *= gAtlas.SampleLevel(gSamp, lerp(uv.xy, uv.zw, t), 0.0f);
        }
        cov = max(cov, c);
    }
    if (cov <= 0.002f)
        discard;
    return float4(cov, cov, cov, 1.0f);
}
