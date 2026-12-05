// ---------------------------------------------------------------------------
// Hitmarker.ps.slang -- THE HITMARKER round the crosshair (user 2026-11-09: "make a hitmarker indicator around the
// crosshair like in call of duty"): four short diagonal ticks, from gIn to gOut px from the middle of the screen, gHalf
// thick, white on a hit and red on a kill, fading out (gAlpha) -- drawn by ForestApp::drawCrosshair after the cross, in
// its own pass with an ordinary alpha blend (the cross's own blend inverts what is under it, and cannot be red).
// ---------------------------------------------------------------------------
cbuffer gHitCB
{
    float2 gSize;
    float gAlpha;   // 1 on the hit's frame, down to 0
    float gRed;     // 1: the hit killed
    float gIn;      // where the ticks start, px from the middle...
    float gOut;     // ...and end
    float gHalf;    // half their thickness, px
    float gGreen;   // 1: THE FISH ON THE LINE (user 2026-11-21) -- the same ring, held while a fish is hooked (the LED since 12-04)
    float gTurn;    // the LED's turn, 0..1 (0.25 turns a second)
};

// THE FISH RING IS THE WEBSITE'S LED (user 2026-12-04: "can you change the green ring AROUND THE cursor in voxelbit the same
// led ring on the website"): voxelbit.net's click ring (.vb-hit) point for point -- a conic gradient blue, violet, pink,
// amber, blue (bitclient's LED colours lifted 25% toward white), starting at 12 o'clock and going clockwise, turning
// clockwise at 0.25 turns a second, on the 15..18 px band; and its soft halo -- 0 at 12 px, full at 16, 0.6 at 18, gone at
// 26, at half strength. CSS blends the stops in sRGB, so they are mixed as sRGB here and only then made linear.
float3 ledSrgb(float f)
{
    const float3 c0 = float3(116, 176, 255) / 255.0f, c1 = float3(191, 146, 255) / 255.0f;
    const float3 c2 = float3(255, 124, 176) / 255.0f, c3 = float3(255, 191, 116) / 255.0f;
    const float s = frac(f) * 4.0f;
    const float t = frac(s);
    if (s < 1.0f) return lerp(c0, c1, t);
    if (s < 2.0f) return lerp(c1, c2, t);
    if (s < 3.0f) return lerp(c2, c3, t);
    return lerp(c3, c0, t);
}

float3 srgbToLinear(float3 c)
{
    return lerp(pow((c + 0.055f) / 1.055f, 2.4f), c / 12.92f, step(c, float3(0.04045f)));
}

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    // A RED RING ROUND THE CROSSHAIR'S (user 2026-11-19: "on the red hitmarker when the player hits something.... have the
    // hitmarker be a red circle around the regular cursor circle indicating a hit"): from gIn to gOut px out, its edges
    // smooth (the pixel's share of the line), red for every hit -- a kill's a little thicker (gRed). (The four diagonal ticks
    // it was are gone -- they were unreachable)
    {
        const float2 v = posH.xy - gSize * 0.5f;
        const float d = length(v);
        if (gGreen > 0.5f) {
            const float px = gOut / 18.0f;   // (the page's px at this resolution)
            const float ring = saturate(min(d - gIn, gOut - d) + 0.5f);
            const float r = d / px;
            float halo = r < 12.0f ? 0.0f : r < 16.0f ? (r - 12.0f) / 4.0f : r < 18.0f ? lerp(1.0f, 0.6f, (r - 16.0f) / 2.0f)
                       : r < 26.0f ? 0.6f * (26.0f - r) / 8.0f : 0.0f;
            halo *= 0.5f;
            const float a = ring + halo * (1.0f - ring);
            if (a <= 0.0f)
                discard;
            const float ang = atan2(v.x, -v.y) / 6.28318531f;   // 0 at 12 o'clock, clockwise (screen y runs down)
            return float4(srgbToLinear(ledSrgb(ang - gTurn)), a);
        }
        const float out = gOut + (gRed > 0.5f ? 1.5f : 0.0f);
        const float cov = saturate(min(d - gIn, out - d) + 0.5f);
        if (gAlpha <= 0.0f || cov <= 0.0f)
            discard;
        // (was LIME GREEN while a fish is hooked -- user 2026-11-21: "when catching a fish.... add a green circle around the
        //  cross hair much in the same way as when the player shoots life ... when the fish is reeled in all the way... the
        //  lime green circle dissapears"; drawCrosshair holds it -- the LED above since 12-04)
        const float3 c = float3(0.95f, 0.12f, 0.08f);
        return float4(c, gAlpha * cov);
    }
}
