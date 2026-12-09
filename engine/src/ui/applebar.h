// applebar.h -- THE LOADING SCREEN'S TEN VOXELS, IN THE APPLE ROOM (user 2026-12-09: "replace the loading bar with 10
// 10cm voxels" -> "the voxels should be in the actual scene itself, similar to the snow voxels that came down" -> "grey
// fall, then light up"). publishDeckApple (ui/app_room.cpp, V2_APPLE_BAR=1) poses them each frame; app_frame.cpp writes
// the poses and the camera to V2_APPLE_BAR_LOG at each recorded frame of a lock-step take, for the offline compositor
// (tools/loadbar_composite.py) that turns the take into the bar sequence the loading screen (platform/splash.h) plays.
#pragma once

namespace v2 {

constexpr int kAppleBarN = 10;
// ROUNDED LIKE THE CUBE CLOUDS (user 2026-12-09): each voxel a kAppleBarRoundN^3 model, every edge a squircle (3-norm)
// round over kAppleBarRoundR of its sub-voxels -- BlockyClouds.slang BC_RADIUS / BC_UNIT of the side (loadbar_composite.py
// ROUND_N / ROUND_R draw the same shape, smooth)
constexpr int kAppleBarRoundN = 48;   // (24 / 4 showed its steps as a line under the top edge, user 2026-12-09)
constexpr float kAppleBarRoundR = 17.0f;   // (48 x 0.3 / 0.84)
struct AppleBarPose {
    int model = -1;      // -1 not shown, 0 grey, 1 lit
    float m[9] = {};     // its 3x3, scale in it (row-major, as setFlyerInstance takes it)
    float t[3] = {};     // where its local origin is; local is [0, VOXEL_M]^3 (the one-voxel cube it fills)
};
extern AppleBarPose gAppleBarPose[kAppleBarN];
extern float gAppleBarT;   // the take's clock that frame (-1 before it)
extern float gAppleBarRecT0;   // the take's clock at the recording's first logged frame (-1 before it -- app_frame.cpp)

}   // namespace v2
