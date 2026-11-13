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
};

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    const float2 p = abs(posH.xy - gSize * 0.5f);
    const float u = (p.x + p.y) * 0.70710678f;        // along the diagonal
    const float v = abs(p.x - p.y) * 0.70710678f;     // across it
    if (gAlpha <= 0.0f || u < gIn || u > gOut || v > gHalf)
        discard;
    const float3 c = gRed > 0.5f ? float3(0.95f, 0.12f, 0.08f) : float3(1.0f, 1.0f, 1.0f);
    return float4(c, gAlpha);
}
