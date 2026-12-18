#pragma once
// ---------------------------------------------------------------------------
// framewarp.h -- REFLEX 2 FRAME WARP, DEV TEST ONLY (2026-12-16).
//
// WHAT IT IS. NVIDIA's Frame Warp ("Latewarp") re-projects the finished frame to a newer camera just before it is
// shown, so turning the camera feels quicker than the frame could be rendered. Streamline 2.14.16 -- the newest
// public one -- names the feature (sl::kFeatureLatewarp) but ships no plugin for it, which is why streamline.h's
// probe prints "frame warp (reflex 2): no (31)" (eErrorFeatureMissing) on every card.
//
// HOW THIS GETS IT ANYWAY. The same route as chasmlol/reflex2-framewarp-reshade (MIT; its src/latewarp.cpp is
// what this follows): NGX directly, feature id 15 (NVSDK_NGX_Feature_Reserved15), with nvngx_latewarp.dll taken
// from THE FINALS (fetched with DepotDownloader into C:\Users\mrwbh\finals-reflex2, NVIDIA-signed, 310.7).
//
// THE DLL MUST SIT NEXT TO v1.exe. Streamline initialises NGX first (sl.common.dll, before dlss.h), and NGX finds
// feature DLLs only on THAT init's path -- the exe's folder. A path handed to a later init, or to dlss.h's, is
// ignored: tried 2026-12-16, three runs of "create feature (NGX 15) failed: 0xBAD0000B" (UnableToInitializeFeature)
// with the DLL never loaded. The ReShade add-on puts it in Cyberpunk's own folder for the same reason.
//
// WHY DEV ONLY. That DLL is NVIDIA's runtime shipped inside another game -- not ours to ship. So: never in the
// players' build, copied beside v1.exe only for a test and removed after, and tools/package.py skips it by name
// in case one is left behind.
//
// SWITCHES (all env, all off unless set):
//   V2_FRAMEWARP=1             run it: the frame is warped before the HUD goes on
//   V2_FRAMEWARP_YAW=<deg>     a fixed extra turn to the right on top of the late look -- a checkable headless shot
//   V2_FRAMEWARP_TEST_PX=<x>,<y>  a pretend late cursor offset in pixels (+right, +up), through the game's own
//                              sensitivity: the late-look path, tested headless (a background run never takes the mouse)
//
// THE TARGET CAMERA (2026-12-16, "Use latest mouse input"): the frame's own camera turned by the mouse movement
// since this frame's look was taken -- ForestApp::peekMouseLook, read just before the warp, not consumed. First
// person only. It covers the CPU half of the frame; the GPU's own queue after that is not covered yet (that needs
// Latewarp.MatrixBuffer written from another thread as the GPU reaches it).
//
// RESULT 2026-12-16 (RTX 4070, driver 610.88, nvngx_latewarp 310.7): created at 3820x1990 and warped every frame,
// no crash; 5 degrees moved the picture ~88 px the right way. Seen in the shot: the held hand is warped with the
// scene (smeared at its lower edge -- Latewarp.NoWarpMask is for that), and the newly revealed edge is stretched.
//
// NOT YET: the hand masked out (Latewarp.NoWarpMask), and the GPU-queue half of the latency (above).
// ---------------------------------------------------------------------------

#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Texture.h"

namespace v2 {

// A camera as the tracer builds it (V6Camera's pieces): position, right/up/forward basis, tan of the half FOVs.
struct FwCam {
    float pos[3], right[3], up[3], fwd[3];
    float halfW, halfH;
};

// Is the dev switch on (V2_FRAMEWARP=1)? Read once.
bool framewarpWanted();

// THE ESC MENU'S "reflex 2" SWITCH (user 2026-12-16: "put a reflex 2 toggle in the esc menu ... so I can see the game
// with and without it"): with V2_FRAMEWARP=1 the row shows, starting OFF ("keep reflex 2 off by default") -- NVIDIA's
// warp is loaded the first time it is turned on; off again, the frame is shown unwarped (the feature stays built, so on
// again is instant). This session only -- not saved.
bool framewarpOn();
void framewarpSetOn(bool on);

// Warp `color` (displayW x displayH, the HUD-less frame) from `rendered` to `target`, using `depth` (its top-left
// depthW x depthH holds the frame, ndcDepth: 0 near, 1 far). Returns the warped texture to show in place of
// `color`, or nullptr when it did not run (the reason is printed once).
Falcor::Texture *framewarpApply(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Device> &device,
                                Falcor::Texture *color, uint32_t displayW, uint32_t displayH,
                                Falcor::Texture *depth, uint32_t depthW, uint32_t depthH,
                                const FwCam &rendered, const FwCam &target);

// The camera turned `yawDeg` degrees about world up (+ = to the right), for V2_FRAMEWARP_YAW.
FwCam framewarpTurned(const FwCam &c, float yawDeg);

// The camera turned by a mouse look: `yawDeg` about world up (+ right), then `pitchDeg` about its own right axis
// (+ up) -- what applyMouseLook does to yaw_/pitch_, applied to the camera the frame was drawn with.
FwCam framewarpLooked(const FwCam &c, float yawDeg, float pitchDeg);

// Count one frame's late look (degrees, both axes) for the log: every ~600 warped frames it prints the mean and the
// largest, so a play session's game.log says how much the warp is actually correcting.
void framewarpNoteLook(float yawDeg, float pitchDeg);

}  // namespace v2
