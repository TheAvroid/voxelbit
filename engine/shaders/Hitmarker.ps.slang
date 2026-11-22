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
    float gGreen;   // 1: THE FISH ON THE LINE (user 2026-11-21) -- the same ring in lime green, held while a fish is hooked
};

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    // A RED RING ROUND THE CROSSHAIR'S (user 2026-11-19: "on the red hitmarker when the player hits something.... have the
    // hitmarker be a red circle around the regular cursor circle indicating a hit"): from gIn to gOut px out, its edges
    // smooth (the pixel's share of the line), red for every hit -- a kill's a little thicker (gRed). (The four diagonal ticks
    // it was are gone -- they were unreachable)
    {
        const float d = length(posH.xy - gSize * 0.5f);
        const float out = gOut + (gRed > 0.5f ? 1.5f : 0.0f);
        const float cov = saturate(min(d - gIn, out - d) + 0.5f);
        if (gAlpha <= 0.0f || cov <= 0.0f)
            discard;
        // (LIME GREEN while a fish is hooked -- user 2026-11-21: "when catching a fish.... add a green circle around the
        //  cross hair much in the same way as when the player shoots life ... when the fish is reeled in all the way... the
        //  lime green circle dissapears"; drawCrosshair holds it)
        const float3 c = gGreen > 0.5f ? float3(0.55f, 1.0f, 0.12f) : float3(0.95f, 0.12f, 0.08f);
        return float4(c, gAlpha * cov);
    }
}
