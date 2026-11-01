// export_props.cpp -- THE REST OF THE ASSET BASE (user 2026-10-31: "import shrubs, mushrooms, and rocks from the modern
// voxelbit to the webgpu version"): the models the game GROWS rather than loads, grown exactly as it grows them, each
// written as a .vox and read back to check, with an index.csv per kind. Beside export_trees' trees under OUT
// (C:/voxelbit/library -- NOT game/assets, see export_trees.cpp):
//
//   shrubs/     shrubgen: the Colorado/Sierra set (generateColoradoShrubs(0xC0105EED), kCoSlots) and v1.6's Sierra
//               chaparral (generateSierraShrubs(0x5EE0A5), kSgSlots) -- TreeStream's two calls
//   mushrooms/  plantgen: every variant of the four species, on mushModel's seeds (0x5A00 + species, variant)
//   rocks/      stonegen: the grown boulder library (generateBoulderLibrary(0xB01D5EED)) with each stone's ground line
//
//   g++ -O2 -std=c++17 -I../src export_props.cpp -o export_props.exe     export_props.exe C:/voxelbit/library
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "voxel/vox.h"
#include "world/plantgen.h"
#include "world/shrubgen.h"
#include "world/stonegen.h"

using namespace v2;

static std::string slug(std::string s) {
    for (char &c : s) c = (c == ' ' || c == '\'' || c == '(' || c == ')') ? '-' : char(std::tolower(static_cast<unsigned char>(c)));
    std::string o;
    for (char c : s)
        if (!(c == '-' && (o.empty() || o.back() == '-'))) o += c;
    while (!o.empty() && o.back() == '-') o.pop_back();
    return o;
}

// The Sierra species TreeStream plants on the Tahoe maps (sierra-real-species): CoSpecies 7-14, plus the Great Basin's
// sagebrush and bitterbrush on the east shore. The rest of kCoSlots is Colorado's.
static const char *coRegion(int sp) {
    using namespace shrubgen;
    if (sp == kCoSagebrush || sp == kCoBitterbrush) return "Great Basin";
    if (sp >= kCoTobaccoBrush) return "Sierra";
    return "Rockies";
}

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "export_props LIBRARY_DIR\n");
        return 2;
    }
    const std::string root = argv[1];
    int bad = 0;
    // one file: write, read back, compare
    auto save = [&](const VoxModel &m, const std::string &dir, const std::string &name) {
        std::filesystem::create_directories(dir);
        VoxModel back;
        std::string err;
        const bool ok = m.sx > 0 && voxSave(dir + "/" + name, m) && voxLoad(dir + "/" + name, &back, &err) && back.sx == m.sx &&
                        back.sy == m.sy && back.sz == m.sz;
        if (!ok) ++bad, std::printf("  %s/%s -- WRITE/READ BACK FAILED %s\n", dir.c_str(), name.c_str(), err.c_str());
        return ok;
    };
    char name[256];

    {   // shrubs
        const std::string out = root + "/shrubs";
        FILE *idx = std::fopen((out + "/index.csv").c_str(), (std::filesystem::create_directories(out), "w"));
        if (!idx) return 1;
        std::fprintf(idx, "n,file,species,region,generator,slot,height_m,sx,sy,sz\n");
        int n = 0;
        const std::vector<VoxModel> co = generateColoradoShrubs(0xC0105EEDu);
        for (size_t i = 0; i < co.size() && i < shrubgen::kCoSlots.size(); ++i) {
            const int sp = shrubgen::kCoSlots[i].species;
            const std::string s = shrubgen::coSpeciesName(sp);
            std::snprintf(name, sizeof name, "%03d_%s_%03dcm.vox", ++n, slug(s).c_str(), co[i].sz * 10);
            save(co[i], out + "/" + slug(s), name);
            std::fprintf(idx, "%d,%s/%s,%s,%s,coShrub,%zu,%.1f,%d,%d,%d\n", n, slug(s).c_str(), name, s.c_str(), coRegion(sp), i,
                         co[i].sz * 0.1, co[i].sx, co[i].sy, co[i].sz);
        }
        const std::vector<VoxModel> sg = generateSierraShrubs(0x5EE0A5u);
        for (size_t i = 0; i < sg.size() && i < shrubgen::kSgSlots.size(); ++i) {
            const std::string s = shrubgen::sgSpeciesName(shrubgen::kSgSlots[i].species);
            std::snprintf(name, sizeof name, "%03d_%s_%03dcm.vox", ++n, slug(s).c_str(), sg[i].sz * 10);
            save(sg[i], out + "/" + slug(s), name);
            std::fprintf(idx, "%d,%s/%s,%s,Sierra,sgShrub,%zu,%.1f,%d,%d,%d\n", n, slug(s).c_str(), name, s.c_str(), i,
                         sg[i].sz * 0.1, sg[i].sx, sg[i].sy, sg[i].sz);
        }
        std::fclose(idx);
        std::printf("%d shrubs -> %s\n", n, out.c_str());
    }
    {   // mushrooms
        const std::string out = root + "/mushrooms";
        FILE *idx = std::fopen((out + "/index.csv").c_str(), (std::filesystem::create_directories(out), "w"));
        if (!idx) return 1;
        std::fprintf(idx, "n,file,species,variant,height_cm,sx,sy,sz\n");
        int n = 0;
        for (int sp = 0; sp < plantgen::kShKinds; ++sp)
            for (int i = 0; i < plantgen::kShVariants[sp]; ++i) {
                const VoxModel m = plantgen::plBuildChecked(0x5A00u + uint32_t(sp), uint32_t(i),
                                                            [sp, i](plantgen::PlRng &r, bool full) { return plantgen::plShroomRaw(sp, i, r, full); });
                const std::string s = plantgen::plShroomName(sp);
                std::snprintf(name, sizeof name, "%03d_%s_%02d.vox", ++n, slug(s).c_str(), i);
                save(m, out + "/" + slug(s), name);
                std::fprintf(idx, "%d,%s/%s,%s,%d,%d,%d,%d,%d\n", n, slug(s).c_str(), name, s.c_str(), i, m.sz * 10, m.sx, m.sy, m.sz);
            }
        std::fclose(idx);
        std::printf("%d mushrooms -> %s\n", n, out.c_str());
    }
    {   // rocks
        const std::string out = root + "/rocks";
        FILE *idx = std::fopen((out + "/index.csv").c_str(), (std::filesystem::create_directories(out), "w"));
        if (!idx) return 1;
        std::fprintf(idx, "n,file,len_m,wid_m,high_m,ground,along_y,sx,sy,sz\n");
        int n = 0;
        for (const stonegen::Boulder &b : stonegen::generateBoulderLibrary(0xB01D5EEDu)) {
            std::snprintf(name, sizeof name, "%03d_boulder_%03dcm.vox", ++n, int(std::lround(b.len * 100)));
            save(b.model, out, name);
            std::fprintf(idx, "%d,%s,%.2f,%.2f,%.2f,%d,%d,%d,%d,%d\n", n, name, b.len, b.wid, b.high, b.ground, b.alongY ? 1 : 0,
                         b.model.sx, b.model.sy, b.model.sz);
        }
        std::fclose(idx);
        std::printf("%d rocks -> %s\n", n, out.c_str());
    }
    std::printf("%d failed\n", bad);
    return bad ? 1 : 0;
}
