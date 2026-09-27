// THE MAIN WORLD'S GENERATED PINES AND FLOWERS, WRITTEN OUT FOR THE ARCADE TOOLS.
//
// world.h grows them at load (World::generateModels) with fixed seeds; this
// calls the same two generators with the SAME seeds, so a map that stands
// these models up is standing up exactly the trees and flowers of the wood.
//
//   g++ -std=c++20 -O2 -I src tests/gen_export.cpp -o build/gen_export.exe
//   build/gen_export.exe ../source/gen/models.bin
//
// Format (little-endian): u32 count; then per model: u32 nameLen, name,
// i32 sx sy sz (Z-up, the .vox layout), sx*sy*sz palette bytes, 255 x RGBA.
#include <cstdio>
#include <string>
#include <vector>

#include "world/pinegen.h"
#include "world/plantgen.h"

using namespace v2;

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "models.bin";
    std::vector<std::pair<std::string, VoxModel>> all;
    // The seeds World::generateModels uses -- keep them in step.
    std::vector<VoxModel> pines = generatePines(0x9A1E5EEDu);
    for (size_t i = 0; i < pines.size(); ++i) all.push_back({"pine_" + std::to_string(i + 1), pines[i]});
    std::vector<VoxModel> fl = generateFlowers(0xF10E5EEDu);
    for (size_t i = 0; i < fl.size(); ++i) all.push_back({"flower_" + std::to_string(i + 1), fl[i]});
    FILE *f = std::fopen(out, "wb");
    if (!f) return std::printf("cannot write %s\n", out), 1;
    const uint32_t n = uint32_t(all.size());
    std::fwrite(&n, 4, 1, f);
    for (auto &kv : all) {
        const uint32_t L = uint32_t(kv.first.size());
        std::fwrite(&L, 4, 1, f);
        std::fwrite(kv.first.data(), 1, L, f);
        const VoxModel &m = kv.second;
        std::fwrite(&m.sx, 4, 1, f);
        std::fwrite(&m.sy, 4, 1, f);
        std::fwrite(&m.sz, 4, 1, f);
        std::fwrite(m.m.data(), 1, m.m.size(), f);
        std::fwrite(m.pal.data(), 4, 255, f);
        std::printf("  %-10s %3d x %3d x %3d\n", kv.first.c_str(), m.sx, m.sy, m.sz);
    }
    std::fclose(f);
    std::printf("wrote %u models to %s\n", n, out);
    return 0;
}
