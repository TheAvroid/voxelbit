// ---------------------------------------------------------------------------
// waveworks.h -- NVIDIA WaveWorks 2.0 as the smooth water's wave source (user 2026-11-14: "can you implmenet the plan to
// implmement nvidia wave works 2 and replace our current water. let me toggle the waters").
//
// WHAT IT IS. WaveWorks 2 (engine/external/waveworks: the 2020 static D3D12 library, NVRHI inside) simulates a wind sea
// -- a JONSWAP spectrum with fetch, swell, choppiness, foam energy -- as 4 FFT cascades on the GPU, on OUR device and OUR
// queue, and hands back three texture arrays (displacement, gradients, moments; RGBA16F, 4 slices, mipped).
//
// HOW IT IS DRAWN. Not with its quadtree (a rasteriser's mesh): this engine marches the water as a smooth surface
// (TraceGround.slang's V2_SMOOTH_WATER -- smoothEta / smoothHeight), reading three cascades in our own FFT's layout
// (render/oceanfft.h: out0 = lean x, height, lean z, foam; out1 = dh/dx, dh/dz, the Jacobian). So each frame
// WaveWorks is stepped and kicked, its displacement array is wrapped as a Falcor texture, and WaveWorksAdapt.cs.slang
// writes three of its cascades into OceanFFT's own outputs -- WaveWorks z-up (x, y the sea plane) turned into our y-up;
// slopes, the Jacobian and the foam by finite differences, our foam rule. The march takes the cascades' real tiles
// (gClip34) instead of ours. Everything downstream -- the march, the normals, the glint, the foam -- is unchanged.
//
// THE TOGGLE (app): [\] steps WaveWorks -> our FFT lake -> the v1.6 sheet -> WaveWorks; --water waveworks|smooth|v16.
// Without the SDK on disk (V2_HAS_WAVEWORKS 0) it says so and the toggle skips it.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"

#include <memory>
#include <string>

namespace v2 {

class OceanFFT;

class WaveWorksWater {
  public:
    WaveWorksWater();
    ~WaveWorksWater();
    // once a device: the library and the simulation (false: status() says why)
    bool init(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx);
    void shutdown();
    bool available() const;
    const std::string &status() const;
    // the sea at `timeS` for a wind of `windMs` m/s blowing along (dirX, dirZ) over `fetchM` metres of water, written into
    // `ocean`'s three cascades (its out0/out1) -- tile(0..2) then says how big each is
    void update(Falcor::RenderContext *ctx, double timeS, float windMs, float dirX, float dirZ, float fetchM, OceanFFT &ocean);
    float tile(int slot) const;
    float reach() const;   // how far the surface can stand off its still line (m) -- the march's slab

  private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace v2
