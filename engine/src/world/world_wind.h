// ---------------------------------------------------------------------------
// world_wind.h -- THE WIND, simulated by NVIDIA Flow (2026-10-05).
//
// (user: "lets go ahead and incorporate nvidia flow. The wind should effect the
// voxels ... foilage sway, leaves, grass, plants, etc. It needs to look organic
// and natural. not blocky movements.")
//
// WHAT THIS IS: a real 3-D wind field round the player -- a 64 x 32 x 64 m box at
// 1 m cells, moving with you -- simulated by Flow on its OWN Vulkan device and
// thread (Flow 2.2 has no D3D12 backend, and its CPU backend is a stub; see
// build_flow.bat). The prevailing wind is an emitter over the whole box whose
// strength gusts and whose direction wanders; a few small "puff" emitters
// upwind send gusts rolling through; the ground is fed in as 4 m collision
// boxes off the height map, so the air rides up over a ridge and lies still in
// its lee. Each step's velocity comes back as NanoVDB and is laid on a dense
// grid any code can sample: sample(x, y, z) -> metres a second.
//
// WHAT IT IS NOT (yet): anything that moves. The voxels' answer to it -- grass,
// leaves, plants, ON THE GRID (wind-sway-on-grid-rule, re-confirmed the same
// day) -- reads this field. Until the field is ready, and wherever it does not
// reach, sample() returns the prevailing wind, so nothing downstream has to
// know whether Flow is running.
//
// --no-wind turns it off; V2_WIND_LOG=1 prints the field every two seconds.
// Named world_wind.* so a live reload of it does not re-mesh the ground
// (platform/livereload.h).
// ---------------------------------------------------------------------------
#pragma once

#include <functional>
#include <memory>

#include "core/vecmath.h"

namespace v2 {

class WindField {
  public:
    // The ground, for the collision boxes: metres above sea... whatever heightM
    // returns, in the same space as the positions passed to setCentre. Called
    // from the wind thread -- it must only READ.
    using HeightFn = std::function<float(float x, float z)>;

    bool start(HeightFn ground);   // false: no Flow, or no Vulkan device -- a still day
    void stop();
    bool running() const;

    // Where the box is centred (the player's eye); snapped inside to 2 m so the
    // field does not shuffle every frame. Call once a frame.
    void setCentre(const Vec3 &p);

    // The wind at a point, m/s -- trilinear in the latest field; the prevailing
    // wind outside it or before the first step lands.
    Vec3 sample(float x, float y, float z) const;
    // The prevailing wind now (direction and gust included), m/s.
    Vec3 prevailing() const;
    // A FRAME'S LOOK AT THE FIELD (2026-10-05, the lag after every tree swayed):
    // one lock to take it, then any number of samples with none, from any
    // thread. sample() above took the mutex once a call -- 25,000 a frame.
    struct View {
        std::shared_ptr<const void> field;   // the field it reads (null: none yet)
        float px = 0.0f, pz = 0.0f;          // the prevailing wind when it was taken
        Vec3 sample(float x, float y, float z) const;
    };
    View view() const;
    // How far the latest field is, 0..1: 0 until the first readback.
    bool ready() const;
    // A line for a log or a console: steps run, ms a step, blocks, the wind at p.
    void describe(const Vec3 &p, char *out, int n) const;
};

// The one wind (there is one sky).
WindField &windField();

}  // namespace v2
