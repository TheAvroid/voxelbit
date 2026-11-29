// export_one_tree.cpp -- ONE pinegen slot as a .vox, grown exactly as the game grows it (export_trees.cpp's seed), written
// with the engine's voxSave and read back to check (user 2026-11-29: "give me that spruce in a vox file" -- slot 268, the
// sapling Engelmann spruce on asset.bat's "all the saplings" scene).
//
//   g++ -O2 -std=c++17 -Istub -I../src export_one_tree.cpp -o export_one_tree.exe     export_one_tree.exe SLOT OUT.vox
// (stub/Core/Platform/OS.h stands in for Falcor's: core/assetroot.h asks it only for the runtime folder)
#include <cstdio>
#include <cstdlib>
#include <string>

#include "voxel/vox.h"
#include "world/pinegen.h"

using namespace v2;
using namespace v2::pinegen;

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "export_one_tree SLOT OUT.vox\n");
        return 2;
    }
    const int slot = std::atoi(argv[1]);
    if (slot < 0 || slot >= kPgLiveCount) {
        std::fprintf(stderr, "slot %d: not a live pinegen slot (0..%d)\n", slot, kPgLiveCount - 1);
        return 2;
    }
    const VoxModel m = pgTree(pgHash(0x9A1E5EEDu * 31u + 0x5100u + uint32_t(slot)), slot);
    if (m.sx <= 0 || !voxSave(argv[2], m)) {
        std::fprintf(stderr, "slot %d: could not grow or write %s\n", slot, argv[2]);
        return 1;
    }
    VoxModel back;
    std::string err;
    if (!voxLoad(argv[2], &back, &err) || back.sx != m.sx || back.sy != m.sy || back.sz != m.sz || back.m != m.m) {
        std::fprintf(stderr, "%s: read back differs (%s)\n", argv[2], err.c_str());
        return 1;
    }
    size_t n = 0;
    for (uint8_t v : m.m) n += v != 0;
    std::printf("slot %d (%s): %d x %d x %d, %zu voxels, %.1f m -> %s (read back: identical)\n", slot, kPgSlotSpecs[size_t(slot)].arch,
                m.sx, m.sy, m.sz, n, double(m.sz) * 0.1, argv[2]);
    return 0;
}
