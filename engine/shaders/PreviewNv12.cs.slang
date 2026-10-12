// ---------------------------------------------------------------------------
// PreviewNv12.cs.slang -- the video editor's preview, NV12 to a picture, on the GPU.
//
// (user 2026-10-12: "after recording, the video editor is insanely laggy".) The preview used to be decoded
// to RGB32 by Media Foundation's video processor on the CPU and uploaded as 30 MB of BGRA a frame -- measured
// 10 ms median, 37 ms worst, of render thread for the upload alone at 3820x1990. Now the decode worker hands
// over the decoder's own NV12 (11.5 MB, and it decodes faster too), it goes up as a buffer, and this turns it
// into the preview texture.
//
// THE EXACT INVERSE OF CaptureNv12.cs.slang: BT.709, LIMITED range -- 16..235 luma, 16..240 chroma -- on
// sRGB-ENCODED values, so the R'G'B' that comes out is what the recorder put in. Checked against MF's own
// RGB32 decode of a take: within 0.6 levels a channel (the 2026-10-12 nv12verify probe).
//
// WRITTEN LINEAR, into a float texture. The preview was a BGRA8UnormSrgb texture so that sampling it
// linearised the encoded bytes and the sRGB target encoded them back onto themselves (see the note in
// videoedit.cpp's decodeTo); a UAV cannot be an _Srgb format, so the linearising is done here instead and
// the texture holds what the sampler used to return.
//
// gSrc: the luma plane, gDim.x bytes a row and gDim.y rows, then the interleaved CbCr rows, gDim.y / 2 of them.
// ---------------------------------------------------------------------------

ByteAddressBuffer gSrc;
RWTexture2D<float4> gDst;

cbuffer gPreviewCB
{
    uint2 gDim;
};

uint byteAt(uint addr)
{
    return (gSrc.Load(addr & ~3u) >> ((addr & 3u) * 8u)) & 0xFFu;
}

float srgbToLinear(float c)
{
    c = saturate(c);
    return c <= 0.04045f ? c * (1.0f / 12.92f) : pow((c + 0.055f) * (1.0f / 1.055f), 2.4f);
}

[numthreads(16, 16, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= gDim.x || tid.y >= gDim.y) return;
    const uint w = gDim.x;
    const float y = (float(byteAt(tid.y * w + tid.x)) - 16.0f) * (1.0f / 219.0f);
    const uint uv = w * gDim.y + (tid.y / 2u) * w + (tid.x & ~1u);
    const float cb = (float(byteAt(uv)) - 128.0f) * (1.0f / 224.0f);
    const float cr = (float(byteAt(uv + 1u)) - 128.0f) * (1.0f / 224.0f);
    // Kr 0.2126, Kb 0.0722: R' = Y' + 1.5748 Cr, B' = Y' + 1.8556 Cb, G' from the luma sum
    const float r = y + 1.5748f * cr;
    const float b = y + 1.8556f * cb;
    const float g = (y - 0.2126f * r - 0.0722f * b) * (1.0f / 0.7152f);
    gDst[tid.xy] = float4(srgbToLinear(r), srgbToLinear(g), srgbToLinear(b), 1.0f);
}
