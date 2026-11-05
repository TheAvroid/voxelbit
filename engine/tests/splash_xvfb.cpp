// splash_xvfb.cpp -- the Linux loading screen (platform/splash_linux.cpp) on its own, for an OFF-SCREEN look at it.
// (2026-11-04: the rule is that no test puts anything on the user's screen, and the loading screen is a window.)
// Run it under Xvfb and grab that display -- engine/tools/splash_xvfb.sh does both. A fake load: `marks` milestones over
// `secs` seconds, then the first frame (finish), then out. V2_SPLASH_SILENT=1 keeps the tick off the speakers.
//   splash_xvfb <assets/loading dir> <W> <H> <secs> <marks>
#include "platform/splash.h"
#include "core/loadtrace.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char **argv) {
    if (argc < 6) {
        std::fprintf(stderr, "usage: splash_xvfb <dir> <W> <H> <secs> <marks>\n");
        return 2;
    }
    const int W = std::atoi(argv[2]), H = std::atoi(argv[3]), marks = std::atoi(argv[5]);
    const double secs = std::atof(argv[4]);
    v2::Splash &s = v2::Splash::get();
    s.start(argv[1], true, W, H);
    for (int i = 0; i < marks; ++i) {
        std::this_thread::sleep_for(std::chrono::duration<double>(secs / marks));
        v2::loadMarkCount().fetch_add(1);
    }
    s.finish();
    for (int i = 0; i < 300 && s.up(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::printf("splash_xvfb: done\n");
    return 0;
}
