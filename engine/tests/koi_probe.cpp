// koi_probe.cpp -- the grown koi's swim frames as .vox files (ai/fishgen.h's kKoi), for the asset editor's life folder.
//   g++ -std=c++20 -O2 -I src tests/koi_probe.cpp -o build/koi_probe.exe
//   build/koi_probe.exe OUTDIR      (writes OUTDIR/NN.vox, one per swim frame, and prints each box)
#include "ai/fishgen.h"

#include <cstdio>
#include <string>

using namespace v2;

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : ".";
    const int n = fishgen::framesOf(fishgen::kKoi);
    for (int f = 0; f < n; ++f) {
        const VoxModel m = fishgen::frame(fishgen::kKoi, f);
        size_t solid = 0;
        for (auto c : m.m) solid += c != 0;
        char name[32];
        std::snprintf(name, sizeof name, "/%02d.vox", f);
        const bool ok = voxSave(dir + name, m);
        std::printf("frame %d: %dx%dx%d, %zu voxels%s\n", f, m.sx, m.sy, m.sz, solid, ok ? "" : "  (SAVE FAILED)");
    }
    return 0;
}
