// export_trees.cpp -- THE TREE ASSET BASE (user 2026-10-29: "lets keep the vox file trees in the files... we should start
// creating an asset base"): every tree on the asset editor's deck (TreeStream::deckTrees with V2_DECK_ALL -- pinegen's
// live slots but the Sierra juniper's and the giant sequoia's, Yosemite's own, then birchgen's aspens), grown exactly as
// the game grows them (the same seeds: generatePines / generateModels), each written as a .vox and read back to check,
// and an index.csv of what each one is. One folder a species under OUT (C:/voxelbit/library/trees -- NOT game/assets:
// tools/package.py ships that folder whole, and this library is hundreds of MB).
//
//   g++ -O2 -std=c++17 -I../src export_trees.cpp -o export_trees.exe     export_trees.exe C:/voxelbit/library/trees
//
// The files are the engine's own .vox (voxel/vox.h voxSave): a model over 256 voxels a side (most adult trees -- a 50 m
// fir is 500 tall) is one model past MagicaVoxel's 256 limit, which the engine reads and MagicaVoxel may not.
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "voxel/vox.h"
#include "world/birchgen.h"
#include "world/pinegen.h"

using namespace v2;
using namespace v2::pinegen;

static std::string slug(std::string s) {
    for (char &c : s) c = (c == ' ' || c == '\'' || c == '(' || c == ')') ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    std::string o;
    for (char c : s)
        if (!(c == '-' && (o.empty() || o.back() == '-'))) o += c;
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o;
}

static const char *regionOf(int slot, int kind) {
    if (pgIsYosemiteSlot(slot)) return "Yosemite";
    if (pgIsRockies(kind)) return "Rockies";
    if (pgIsBasin(kind)) return "Great Basin";
    if (kind == kPgMadrone || kind == kPgTanoak) return "Klamath";
    if (pgIsCoast(kind)) return "Big Sur";
    if (pgIsCity(kind)) return "New York";
    // (the west slope's pine belt -- the deck's "(Sierra Nevada)" labels, user 2026-10-29: "label them nevada")
    if (kind == kPgWhiteFir || kind == kPgIncenseCedar || kind == kPgDouglasFirW || kind == kPgPonderosa ||
        kind == kPgCalBlackOak || kind == kPgCanyonOak || kind == kPgWhiteAlder || kind == kPgCottonwood)
        return "Sierra Nevada";
    return "Sierra";
}

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "export_trees OUT_DIR\n");
        return 2;
    }
    const std::string out = argv[1];
    std::filesystem::create_directories(out);
    FILE *idx = std::fopen((out + "/index.csv").c_str(), "w");
    if (!idx) return 1;
    std::fprintf(idx, "deck,file,species,region,generator,slot,height_m,sx,sy,sz,archetype\n");
    int deck = 0, bad = 0;
    auto write = [&](const VoxModel &m, const std::string &species, const char *region, const char *gen, int slot, const char *arch) {
        ++deck;
        if (m.sx <= 0) { std::printf("deck %3d %s: EMPTY\n", deck, species.c_str()); ++bad; return; }
        const std::string dir = out + "/" + slug(species);
        std::filesystem::create_directories(dir);
        char name[256];
        std::snprintf(name, sizeof name, "%03d_%s_%02dm.vox", deck, slug(species).c_str(), int(std::lround(m.sz * 0.1)));
        const std::string path = dir + "/" + name;
        VoxModel back;
        std::string err;
        const bool ok = voxSave(path, m) && voxLoad(path, &back, &err) && back.sx == m.sx && back.sy == m.sy && back.sz == m.sz;
        if (!ok) ++bad;
        std::fprintf(idx, "%d,%s/%s,%s,%s,%s,%d,%.1f,%d,%d,%d,\"%s\"\n", deck, slug(species).c_str(), name, species.c_str(), region, gen,
                     slot, m.sz * 0.1, m.sx, m.sy, m.sz, arch);
        std::printf("deck %3d  %-34s %-11s %3d x %3d x %3d%s\n", deck, species.c_str(), region, m.sx, m.sy, m.sz, ok ? "" : "  -- WRITE/READ BACK FAILED");
        std::fflush(stdout);
    };
    for (int i = 0; i < kPgLiveCount; ++i) {   // (the deck's order: TreeStream::deckTrees)
        const int kind = kPgSlotSpecs[size_t(i)].kind;
        if (kind == kPgSierraJuniper || kind == kPgSequoia || pgIsRemovedSlot(i)) continue;
        std::string sp = pgKindName(kind);
        if (pgIsYosemiteSlot(i)) sp += " (Yosemite)";
        write(pgTree(pgHash(0x9A1E5EEDu * 31u + 0x5100u + uint32_t(i)), i), sp, regionOf(i, kind), "pinegen", i, kPgSlotSpecs[size_t(i)].arch);
    }
    for (int i = 0; i < birchgen::kCount; ++i) {
        if (birchgen::kSpecs[size_t(i)].kind != birchgen::kAspen) continue;
        write(birchgen::growBirch(0xA5BE17u, i), "quaking aspen", "Sierra+Rockies", "birchgen", i, birchgen::kSpecs[size_t(i)].what);
    }
    std::fclose(idx);
    std::printf("%d trees -> %s (%d failed)\n", deck, out.c_str(), bad);
    return bad ? 1 : 0;
}
