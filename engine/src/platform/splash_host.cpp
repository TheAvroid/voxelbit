// -----------------------------------------------------------------------------
// voxelbit-splash.exe -- THE LOADING SCREEN BEFORE THE GAME EXISTS (user 2026-10-14: "as soon as I close the game and
// try to open up a new instance nothing happens for like 20 seconds. can you fix this").
//
// run.bat rebuilds a stale game before it starts it (changes land on the next launch), and the build is hidden: ~20 s
// of nothing. When there is a build to do, run.bat starts a COPY of this first (the build may relink this very file),
// and the loading screen is up at once -- platform/splash.h's own, in its pre-launch mode (Splash::startPre): the video
// running, the bar at its start. It ends itself the moment the game's screen is up over it (the game carries the video
// on from the same frame), or after five minutes; run.bat ends it if the build fails.
//
//   voxelbit-splash.exe <engine\assets\loading> [W H]      (W x H: the game's window, defaults::kWidth x kHeight)
// -----------------------------------------------------------------------------
#include "platform/splash.h"

#include <cstdlib>

#include "core/defaults.h"

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    if (__argc < 2) return 2;
    const int W = __argc >= 4 ? std::atoi(__argv[2]) : v2::defaults::kWidth;
    const int H = __argc >= 4 ? std::atoi(__argv[3]) : v2::defaults::kHeight;
    v2::Splash &s = v2::Splash::get();
    s.startPre(__argv[1], W > 0 ? W : v2::defaults::kWidth, H > 0 ? H : v2::defaults::kHeight);
    s.wait();
    return 0;
}
