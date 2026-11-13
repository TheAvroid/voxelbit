// grow_trees.cpp -- TREES GROWN TO MEASURE (user 2026-11-10, earth.bat's live-data test: "I want true trees to the area" ->
// "yes build it that way"): each tree the lidar found, grown by pinegen exactly as the game grows its own -- but to THAT
// tree's measured height and crown width (and the crown's stretch one way), its species and crown form read off its
// shape, a seed of its own: no two alike, none a library copy. Read by tools/live_lidar_test.py.
//
//   g++ -O2 -std=c++17 -I../src grow_trees.cpp -o grow_trees.exe
//   grow_trees.exe trees.txt OUT_DIR      trees.txt: a line a tree -- id kind height_m crown_m asp form seed
//                                          -> OUT_DIR/<id>.vox (the engine's own .vox, voxel/vox.h voxSave)
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>
#include "voxel/vox.h"
#include "world/pinegen.h"
using namespace v2;
using namespace v2::pinegen;

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "grow_trees TREES.txt OUT_DIR\n");
        return 2;
    }
    FILE *f = std::fopen(argv[1], "r");
    if (!f) return 1;
    const std::string out = argv[2];
    std::filesystem::create_directories(out);
    char line[256];
    int n = 0, bad = 0;
    while (std::fgets(line, sizeof line, f)) {
        int id = 0, kind = 0, form = 0;
        float hM = 0.0f, crownM = 0.0f, asp = 1.0f;
        unsigned seed = 1u;
        if (line[0] == '#' || std::sscanf(line, "%d %d %f %f %f %d %u", &id, &kind, &hM, &crownM, &asp, &form, &seed) != 7) continue;
        hM = std::clamp(hM, 2.0f, 70.0f);
        crownM = std::clamp(crownM, 1.2f, 0.9f * hM + 1.0f);
        // ITS BOX: the measured crown across, its stretch the other way, its height -- as pgMakeSlots builds a slot's
        const int sz = int(hM * 10.0f + 0.5f);
        const int sx = std::max(15, int(crownM * 10.0f)) | 1;
        const int sy = std::max(15, int(crownM * 10.0f * std::clamp(asp, 0.5f, 1.0f))) | 1;
        const float mature = pgMatureM(kind);
        const bool young = hM < 0.35f * mature;
        const float a = hM / mature;
        const PgSlot sl{sx, sy, sz, kind, young ? std::clamp(a, 0.1f, 0.9f) : std::clamp(a, 1.0f, 1.8f), 1.0f};
        const PgSlotSpec spec{kind, hM, crownM / hM, std::clamp(asp, 0.5f, 1.0f), form, 0u, "measured"};
        const VoxModel m = pgTreeFrom(seed, spec, sl, young);
        char name[64];
        std::snprintf(name, sizeof name, "/%d.vox", id);
        if (m.sx <= 0 || !voxSave(out + name, m)) ++bad;
        ++n;
    }
    std::fclose(f);
    std::printf("%d trees grown -> %s (%d failed)\n", n, out.c_str(), bad);
    return bad ? 1 : 0;
}
