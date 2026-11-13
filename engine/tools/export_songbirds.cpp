// export_songbirds.cpp -- THE GAME'S SONGBIRDS, AS THE GAME GROWS THEM (user 2026-11-06: "wrong song birds. dont use the
// song birds from the vox files. use them from the actual game"). By default the game does not load life/<name>/*.vox:
// Birds::init paints the grown hummingbird's body as the blue jay, the robin and the cardinal (songgen::perchFrameAs /
// airFrameAs with kHummingbird, birds.cpp's humPaint). This grows exactly those, at the game's voxel (songgen::voxelM),
// and writes each as a .vox (read back to check):
//
//   OUT/<blue_bird|robin|cardinal>/perch.vox      the perched bird, facing -y (perchFrameAs frame 0)
//   OUT/<name>/air_0..8.vox                         airFrameAs 0..8: the wing beat 0-6, the glide 7, the flare 8
//
//   g++ -O2 -std=c++17 -I../src export_songbirds.cpp -o export_songbirds.exe     export_songbirds.exe OUT
#include <cstdio>
#include <filesystem>
#include <string>

#include "ai/songgen.h"   // (not ai/birds.h: it pulls in the renderer)
#include "voxel/vox.h"

using namespace v2;

int main(int argc, char **argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: export_songbirds OUT\n"); return 2; }
    const std::string out = argv[1];
    static const char *kNames[3] = {"blue_bird", "robin", "cardinal"};
    int bad = 0;
    for (int s = 0; s < 3; ++s) {
        const std::string dir = out + "/" + kNames[s];
        std::filesystem::create_directories(dir);
        auto save = [&](const std::string &name, const VoxModel &m) {
            VoxModel back;
            std::string err;
            const bool ok = m.sx > 0 && voxSave(dir + "/" + name, m) && voxLoad(dir + "/" + name, &back, &err) && back.sx == m.sx &&
                            back.sy == m.sy && back.sz == m.sz && back.m == m.m;
            int n = 0;
            for (uint8_t c : m.m) n += c != 0;
            std::printf("%-10s %-10s %2dx%2dx%2d %4d voxels %s\n", kNames[s], name.c_str(), m.sx, m.sy, m.sz, n, ok ? "ok" : "FAILED");
            bad += !ok;
        };
        // (birds.cpp's turnEnd, kBirdSlowFrames / 2 - 1 = 2 * kBirdFrames(11) / 2 - 1 = 10; frame 0 faces -y either way)
        save("perch.vox", songgen::perchFrameAs(songgen::kHummingbird, songgen::Kind(s), 0, 10));
        for (int f = 0; f < songgen::kAirFrames; ++f)
            save("air_" + std::to_string(f) + ".vox", songgen::airFrameAs(songgen::kHummingbird, songgen::Kind(s), f, 0.0f));
    }
    std::printf("songgen voxel %.3f m -- %s\n", songgen::voxelM(), bad ? "SOME FAILED" : "all written and read back");
    return bad ? 1 : 0;
}
