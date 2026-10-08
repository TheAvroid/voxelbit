// ---------------------------------------------------------------------------
// dynres.h -- DYNAMIC RESOLUTION: trace fewer pixels on the frames that would
//             miss the frame-rate target, and only on those.
//
// (user 2026-10-07: "build dynamic resolution and put it on the settings menu
//  under visuals" -- toward a solid 90 shown, frame generation 2x at 3820x1990
//  on an RTX 4070.)
//
// WHAT IT TURNS. The DLSS mode picks a render size; this scales it per axis
// between a floor and 1 -- never above what the mode asked for. The textures
// stay at the mode's size and the tracer traces a top-left subrect of them
// (Tracer::setActiveSize), so a change costs nothing: no reallocation, no new
// DLSS feature, no device wait. That is why this is not governor.h, whose
// resolution step recreates the film.
//
// THE FLOOR IS RAY RECONSTRUCTION'S. NGX refuses a subrect outside the mode's
// range, and every mode's range starts at HALF the output (measured 2026-10-07,
// 3820x1990 out: Performance/Balanced/Quality 1910x995 .. 3820x1990, Ultra
// Performance fixed at 1273x663). So in Performance -- already at half -- this
// has nowhere to go and does nothing; in Balanced or Quality a heavy frame may
// fall as far as Performance's size. setFloor is handed that each frame.
//
// WHAT IT LISTENS TO. The frame period, smoothed over a few frames, against a
// target -- and only when the frame was GPU-BOUND: the CPU waited on the GPU
// (the Reflex sleep, or a present that blocked) or did far less work than the
// period. A frame made long by the CPU (a chunk adopt, a TLAS rebuild) is not
// something fewer pixels can fix, so it never costs resolution.
//
// HOW FAST. Down quickly, in proportion to how far over the target it is (the
// trace is ~8 ms of the frame and scales with pixels, so ~16 ms of frame per
// unit of scale); up slowly, only with 12% headroom, so it does not hunt.
// Most of the time it sits at 1 and does nothing.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>

namespace v2 {

class DynRes {
  public:
    float scale() const { return scale_; }
    float smoothedMs() const { return ema_; }

    // The lowest scale DLSS will take for this mode (rangeMin / mode size).
    void setFloor(float f) {
        floor_ = std::clamp(f, 0.25f, 1.0f);
        scale_ = std::max(scale_, floor_);
    }

    // The PREVIOUS frame's wait in present and its CPU work (every segment but
    // the two waits) -- read just before the segments are reset.
    void notePrevFrame(double presentMs, double busyMs) {
        prevPresentMs_ = float(presentMs);
        prevBusyMs_ = float(busyMs);
    }

    // periodMs: the last frame's wall interval. preWaitMs: this frame's Reflex
    // sleep. targetMs: the real-frame time that holds the target.
    void update(bool on, float periodMs, float preWaitMs, float targetMs) {
        if (!on) {
            scale_ = 1.0f;
            ema_ = 0.0f;
            return;
        }
        if (periodMs <= 0.0f || periodMs > 250.0f || targetMs <= 0.0f) return;   // a hitch or a pause
        ema_ = ema_ <= 0.0f ? periodMs : ema_ + (periodMs - ema_) * 0.25f;
        const float wait = preWaitMs + prevPresentMs_;
        const bool gpuBound = wait > 1.0f || prevBusyMs_ < 0.6f * periodMs;
        if (ema_ > targetMs && gpuBound) {
            scale_ -= std::min(0.02f, 0.3f * (ema_ - targetMs) / kMsPerScale);
        } else if (ema_ < targetMs * 0.88f) {
            scale_ += 0.003f;
        }
        scale_ = std::clamp(scale_, floor_, 1.0f);
    }

  private:
    static constexpr float kMsPerScale = 16.0f;   // frame ms per unit of scale, near 1
    float scale_ = 1.0f;
    float floor_ = 1.0f;
    float ema_ = 0.0f;
    float prevPresentMs_ = 0.0f, prevBusyMs_ = 0.0f;
};

}  // namespace v2
