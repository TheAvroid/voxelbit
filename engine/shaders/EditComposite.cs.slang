// ---------------------------------------------------------------------------
// EditComposite.cs.slang -- the video editor's layers, one dispatch a layer, onto one canvas.
//
// (user 2026-10-14: "multiple layers of video and sound like davinci resolve ... drag in a sound file or a
// video file and layer the video".) Each video track's picture is a LINEAR float texture (PreviewNv12 made
// it); the canvas is the project's frame, LINEAR float too. The bottom layer is drawn with gClear set, which
// starts the canvas black; every layer above is laid over what is there at its own rectangle and opacity --
// the higher track wins, as in any editor. The same canvas is the preview, the export's source (through
// CaptureNv12) and the snapshot.
//
// gRect is in canvas pixels, [x0, y0, x1, y1]: the layer fitted inside the frame keeping its shape, times the
// clip's size, moved by its position. Outside it the canvas is left alone.
// ---------------------------------------------------------------------------

Texture2D<float4> gLayer;
SamplerState gSamp;
RWTexture2D<float4> gCanvas;

cbuffer gCompCB
{
    uint2 gDim;
    float4 gRect;
    float gOpacity;
    uint gClear;
};

[numthreads(16, 16, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= gDim.x || tid.y >= gDim.y) return;
    float4 c = gClear != 0 ? float4(0.0f, 0.0f, 0.0f, 1.0f) : gCanvas[tid.xy];
    const float2 p = float2(tid.xy) + 0.5f;
    if (gOpacity > 0.0f && p.x >= gRect.x && p.x < gRect.z && p.y >= gRect.y && p.y < gRect.w)
    {
        const float2 uv = (p - gRect.xy) / max(gRect.zw - gRect.xy, float2(1e-3f, 1e-3f));
        const float4 s = gLayer.SampleLevel(gSamp, uv, 0.0f);
        c.rgb = lerp(c.rgb, s.rgb, saturate(gOpacity));
    }
    gCanvas[tid.xy] = c;
}
