// ---------------------------------------------------------------------------
// WebRec.ps.slang -- THE WEB PAGE IN THE WORLD, INTO A RECORDING (user 2026-10-31: "when in recording make sure you also
// record youtube and the web (browser)").
//
// The game draws the page with ImGui (ui/app_web.cpp), after the frame the recorder reads -- so a take never had it. This
// draws the same window onto the recording's own copy of the frame (recFeed_, as the vitals are): every pixel's ray
// through the camera onto the page's plane, and there the window -- the frame round the page (its iPhone corners), the
// page itself (its small corners), and the gold rim -- with a pixel's width of edge softening. The frame is LINEAR (the
// tone map's output; the recorder encodes), and so is what this writes; the page texture is sRGB and samples linear.
// ---------------------------------------------------------------------------

cbuffer gWebCB
{
    float2 gSize;      // the frame's pixels
    float2 gHalf;      // the camera's half width and height at 1 m (V6Camera halfW / halfH)
    float3 gCamPos;
    float3 gCamU;
    float3 gCamV;
    float3 gCamW;
    float3 gAt;        // the page's middle
    float3 gRight;     // its axes (unit)
    float3 gUp;
    float2 gPageM;     // the page, metres across and up
    float2 gFrameM;    // the frame's width round it, metres (x, y)
    float gOuterR;     // the window's corners, metres
    float gInnerR;     // the page's
    float gRimM;       // the gold rim's width, metres
    float4 gGold;      // linear
    float4 gFrameCol;  // linear
    // THE SCENE IN FRONT (user 2026-11-19: "the internet window covers the hand even when far away"): the trace's own
    // depth guide (NDC, render size) -- where the scene is nearer than the window, the window is not drawn
    float gUseDepth;
    float gDepthNear;
    float gDepthFar;
    float gDepthPad;
    float2 gDepthSize;
};

Texture2D gPage;
Texture2D<float> gDepth;
SamplerState gSampler;

float roundBox(float2 p, float2 b, float r)
{
    const float2 q = abs(p) - b + r;
    return length(max(q, 0.0f)) + min(max(q.x, q.y), 0.0f) - r;
}

float4 main(float2 texC: TEXCOORD, float4 posH: SV_POSITION) : SV_TARGET
{
    const float2 ndc = float2(posH.x / gSize.x * 2.0f - 1.0f, 1.0f - posH.y / gSize.y * 2.0f);
    const float3 dir = normalize(gCamW + gCamU * (ndc.x * gHalf.x) + gCamV * (ndc.y * gHalf.y));
    const float3 n = cross(gRight, gUp);
    const float dn = dot(dir, n);
    if (abs(dn) < 1e-6f) discard;
    const float t = dot(gAt - gCamPos, n) / dn;
    if (t <= 0.0f) discard;
    if (gUseDepth > 0.5f)
    {
        const int2 dp = int2(posH.xy * gDepthSize / gSize);
        const float d = gDepth.Load(int3(dp, 0));
        if (d < 0.99999f)
        {
            const float sceneZ = gDepthNear / max(1e-6f, 1.0f - d * (gDepthFar - gDepthNear) / gDepthFar);
            const float panelZ = t * dot(dir, normalize(gCamW));
            if (sceneZ < panelZ - 0.03f) discard;
        }
    }
    const float3 q = gCamPos + dir * t - gAt;
    const float2 p = float2(dot(q, gRight), dot(q, gUp));
    // a pixel's footprint on the plane, metres -- the edges' softening
    const float px = t * 2.0f * gHalf.y / gSize.y / max(abs(dn), 0.2f);
    const float dOut = roundBox(p, gPageM * 0.5f + gFrameM, gOuterR);
    if (dOut > px) discard;
    const float dIn = roundBox(p, gPageM * 0.5f, gInnerR);
    const float2 uv = float2(p.x / gPageM.x + 0.5f, 0.5f - p.y / gPageM.y);
    const float3 page = gPage.SampleLevel(gSampler, saturate(uv), 0.0f).rgb;
    float3 col = lerp(gFrameCol.rgb, page, saturate(0.5f - dIn / px));
    col = lerp(col, gGold.rgb, saturate(0.5f - (-dOut - gRimM) / px));
    return float4(col, saturate(0.5f - dOut / px));
}
