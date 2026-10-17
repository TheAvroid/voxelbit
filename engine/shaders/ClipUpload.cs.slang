// ---------------------------------------------------------------------------
// ClipUpload.cs.slang -- ONE CHANGED RECTANGLE OF THE GROUND CLIPMAP, copied from a buffer into its
// level and mip of v2::clipGround (world/clipground.cpp, ClipGround::upload). VULKAN ONLY (2026-10-17):
// D3D12 records CopyTextureRegion straight from the staging slot; the Vulkan backend has no such hook,
// and Falcor's updateSubresourceData crashed inside gfx on a sub-rectangle of a mip of an array slice.
// A word per texel (R32Uint), rows `gPitch` bytes apart, from `gOffset`.
// ---------------------------------------------------------------------------

ByteAddressBuffer gSrc;
RWTexture2DArray<uint> gDst;   // the one mip of the one level, as a 1-slice view

cbuffer gClipUploadCB
{
    uint gOffset;   // bytes, where the rectangle's first row starts in gSrc
    uint gPitch;    // bytes between rows
    uint2 gAt;      // the rectangle's corner in the mip, texels
    uint2 gSize;    // ...and its size
};

[numthreads(16, 16, 1)]
void main(uint3 tid: SV_DispatchThreadID)
{
    if (tid.x >= gSize.x || tid.y >= gSize.y) return;
    gDst[uint3(gAt + tid.xy, 0)] = gSrc.Load(gOffset + tid.y * gPitch + tid.x * 4u);
}
