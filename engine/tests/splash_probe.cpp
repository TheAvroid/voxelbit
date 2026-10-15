// The loading screen, one frame to a PNG, with no window (platform/splash.h).
//
//   splash_probe <assets/loading dir> <out.png> <W> <H> <seconds> <bar 0..1>
//
// Built on its own with cl -- see the command at the bottom -- because the
// point is to look at the screen without launching the game on anybody's
// desktop.
#include "platform/splash.h"

#include <cstdlib>
#include <string>

int main(int argc, char **argv) {
    if (argc == 6 && std::string(argv[1]) == "bench") {   // splash_probe bench <dir> <W> <H> <frames>
        std::printf("%.2f ms a frame\n", v2::Splash::benchFrames(argv[2], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5])));
        return 0;
    }
    if (argc < 7) {
        std::printf("usage: splash_probe <dir> <out.png> <W> <H> <seconds> <bar 0..1>\n");
        return 2;
    }
    const bool ok = v2::Splash::renderPreview(argv[1], argv[2], std::atoi(argv[3]), std::atoi(argv[4]),
                                              std::atof(argv[5]), float(std::atof(argv[6])));
    std::printf("%s %s\n", ok ? "wrote" : "FAILED", argv[2]);
    return ok ? 0 : 1;
}

// cl /nologo /std:c++20 /EHsc /O2 /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I engine\src
//    engine\tests\splash_probe.cpp /Fe:splash_probe.exe
