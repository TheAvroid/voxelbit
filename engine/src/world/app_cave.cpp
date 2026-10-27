// ---------------------------------------------------------------------------
// app_cave.cpp -- THE CAVES' ForestApp side (declared in world/app_cave.inl; the shape and its dressing are
// world/cavegen.h). User 2026-10-26: "we need caves to our terrain. We need natural caves. caves that are lush and green
// with light sources. caves full of life ... any libraries we can use? we attempted caves in the past but failed" ->
// "yes" to one prototype cave near spawn, judged in motion before any spread.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <map>
#include <set>
#include <future>
#include "world/cavegen.h"
#include "world/plantgen.h"
#include "ai/batgen.h"
#include "ai/mammalgen.h"

namespace v2 {

// WHERE THE CAVES ARE, AND WHAT SHAPE (user 2026-10-26: "Use the USGS karst map as the placement rule for where caves can
// appear" + "Convert one or two real scans (Elaphes first) into voxels as cave shapes ... instead of the shapes I
// generated"): the map's <name>.vbcaves beside its .vbdem (tools/cave_sites.py, a line a cave -- the scan, its mouth in the
// karst, the way in, how it is laid), each cave the scan's own air (game/assets/caves/<scan>.vbcave, tools/cave_scan.py).
// No file, no cave: there is no cave off the karst. (The generated first cave -- cave::firstShape, at world -8377 11529 on
// granite -- is kept in cavegen.h, unused.)
namespace {
struct CaveSite {
    std::string scan;
    double x = 0.0, z = 0.0;
    float ux = 1.0f, uz = 0.0f, u0 = 0.0f, yfloor = 0.0f, scale = 1.0f, ex = 0.0f, ey = 0.0f;
    bool rot = false;
};
std::vector<CaveSite> readCaveSites(const std::string &demPath) {
    std::vector<CaveSite> out;
    std::string p = demPath;
    const size_t dot = p.rfind(".vbdem");
    if (dot == std::string::npos) return out;
    p = p.substr(0, dot) + ".vbcaves";
    FILE *f = std::fopen(p.c_str(), "r");
    if (!f) return out;
    char name[64];
    CaveSite s;
    int rot = 0;
    while (std::fscanf(f, "%63s %lf %lf %f %f %f %f %d %f %f %f", name, &s.x, &s.z, &s.ux, &s.uz, &s.u0, &s.yfloor, &rot, &s.scale,
                       &s.ex, &s.ey) == 11) {
        s.scan = name, s.rot = rot != 0;
        out.push_back(s);
    }
    std::fclose(f);
    return out;
}
}   // namespace

void ForestApp::loadCaves() {
    caves_.clear();
    if (opt_.playerBuild || !clip_.ok || std::getenv("V2_NO_CAVES")) return;
    // (Tahoe's: the site is a place on its map)
    if (opt_.clipDem.find("tahoe") == std::string::npos) return;
    const auto t0 = std::chrono::steady_clock::now();
    // THE GROUND'S COLOURS for the model's top: the photograph's eight (the cover's own ramp, as the ground draws a bare
    // column), as rock (half granite), as soil, as grass (greened) -- so the hillside over the cave reads as the hillside
    const DemTiles &dt = clip_.demTiles();
    uint8_t surface[cave::kSurfaceN][3];
    for (int p = 0; p < 8; ++p) {
        const int q = std::min(p, std::max(0, dt.rampCount - 1));
        const int r = dt.rampCount > 0 ? dt.ramp[3 * q] : 140, g = dt.rampCount > 0 ? dt.ramp[3 * q + 1] : 132,
                  b = dt.rampCount > 0 ? dt.ramp[3 * q + 2] : 120;
        const uint8_t rock[3] = {uint8_t((r + 150) / 2), uint8_t((g + 146) / 2), uint8_t((b + 138) / 2)};
        const uint8_t soil[3] = {uint8_t(r), uint8_t(g), uint8_t(b)};
        const uint8_t grass[3] = {uint8_t(r * 8 / 10), uint8_t(std::min(255, g * 105 / 100)), uint8_t(b * 7 / 10)};
        for (int c = 0; c < 3; ++c) surface[p][c] = rock[c], surface[8 + p][c] = soil[c], surface[16 + p][c] = grass[c];
    }
    // YOUR CAVE BY DEFAULT (user 2026-10-26: "can you revert changes, bring back my old cave"): the generated first cave
    // (cave::firstShape) at its own site, the foot of a 45-50 degree face 220 m east-north-east of home 2, the way in
    // north-east. The karst-placed SCAN (the real Elaphes, tools/cave_sites.py's .vbcaves) only with V2_CAVE_SCAN=1.
    const bool useScan = std::getenv("V2_CAVE_SCAN") != nullptr;
    const std::vector<CaveSite> sites = useScan ? readCaveSites(opt_.clipDem) : std::vector<CaveSite>{};
    if (useScan && sites.empty()) {
        std::printf("  caves    none: no karst cave site for this map (tools/cave_karst.py, tools/cave_sites.py)\n");
        return;
    }
    CaveSite site;
    site.scan = "first", site.x = -8377.0, site.z = 11529.0, site.ux = 0.70710678f, site.uz = -0.70710678f;
    if (useScan) site = sites.front();   // (one cave for now)
    static cave::Scan scan;   // (the scan's air: kept while the shape is built)
    if (useScan && !cave::loadScan(v2::asset("game/assets/caves/" + site.scan + ".vbcave"), &scan)) {
        std::printf("  caves    the scan %s did not load (game/assets/caves/%s.vbcave)\n", site.scan.c_str(), site.scan.c_str());
        return;
    }
    const double kCave1X = site.x, kCave1Z = site.z;
    const float kCave1InX = site.ux, kCave1InZ = site.uz;
    cave::ScanPlace place;
    if (useScan) {
        place.scan = &scan;
        place.u0 = site.u0, place.yfloor = site.yfloor, place.scale = site.scale, place.ex = site.ex, place.ey = site.ey, place.rot180 = site.rot;
    }
    const double reach = useScan ? 30.0 + double(scan.nx + scan.ny) * double(place.cs()) : 80.0;
    const DemTiles::View view = clip_.viewWorld(kCave1X - reach, kCave1Z - reach, kCave1X + reach, kCave1Z + reach);
    auto topVox = [this](int64_t ci, int64_t cj) { return clip_.groundTopVox(ci, cj); };
    auto look = [&](int64_t ci, int64_t cj) {
        const uint32_t t = clip_.groundTexel(ci, cj, view);
        const uint32_t fam = (t >> 19) & 7u, photo = (t >> 29) & 7u;
        const int bucket = fam == ClipGround::Rock ? 0 : (fam == ClipGround::Grass || fam == ClipGround::Moss) ? 2 : 1;
        return bucket * 8 + int(photo);
    };
    cave::Out out;
    const int mouthTop = clip_.groundTopVox(int64_t(std::floor(kCave1X / VOXEL_M)), int64_t(std::floor(kCave1Z / VOXEL_M)));
    const cave::Shape shape = useScan ? cave::scanShape(place, site.scale) : cave::firstShape();
    // THE FOREST'S MUSHROOMS (user 2026-10-26: "for the mushroom use the same assets from the pine forest terrain"): four
    // ages of each of the four, on the forest's own seeds (treestream.cpp's mushModel) -- the same models you meet there
    std::vector<VoxModel> shrooms;
    for (int sp = 0; sp < plantgen::kShKinds; ++sp)
        for (int q = 0; q < 4; ++q) {
            const int i = (2 * q + 1) * plantgen::kShVariants[sp] / 8;
            VoxModel m = plantgen::plBuildChecked(0x5A00u + uint32_t(sp), uint32_t(i),
                                                  [sp, i](plantgen::PlRng &r, bool full) { return plantgen::plShroomRaw(sp, i, r, full); });
            if (m.sx > 0) shrooms.push_back(std::move(m));
        }
    if (!cave::build(kCave1X, kCave1Z, kCave1InX, kCave1InZ, topVox, look, surface, &out, shape, &shrooms)) {
        std::printf("  caves    the first cave did not build (no ground there?)\n");
        return;
    }
    const double genMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    // ITS GLOW: the worms' green and the mushrooms' warm caps go to their emitters (the night eyes', the sparks'), off the
    // list again once the model is in -- as the torch's flame
    const size_t forcedWas = world_.forcedColour_.size();
    world_.forceModelColour(cave::kGlowWormRgb[0], cave::kGlowWormRgb[1], cave::kGlowWormRgb[2], world_.behaviourMtl(4));
    world_.forceModelColour(cave::kGlowCapRgb[0], cave::kGlowCapRgb[1], cave::kGlowCapRgb[2], world_.behaviourMtl(0));
    world_.forceModelColour(cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], world_.behaviourMtl(0));
    // ...AND EVERY PLANT ITS OWN MODEL (cave::Out::flora -- see tickCaveFlora): its voxels in their own box, the cave's
    // palette; its middle at rest and the point it swings about
    std::vector<CaveLive::Plant> plants;
    for (const cave::Out::Flora &f : out.flora) {
        if (int(plants.size()) >= kCaveFloraSlots) break;
        int x0 = 1 << 30, y0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), z1 = -(1 << 30);
        for (const auto &c : f.cells)
            x0 = std::min(x0, c[0]), x1 = std::max(x1, c[0]), y0 = std::min(y0, c[1]), y1 = std::max(y1, c[1]),
            z0 = std::min(z0, c[2]), z1 = std::max(z1, c[2]);
        VoxModel pm;
        pm.sx = x1 - x0 + 1, pm.sy = z1 - z0 + 1, pm.sz = y1 - y0 + 1;   // (MagicaVoxel's: x, depth, up)
        pm.pal = out.model.pal;
        pm.m.assign(size_t(pm.sx) * size_t(pm.sy) * size_t(pm.sz), 0);
        for (const auto &c : f.cells)
            pm.m[size_t(c[0] - x0) + size_t(c[2] - z0) * size_t(pm.sx) + size_t(c[1] - y0) * size_t(pm.sx) * size_t(pm.sy)] = uint8_t(c[3]);
        CaveLive::Plant pl;
        pl.model = world_.addFlyerModel(pm, "cave plant", &pl.sx, &pl.sy, &pl.sz, /*keepVoxels=*/false, /*matchTol=*/0);
        if (pl.model < 0) continue;
        pl.kind = f.kind;
        pl.cx = (double(out.ci0 + x0) + 0.5 * double(x1 - x0 + 1)) * double(VOXEL_M);
        pl.cz = (double(out.cj0 + z0) + 0.5 * double(z1 - z0 + 1)) * double(VOXEL_M);
        pl.cy = (float(out.baseVox + y0) + 0.5f * float(y1 - y0 + 1)) * VOXEL_M;
        // (a hanger swings from its top face, a plant from its foot)
        const bool hangs = f.kind == cave::Out::kFloraVine || f.kind == cave::Out::kFloraBlossom;
        pl.px = (double(out.ci0 + f.px) + 0.5) * double(VOXEL_M), pl.pz = (double(out.cj0 + f.pz) + 0.5) * double(VOXEL_M);
        pl.py = float(out.baseVox + f.py + (hangs ? 1 : 0)) * VOXEL_M;
        // HOW FAR: a long vine a little less per metre than a short one, a fern more, a mushroom's cap a touch
        const float len = float(y1 - y0 + 1) * VOXEL_M;
        pl.swingRad = f.kind == cave::Out::kFloraVine ? std::min(0.07f, 0.05f / std::max(0.6f, std::sqrt(len)))
                    : f.kind == cave::Out::kFloraFern ? 0.07f : f.kind == cave::Out::kFloraBlossom ? 0.05f : 0.025f;
        pl.phase = float((uint32_t(f.px) * 73856093u ^ uint32_t(f.pz) * 19349663u ^ uint32_t(f.py) * 83492791u) % 6283u) * 0.001f;
        plants.push_back(pl);
    }
    world_.forcedColour_.resize(forcedWas);
    // THE GROUND, THREE WAYS (cavegen.h, Out): dug to the cave's bottom where it comes out (the shelter's mouth, the
    // skylight -- the model is the ground there), a hollow under its own top everywhere else, and every owned column cut
    // down for the walk, which stands on the cave's voxels instead
    clip_.carveColumns(out.dug, out.baseVox, out.ci0, out.cj0, out.ci0 + out.sx, out.cj0 + out.sz);
    std::vector<uint8_t> dugKept;   // (the dug mask, kept for the tools -- CaveLive::dugMask)
    {   // ...and nothing streamed stands over the dug ground (the first look at the 2x mouth: a boulder in the air there)
        std::vector<uint8_t> dugMask(size_t(out.sx) * size_t(out.sz), 0);
        for (const auto &c : out.dug) {
            const int64_t x = c.first - out.ci0, z = c.second - out.cj0;
            if (x >= 0 && z >= 0 && x < out.sx && z < out.sz) dugMask[size_t(x) + size_t(z) * size_t(out.sx)] = 1;
        }
        dugKept = dugMask;
        trees_.addNoPlace(out.ci0, out.cj0, out.sx, out.sz, std::move(dugMask));
    }
    clip_.setWalkCut(out.owned, out.baseVox);   // (on only while the player is inside -- tickCaves)
    std::vector<uint32_t> hollowKept = out.hollow;
    clip_.setHollow(out.ci0, out.cj0, out.sx, out.sz, std::move(out.hollow));
    CaveLive c;
    c.sx = out.sx, c.sy = out.sy, c.sz = out.sz;
    c.vox = std::move(out.model.m), c.pal = out.model.pal;
    c.hollow = std::move(hollowKept), c.dugMask = std::move(dugKept);
    c.ci0 = out.ci0, c.cj0 = out.cj0;
    c.baseVox = out.baseVox;
    c.walk = std::move(out.walk);
    c.colTop = std::move(out.colTop);
    c.surf = std::move(out.surf);
    c.lights = std::move(out.lights);
    c.mouthX = kCave1X, c.mouthZ = kCave1Z, c.inX = kCave1InX, c.inZ = kCave1InZ;
    c.mouthTopVox = mouthTop;
    if (useScan) c.roomU = shape.tpU, c.roomV = shape.tpV, c.roomFloorM = shape.tpFloor;
    else c.roomU = shape.rooms.front().u - 6.0f, c.roomV = 0.0f, c.roomFloorM = shape.rooms.front().floor;   // (6 m short of the chamber's middle)
    c.roosts = std::move(out.roosts), c.runs = std::move(out.runs), c.drips = std::move(out.drips);
    c.plants = std::move(plants);
    // THE MOUTH AS THE SKY'S WINDOW (user 2026-10-26: "the cave is still very noisy" -- TraceLights' cavePortalShare): the
    // cave's air (no voxel, rock over it in its column) that has open air beside it (over that column's top), which is
    // where the sky comes in, within 60 m of the mouth; fitted with a rectangle across the way in at their mean depth
    // (their 1st..99th percentile wide and high, 20 cm over)
    {
        const double vx = -double(c.inZ), vz = double(c.inX);
        std::vector<float> us, vs, ys;
        const int dx4[4] = {1, -1, 0, 0}, dz4[4] = {0, 0, 1, -1};
        const size_t SX = size_t(c.sx), SXZ = size_t(c.sx) * size_t(c.sz);
        for (int z = 0; z < c.sz; ++z)
            for (int x = 0; x < c.sx; ++x) {
                const int top = c.colTop[size_t(x) + size_t(z) * SX];
                if (top <= 0) continue;
                const double wx = (double(c.ci0 + x) + 0.5) * double(VOXEL_M) - c.mouthX;
                const double wz = (double(c.cj0 + z) + 0.5) * double(VOXEL_M) - c.mouthZ;
                if (wx * wx + wz * wz > 60.0 * 60.0) continue;
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dx4[k], nz = z + dz4[k];
                    if (nx < 0 || nz < 0 || nx >= c.sx || nz >= c.sz) continue;
                    const int open = c.colTop[size_t(nx) + size_t(nz) * SX];
                    if (open <= 0 || open >= top) continue;
                    for (int yl = open; yl < top - 1; ++yl) {   // (over the neighbour's top, under this column's)
                        if (c.walk[size_t(x) + size_t(z) * SX + size_t(yl) * SXZ]) continue;
                        us.push_back(float(wx * double(c.inX) + wz * double(c.inZ)));
                        vs.push_back(float(wx * vx + wz * vz));
                        ys.push_back((float(c.baseVox + yl) + 0.5f) * VOXEL_M);
                    }
                }
            }
        if (us.size() >= 50) {
            auto pct = [](std::vector<float> v, float q) {
                const size_t k = std::min(v.size() - 1, size_t(q * float(v.size() - 1)));
                std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
                return v[k];
            };
            double um = 0.0;
            for (float u : us) um += double(u);
            um /= double(us.size());
            const float v0 = pct(vs, 0.01f) - 0.2f, v1 = pct(vs, 0.99f) + 0.2f;
            const float y0 = pct(ys, 0.01f) - 0.2f, y1 = pct(ys, 0.99f) + 0.2f;
            const double vm = 0.5 * double(v0 + v1);
            c.portal = true;
            c.portalX = c.mouthX + um * double(c.inX) + vm * vx, c.portalZ = c.mouthZ + um * double(c.inZ) + vm * vz;
            c.portalY = 0.5f * (y0 + y1);
            c.portalA = Vec3(float(vx), 0.0f, float(vz)) * (0.5f * (v1 - v0));
            c.portalB = Vec3(0.0f, 0.5f * (y1 - y0), 0.0f);
            std::printf("  caves    its mouth, the sky's window in: %.1f x %.1f m, %.1f m in, from %zu cells of its air by the "
                        "open way in\n", double(v1 - v0), double(y1 - y0), um, us.size());
        } else {
            std::printf("  caves    its mouth: only %zu cells of its air by open air -- no window for the sky\n", us.size());
        }
    }
    // THE LIGHTS MERGED (user 2026-10-26: "have the on 24/7" -- every light lit at once wants few enough of them for the
    // bulb slots): the glow-mushroom clusters and berried vines within the same 5 m CUBE become one light -- AT ONE OF
    // THEM, the one nearest the cube's middle of theirs, not at that middle (user 2026-10-26: "the graininess is happening
    // all inside the cave": the middle of a vine on one wall and a cluster on the other, or of a floor and a ceiling 8 m
    // over it -- the cells were flat -- stood in mid-air or INSIDE the rock, and a bulb in the rock reached the cave only
    // through the cracks between its voxels: sparkles of light, and every bounce off them as grain)
    {
        constexpr double kCellM = 5.0;
        std::map<std::array<int64_t, 3>, std::vector<std::array<double, 3>>> cell;
        for (const auto &l : c.lights)
            cell[{int64_t(std::floor(l[0] / kCellM)), int64_t(std::floor(l[1] * double(VOXEL_M) / kCellM)), int64_t(std::floor(l[2] / kCellM))}]
                .push_back(l);
        const size_t was = c.lights.size();
        int inRock = 0;   // (how many the middles would have buried)
        c.lights.clear();
        for (const auto &kv : cell) {
            double mx = 0.0, my = 0.0, mz = 0.0;
            for (const auto &l : kv.second) mx += l[0], my += l[1], mz += l[2];
            const double n = double(kv.second.size());
            mx /= n, my /= n, mz /= n;
            {
                const int x = int(std::floor(mx / double(VOXEL_M))) - int(c.ci0), z = int(std::floor(mz / double(VOXEL_M))) - int(c.cj0);
                const int y = int(std::floor(my)) - c.baseVox;
                if (x >= 0 && z >= 0 && y >= 0 && x < c.sx && z < c.sz && y < c.sy &&
                    c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)])
                    ++inRock;
            }
            const std::array<double, 3> *best = &kv.second.front();
            double bd = 1e30;
            for (const auto &l : kv.second) {
                const double d = (l[0] - mx) * (l[0] - mx) + (l[2] - mz) * (l[2] - mz) + (l[1] - my) * (l[1] - my) * 0.01;
                if (d < bd) bd = d, best = &l;
            }
            c.lights.push_back(*best);
        }
        std::printf("  caves    %zu lights merged into %zu (one a 5 m cube, at one of its own -- %d middles would have stood in the rock)\n",
                    was, c.lights.size(), inRock);
    }
    for (cave::Out::Shroom &sh : out.shrooms)
        c.shrooms.push_back(CaveLive::Shroom{sh.x0, sh.z0, sh.w, sh.d, sh.y0, sh.h, std::move(sh.top)});
    // THE TILES (CaveLive::tiles): kCaveTile x kCaveTile columns each, the rows they hold
    c.tilesX = (c.sx + kCaveTile - 1) / kCaveTile, c.tilesZ = (c.sz + kCaveTile - 1) / kCaveTile;
    c.tiles.clear(), c.tiles.resize(size_t(c.tilesX) * size_t(c.tilesZ));   // (resize: a tile holds a future, never copied)
    size_t tris = 0;
    int shown = 0;
    for (int ti = 0; ti < int(c.tiles.size()) && ti < kCaveSlots; ++ti) {
        caveTileBuild(c, ti);
        if (c.tiles[size_t(ti)].model >= 0) tris += world_.flyerTris(c.tiles[size_t(ti)].model), ++shown;
    }
    caves_.push_back(std::move(c));
    caveOriginX_ = caveOriginZ_ = 1e30;   // (published on the next tick)
    const CaveLive &k = caves_.back();
    std::printf("  caves    the model's mesh: %zu triangles in %d tiles of %d x %d columns; %zu swaying plants (%ld glow "
                "berries, %ld blossoms)\n", tris, shown, kCaveTile, kCaveTile, k.plants.size(), out.berries, out.blossoms);
    if (useScan)
        std::printf("  caves    the scan %s (%d x %d x %d cells of %.0f cm, laid %.1fx) in the karst\n", site.scan.c_str(), scan.nx,
                    scan.ny, scan.nz, double(scan.cell) * 100.0, double(site.scale));
    std::printf("  caves    the first cave at world %.0f %.0f: %d x %d x %d voxels, %ld carved, %zu columns under it "
                "(%zu dug open), %zu glow-mushroom lights, %ld glow worms, %ld ferns, %ld vines (%.0f ms to grow, %.0f ms in "
                "all) -- /tp cave, /tp cave in\n",
                kCave1X, kCave1Z, k.sx, k.sy, k.sz, out.carved, out.owned.size(), out.dug.size(), k.lights.size(),
                out.glowWorms, out.ferns, out.vines, genMs,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    loadCaveLife();
}

// IN A CAVE: the player's feet over a column the cave owns and half a metre or more under that column's own ground top
// (the hillside over it) -- the mouth's dug floor and every passage are; walking the hillside above is not
bool ForestApp::caveInsideNow() const {
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (const CaveLive &c : caves_) {
        const int x = int(std::floor((double(player_.pos.x) + ox) / double(VOXEL_M))) - int(c.ci0);
        const int z = int(std::floor((double(player_.pos.z) + oz) / double(VOXEL_M))) - int(c.cj0);
        if (x < 0 || z < 0 || x >= c.sx || z >= c.sz) continue;
        const int s = c.surf[size_t(x) + size_t(z) * size_t(c.sx)];
        if (s != INT_MIN && player_.pos.y < clip_.datumY + float(s) * VOXEL_M - 0.5f) return true;
    }
    return false;
}

void ForestApp::tickCaves() {
    if (caves_.empty()) return;
    // THE WALK'S CUT ONLY WHILE INSIDE (the 2x cave, 2026-10-26): out on the hillside over the cave the ground's own
    // top stands -- for you, the life and anything dropped there (with the cut always on, all of it fell into the hill)
    caveInside_ = caveInsideNow();
    clip_.walkCutOn = caveInside_;
    pumpCaveMeshes();
    tickCaveLife();
    tickCaveFlora();
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // AGAIN WHEN THE ORIGIN MOVES -- AND WHENEVER A SLOT IS NOT SHOWING (the first look, 2026-10-26: the cave was never
    // drawn -- published on the first frame, before the flyer band was in the structure, World::setFlyerInstance let it
    // go, and nothing asked again)
    // (the first cave's tiles: a tile a slot from kCaveSlot0 -- one cave for now)
    bool missing = false;
    const CaveLive &c0 = caves_.front();
    for (size_t ti = 0; ti < c0.tiles.size() && !missing; ++ti)
        if (c0.tiles[ti].model >= 0) missing = !world_.flyerAt(kCaveSlot0 + int(ti), nullptr, nullptr);
    if (ox == caveOriginX_ && oz == caveOriginZ_ && !missing) return;
    caveOriginX_ = ox, caveOriginZ_ = oz;
    for (int ti = 0; ti < int(c0.tiles.size()) && ti < kCaveSlots; ++ti) caveTilePublish(c0, ti);
}

void ForestApp::caveTilePublish(const CaveLive &c, int ti) {
    const CaveLive::Tile &t = c.tiles[size_t(ti)];
    if (t.model < 0) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 mid(float((double(c.ci0 + t.x0) + 0.5 * t.w) * double(VOXEL_M) - ox),
                   clip_.datumY + (float(c.baseVox + t.y0) + 0.5f * float(t.h)) * VOXEL_M,
                   float((double(c.cj0 + t.z0) + 0.5 * t.d) * double(VOXEL_M) - oz));
    static const bool kHide = std::getenv("V2_CAVE_HIDE") != nullptr;   // (a measuring switch: the model's cost)
    world_.publishProp(kCaveSlot0 + ti, !kHide, t.model, t.msx, t.msy, t.msz, mid, Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1),
                       /*flush=*/false);
}

void ForestApp::caveTileBuild(CaveLive &c, int ti) {
    static const bool kTime = std::getenv("V2_CAVE_TILE_TIME") != nullptr;   // (a measuring switch: a re-mesh's steps)
    const auto tt0 = std::chrono::steady_clock::now();
    CaveLive::Tile &t = c.tiles[size_t(ti)];
    const int x0 = (ti % c.tilesX) * kCaveTile, z0 = (ti / c.tilesX) * kCaveTile;
    const int w = std::min(kCaveTile, c.sx - x0), d = std::min(kCaveTile, c.sz - z0);
    auto at = [&](int x, int y, int z) { return c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)]; };
    int y0 = c.sy, y1 = -1;
    for (int y = 0; y < c.sy; ++y)
        for (int z = z0; z < z0 + d; ++z)
            for (int x = x0; x < x0 + w; ++x)
                if (at(x, y, z)) y0 = std::min(y0, y), y1 = std::max(y1, y);
    const int old = t.model;
    t = CaveLive::Tile{};
    t.x0 = x0, t.z0 = z0, t.w = w, t.d = d;
    if (y1 >= y0) {
        VoxModel m;
        m.sx = w, m.sy = d, m.sz = y1 - y0 + 1;   // (MagicaVoxel's: x, depth, up)
        m.pal = c.pal;
        m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
        for (int y = y0; y <= y1; ++y)
            for (int z = 0; z < d; ++z)
                for (int x = 0; x < w; ++x) m.m[size_t(x) + size_t(z) * size_t(w) + size_t(y - y0) * size_t(w) * size_t(d)] = at(x0 + x, y, z0 + z);
        // THE GLOW: the cave's emitter colours (the caps', the berries') to their materials while it loads
        const size_t forcedWas = world_.forcedColour_.size();
        world_.forceModelColour(cave::kGlowWormRgb[0], cave::kGlowWormRgb[1], cave::kGlowWormRgb[2], world_.behaviourMtl(4));
        world_.forceModelColour(cave::kGlowCapRgb[0], cave::kGlowCapRgb[1], cave::kGlowCapRgb[2], world_.behaviourMtl(0));
        world_.forceModelColour(cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], world_.behaviourMtl(0));
        const auto tt1 = std::chrono::steady_clock::now();
        t.model = world_.addFlyerModel(m, "cave tile", &t.msx, &t.msy, &t.msz, /*keepVoxels=*/false, /*matchTol=*/0);
        if (kTime)
            std::printf("v2: cave tile %d: %d x %d x %d -- %.1f ms to cut, %.1f ms to load (%zu tris)\n", ti, m.sx, m.sz, m.sy,
                        std::chrono::duration<double, std::milli>(tt1 - tt0).count(),
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tt1).count(), world_.flyerTris(t.model));
        world_.forcedColour_.resize(forcedWas);
        t.y0 = y0, t.h = y1 - y0 + 1;
        if (const std::vector<uint8_t> *ids = world_.flyerEntryIds(t.model)) t.ids = *ids;
    }
    if (old >= 0) world_.releaseFlyerModel(old);   // (frames from now: the new one is published before then)
}

void ForestApp::caveSolids(std::vector<Solid> *out, float reachM) {
    if (caves_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (const CaveLive &c : caves_) {
        const float tx = float(double(c.ci0) * double(VOXEL_M) - ox), tz = float(double(c.cj0) * double(VOXEL_M) - oz);
        const float hx = 0.5f * float(c.sx) * VOXEL_M, hz = 0.5f * float(c.sz) * VOXEL_M;
        const float dx = std::max(0.0f, std::fabs(player_.pos.x - (tx + hx)) - hx);
        const float dz = std::max(0.0f, std::fabs(player_.pos.z - (tz + hz)) - hz);
        if (dx * dx + dz * dz > reachM * reachM) continue;
        // A BUILDING'S RULE (Solid::interior, as [B]'s cottage): the floor under the feet, the walls voxel by voxel --
        // the plants walked through (cave::solidForWalk)
        Solid s;
        s.interior = true;
        s.standable = true;
        s.cx = tx + hx, s.cz = tz + hz;
        s.hx = hx, s.hz = hz;
        s.baseY = clip_.datumY + float(c.baseVox) * VOXEL_M;
        s.top = s.baseY + float(c.sy) * VOXEL_M;
        s.col = c.colTop.data();
        s.msx = int16_t(c.sx), s.msz = int16_t(c.sz);
        s.vol = c.walk.data();
        s.vsy = int16_t(c.sy);
        s.yaw = 0;
        s.tx = tx, s.tz = tz;
        out->push_back(s);
        // ITS MUSHROOMS, AS THE FOREST'S (user 2026-10-26: "the mushrooms dont seem to have hitboxes. they should be the
        // same mushrooms in the pine forest"): each a standable, BOUNCY Solid over its own column tops -- what
        // TreeStream::mushroomsNear hands for every fly agaric in the woods (v1.6: "Rocks and mushrooms are floors")
        for (const CaveLive::Shroom &sh : c.shrooms) {
            Solid so;
            so.tx = tx + float(sh.x0) * VOXEL_M, so.tz = tz + float(sh.z0) * VOXEL_M;
            so.hx = 0.5f * float(sh.w) * VOXEL_M, so.hz = 0.5f * float(sh.d) * VOXEL_M;
            so.cx = so.tx + so.hx, so.cz = so.tz + so.hz;
            const float ddx = std::max(0.0f, std::fabs(player_.pos.x - so.cx) - so.hx);
            const float ddz = std::max(0.0f, std::fabs(player_.pos.z - so.cz) - so.hz);
            if (ddx * ddx + ddz * ddz > reachM * reachM) continue;
            so.yaw = 0;
            so.baseY = clip_.datumY + float(c.baseVox + sh.y0) * VOXEL_M;
            so.top = so.baseY + float(sh.h) * VOXEL_M;
            so.col = sh.top.data();
            so.msx = int16_t(sh.w), so.msz = int16_t(sh.d);
            so.standable = true;
            so.bouncy = true;
            so.modelKind = 3;   // (the tools' soft kind, as the forest's)
            out->push_back(so);
        }
    }
}

// THE CAVE'S LIGHT: a bulb over each glow-mushroom cluster within reach, the nearest first -- an emitter only glows
// itself (Trace.cs.slang: emitters count at the eye's own hit), the bulbs are what light the walls round them. After
// the campfires', sharing the list; the bulbs' colour is the ember's, which the caps are.
void ForestApp::publishCaveLights() {
    static const bool kNoLights = std::getenv("V2_CAVE_NO_LIGHTS") != nullptr;   // (a measuring switch: the bulbs' cost)
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // THE MOUTH, THE SKY'S WINDOW (CaveLive::portal): in the frame's local metres, every frame (the frame re-bases).
    // 0.8 of the sky's samples from the cave's air through it; V2_CAVE_NO_PORTAL=1 none (a measuring switch)
    static const bool kNoPortal = std::getenv("V2_CAVE_NO_PORTAL") != nullptr;
    tracer_.cavePortalShare = 0.0f;
    if (!caves_.empty() && caves_.front().portal && !kNoPortal) {
        const CaveLive &c = caves_.front();
        tracer_.cavePortalC = Vec3(float(c.portalX - ox), clip_.datumY + c.portalY, float(c.portalZ - oz));
        tracer_.cavePortalA = c.portalA, tracer_.cavePortalB = c.portalB;
        tracer_.cavePortalShare = 0.8f;
    }
    if (caves_.empty() || kNoLights) return;
    // ALL OF THEM, ALL THE TIME (user 2026-10-26: "make the lights 50% dimmer. also dont make the lights fade in and out.
    // just double the distance again" / "remove that fade in effect and just have the on 24/7"): the cave's lights are its
    // glow-mushroom clusters and berried vines merged a few metres apart (loadCaves -- ~60), every one within kReachM of
    // you lit, nearest first, up to kMost of the 64 slots; at 1.25 a campfire's (half the 2.5 they had)
    constexpr float kReachM = 280.0f, kGain = 1.25f;
    constexpr size_t kMost = size_t(kBulbSlots) - 4;   // (four left for a torch or a fire carried in -- and room for EVERY cave
                                                       //  light: a set that changed as you walked was lights switching
                                                       //  on and off -- "the lighting deeper within the cave changes instantly")
    struct Near {
        float d2;
        Vec3 p;
    };
    std::vector<Near> lit;
    for (const CaveLive &c : caves_)
        for (const auto &l : c.lights) {
            const Vec3 p(float(l[0] - ox), clip_.datumY + float(l[1]) * VOXEL_M, float(l[2] - oz));
            const float dx = p.x - pos_.x, dy = p.y - pos_.y, dz = p.z - pos_.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= kReachM * kReachM) lit.push_back(Near{d2, p});
        }
    // NO AIR GLOW WHILE THEY ARE LIT (user 2026-10-26: "remove this circle above the lanters" -- the bulb's halo,
    // RenderSettings::sparkGlow): none at all while a cave's bulbs are in the list, the [Y] slider's own value back the
    // moment none are
    if (!lit.empty() && caveGlowWas_ < 0.0f) caveGlowWas_ = opt_.r.sparkGlow, opt_.r.sparkGlow = 0.0f;
    else if (lit.empty() && caveGlowWas_ >= 0.0f) opt_.r.sparkGlow = caveGlowWas_, caveGlowWas_ = -1.0f;
    if (lit.empty()) return;
    std::sort(lit.begin(), lit.end(), [](const Near &a, const Near &b) { return a.d2 < b.d2; });
    const size_t want = std::min(lit.size(), kMost);
    if (tracer_.bulbs.size() + want > size_t(kBulbSlots)) tracer_.bulbs.resize(size_t(kBulbSlots) - want);
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    for (size_t i = 0; i < want; ++i) {
        tracer_.bulbs.push_back(lit[i].p);
        tracer_.bulbGain.push_back(kGain);
    }
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all fire, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        // (30 cm, not a spark's 5: the light falls off as 1 / max(d^2, r^2), and a berry a hand from the wall lit a
        //  pin-point of it thousands of times over -- every bounce that met one a bright speck, the cave's grain)
        tracer_.bulbRadius = 0.30f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// -- THE CAVES' LIFE (see app_cave.inl) ---------------------------------------------------------------------------------
namespace {
// NO BATS FOR NOW (user 2026-10-26: "just remove the bats for now"): none placed -- the hanging and flying code is kept
// (batgen.h, caveBatFlight); 24 brings them back
constexpr int kCaveBats = 0, kCaveMice = 10, kCaveDrips = 24;
constexpr float kCaveDripNearM = 22.0f;   // a drop falls from a drip point this near you
constexpr float kCaveMouseWalkMS = 1.6f, kCaveMouseRunMS = 3.6f;   // (a 1.35 m mouse)
constexpr float kCaveMouseFleeM = 3.5f;
constexpr float kCaveBatStartleM = 3.5f;                    // a hanging bat takes off when you come this near
constexpr float kCaveBatMS = 4.2f, kCaveBatHomeMS = 2.2f;   // on the wing; the last few metres to its roost
constexpr float kCaveBatBeatHz = 6.0f;                      // wing beats a second
constexpr float kCaveBatWingM = 0.6f;                       // the air it wants either side of its line (the wings)
uint32_t gCaveRng = 0xB47CA7Eu;
float caveRand() {   // 0..1
    gCaveRng = gCaveRng * 1664525u + 1013904223u;
    return float(gCaveRng >> 8) * (1.0f / 16777216.0f);
}
}   // namespace

int ForestApp::caveFloorVox(const CaveLive &c, double wx, double wz, int nearVox) const {
    const int x = int(std::floor(wx / double(VOXEL_M))) - int(c.ci0), z = int(std::floor(wz / double(VOXEL_M))) - int(c.cj0);
    if (x < 0 || z < 0 || x >= c.sx || z >= c.sz) return INT_MIN;
    auto solid = [&](int y) {
        return y >= 0 && y < c.sy && c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)] != 0;
    };
    for (int y = std::min(c.sy - 3, nearVox + 5); y >= std::max(0, nearVox - 8); --y)
        if (solid(y) && !solid(y + 1) && !solid(y + 2)) return y + 1;
    return INT_MIN;
}

bool ForestApp::caveAirAt(const CaveLive &c, double wx, float y, double wz) const {
    const int x = int(std::floor(wx / double(VOXEL_M))) - int(c.ci0), z = int(std::floor(wz / double(VOXEL_M))) - int(c.cj0);
    const int yy = int(std::floor(y / VOXEL_M)) - c.baseVox;
    if (x < 0 || z < 0 || yy < 0 || x >= c.sx || z >= c.sz || yy >= c.sy) return false;
    const int top = c.colTop[size_t(x) + size_t(z) * size_t(c.sx)];
    if (top == 0 || yy >= top) return false;   // (no cave here, or over its rock: out in the open)
    return c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(yy) * size_t(c.sx) * size_t(c.sz)] == 0;
}

// A BAT ON THE WING: it flies where it would (a new whim every second or so, mostly level), away from you inside 2 m, off
// the floor and the ceiling -- and when its line ahead is not clear for 2.5 m (its wings' width either side), the
// clearest of 48 ways round, leaning to where it would go; it turns into that at a bat's rate and banks with the turn.
// Its time up, it flies home: straight at its roost when the line there is clear, else on as before until it is.
void ForestApp::caveBatFlight(CaveBat &b, float hangY, const Vec3 &you, float dt, double now) {
    const CaveLive &c = caves_[size_t(b.cave)];
    const Vec3 upW(0.0f, 1.0f, 0.0f);
    auto air = [&](const Vec3 &off) { return caveAirAt(c, b.fx + double(off.x), b.fy + off.y, b.fz + double(off.z)); };
    // how far along d it is clear, to maxM (every 25 cm: its middle, and a wing's width either side and over and under)
    auto clearM = [&](const Vec3 &d, float maxM) {
        Vec3 side = cross(d, upW);
        side = length(side) > 0.2f ? normalize(side) * kCaveBatWingM : Vec3(kCaveBatWingM, 0.0f, 0.0f);
        const Vec3 vert(0.0f, 0.35f, 0.0f);
        for (float s = 0.25f; s <= maxM; s += 0.25f) {
            const Vec3 q = d * s;
            if (!air(q) || !air(q + side) || !air(q - side) || !air(q + vert) || !air(q - vert)) return s - 0.25f;
        }
        return maxM;
    };
    if (b.state == 1 && now >= b.flightUntil) b.state = 2, b.homeSince = now;
    const Vec3 toHome(float(b.wx - b.fx), hangY - b.fy, float(b.wz - b.fz));
    const float home = length(toHome);
    if (b.state == 2 && (home < 0.35f || now - b.homeSince > 45000.0)) {   // HOME (or, lost 45 s, simply there)
        b.state = 0, b.shown = -1;
        b.nextFlight = now + 15000.0 + 45000.0 * caveRand();
        return;
    }
    Vec3 desired;
    if (b.state == 2 && clearM(toHome / std::max(home, 1e-3f), home) >= home - 0.3f) {
        desired = toHome / std::max(home, 1e-3f);
    } else {
        if (now >= b.wantUntil) {
            const float a = std::atan2(b.dir.z, b.dir.x) + (caveRand() - 0.5f) * 2.4f;
            b.want = normalize(Vec3(std::cos(a), (caveRand() - 0.5f) * 0.5f, std::sin(a)));
            b.wantUntil = now + 700.0 + 900.0 * caveRand();
        }
        desired = b.want;
        if (!air(Vec3(0.0f, -0.9f, 0.0f))) desired.y += 0.6f;   // (off the floor)
        if (!air(Vec3(0.0f, 0.6f, 0.0f))) desired.y -= 0.6f;    // (and the ceiling)
    }
    {   // round you
        const Vec3 fromYou(float(b.fx - double(you.x)), b.fy - (you.y + 1.0f), float(b.fz - double(you.z)));
        const float d = length(fromYou);
        if (d < 2.0f) desired += fromYou / std::max(d, 1e-3f) * (2.0f * (2.0f - d));
    }
    desired = normalize(desired);
    const float look = b.state == 2 ? std::min(2.5f, home) : 2.5f;
    if (clearM(desired, look) < look) {   // blocked: the clearest way round
        Vec3 best = -b.dir;
        float bestScore = -1e30f;
        for (int e = -1; e <= 1; ++e)
            for (int k = 0; k < 16; ++k) {
                const float a = float(k) * (6.2831853f / 16.0f), el = 0.35f * float(e);
                const Vec3 cand = normalize(Vec3(std::cos(a), el, std::sin(a)));
                const float score = clearM(cand, 4.0f) + 1.2f * dot(cand, desired) + 0.6f * dot(cand, b.dir);
                if (score > bestScore) bestScore = score, best = cand;
            }
        desired = best;
        if (b.state == 1) b.want = best, b.wantUntil = now + 500.0;
    }
    b.dir = normalize(b.dir + (desired - b.dir) * std::min(1.0f, dt * 5.0f));
    const float speed = b.state == 2 && home < 3.0f ? kCaveBatHomeMS : kCaveBatMS;
    const Vec3 step = b.dir * (speed * dt);
    if (air(step) || !air(Vec3(0.0f))) {
        b.fx += double(step.x), b.fy += step.y, b.fz += double(step.z);
    } else {
        b.dir = -b.dir;   // (a wall it did not see: back the way it came)
    }
    // the beat (faster climbing), and the bank: into the turn, eased
    b.flap += dt * kCaveBatBeatHz * 4.0f * (b.dir.y > 0.2f ? 1.3f : 1.0f);
    if (b.flap > 4096.0f) b.flap -= 4096.0f;
    const float yaw = std::atan2(b.dir.z, b.dir.x);
    float dyaw = yaw - b.prevYaw;
    while (dyaw > 3.14159265f) dyaw -= 6.2831853f;
    while (dyaw < -3.14159265f) dyaw += 6.2831853f;
    b.prevYaw = yaw;
    const float bank = dt > 0.0f ? std::clamp(dyaw / dt * 0.25f, -0.7f, 0.7f) : 0.0f;
    b.roll += (bank - b.roll) * std::min(1.0f, dt * 6.0f);
}

void ForestApp::loadCaveLife() {
    caveBats_.clear(), caveMice_.clear(), caveMouseFrames_.clear(), caveDrips_.clear();
    if (caves_.empty() || std::getenv("V2_NO_CAVE_LIFE")) return;
    // THE MODELS: the bat's two frames, the mouse's walk (mammalgen's, as the woods' mice)
    for (int f = 0; f < 2; ++f) {
        int sx = 0, sy = 0, sz = 0;
        caveBatModel_[f] = world_.addFlyerModel(batgen::batHang(f), "cave bat " + std::to_string(f), &sx, &sy, &sz, true);
        caveBatDims_[0] = sx, caveBatDims_[1] = sy, caveBatDims_[2] = sz;
    }
    for (int f = 0; f < 3; ++f) {
        int sx = 0, sy = 0, sz = 0;
        caveBatFly_[f] = world_.addFlyerModel(batgen::batFly(f), "cave bat flying " + std::to_string(f), &sx, &sy, &sz, true);
        caveBatFlyDims_[0] = sx, caveBatFlyDims_[1] = sy, caveBatFlyDims_[2] = sz;
    }
    // THE WATER'S: a drop (two voxels, a little long) and its splat on the floor (a small cross)
    {
        auto water = [](int sx, int sz) {
            VoxModel w;
            w.sx = sx, w.sy = sx, w.sz = sz;
            w.m.assign(size_t(sx) * size_t(sx) * size_t(sz), 0);
            w.pal[0] = {150, 196, 214, 255};
            w.pal[1] = {196, 226, 236, 255};
            return w;
        };
        VoxModel drop = water(1, 2);
        drop.m[0] = 1, drop.m[1] = 2;   // (its lower voxel the darker, its top the glint)
        VoxModel splat = water(3, 1);
        for (int i : {1, 3, 4, 5, 7}) splat.m[size_t(i)] = i == 4 ? 2 : 1;
        int sx = 0, sy = 0, sz = 0;
        caveDropModel_ = world_.addFlyerModel(drop, "cave drip", &sx, &sy, &sz, true);
        caveDropDims_[0] = sx, caveDropDims_[1] = sy, caveDropDims_[2] = sz;
        caveSplatModel_ = world_.addFlyerModel(splat, "cave drip splat", &sx, &sy, &sz, true);
        caveSplatDims_[0] = sx, caveSplatDims_[1] = sy, caveSplatDims_[2] = sz;
        if (caveDropModel_ >= 0 && caveSplatModel_ >= 0) caveDrips_.assign(size_t(kCaveDrips), CaveDrip{});
        for (CaveDrip &d : caveDrips_) d.startMs = simMs_ + 300.0 + 5000.0 * caveRand();   // (staggered)
    }
    const mammalgen::ClipSpec cs = mammalgen::clipSpec(mammalgen::kMouse, kClipWalk);
    caveMouseFps_ = cs.fps > 0.0f ? cs.fps : 10.0f;
    for (int f = 0; f < cs.frames; ++f) {
        int sx = 0, sy = 0, sz = 0;
        const int md = world_.addFlyerModel(mammalgen::frame(mammalgen::kMouse, kClipWalk, f),
                                            "cave mouse " + std::to_string(f), &sx, &sy, &sz, true);
        if (md < 0) break;
        caveMouseFrames_.push_back(md);
        caveMouseDims_[0] = sx, caveMouseDims_[1] = sy, caveMouseDims_[2] = sz;
    }
    int ci = 0;
    for (const CaveLive &c : caves_) {
        // THE BATS: a few clusters, each round a roost (never two clusters within 6 m), two to four in a cluster on the
        // roosts within 2.5 m of it, never two bats within 0.9 m
        std::vector<std::array<int, 3>> rs = c.roosts;
        for (size_t i = rs.size(); i > 1; --i) std::swap(rs[i - 1], rs[size_t(caveRand() * float(i)) % i]);
        std::vector<std::array<int, 3>> anchors, used;
        auto d2 = [](const std::array<int, 3> &a, const std::array<int, 3> &b) {
            return float((a[0] - b[0]) * (a[0] - b[0]) + (a[2] - b[2]) * (a[2] - b[2])) * VOXEL_M * VOXEL_M;
        };
        for (const auto &r : rs) {
            if (int(caveBats_.size()) >= kCaveBats) break;
            bool spaced = true;
            for (const auto &a : anchors) spaced = spaced && d2(a, r) > 36.0f;
            if (!spaced) continue;
            anchors.push_back(r);
            int n = 0;
            const int want = 2 + int(caveRand() * 3.0f);
            for (const auto &q : rs) {
                if (n >= want || int(caveBats_.size()) >= kCaveBats) break;
                if (d2(q, r) > 6.25f) continue;
                bool apart = true;
                for (const auto &u : used) apart = apart && d2(u, q) > 0.81f;
                if (!apart) continue;
                used.push_back(q);
                CaveBat b;
                b.cave = ci;
                b.wx = (double(c.ci0 + q[0]) + 0.5) * double(VOXEL_M), b.wz = (double(c.cj0 + q[2]) + 0.5) * double(VOXEL_M);
                b.at = Vec3(0.0f, float(c.baseVox + q[1]) * VOXEL_M, 0.0f);   // (the roost voxel's underside, over the datum)
                b.yaw = caveRand() * 6.2831853f;
                b.nextShiver = simMs_ + 2000.0 + 13000.0 * caveRand();
                b.nextFlight = simMs_ + 3000.0 + 50000.0 * caveRand();
                caveBats_.push_back(b);
                ++n;
            }
        }
        // THE MICE, each on a run of its own
        for (int k = 0; k < kCaveMice && !c.runs.empty() && !caveMouseFrames_.empty(); ++k) {
            const auto &r = c.runs[size_t(caveRand() * float(c.runs.size())) % c.runs.size()];
            CaveMouse m;
            m.cave = ci;
            m.wx = (double(c.ci0 + r[0]) + 0.5) * double(VOXEL_M), m.wz = (double(c.cj0 + r[2]) + 0.5) * double(VOXEL_M);
            m.yVox = r[1];
            m.yaw = caveRand() * 6.2831853f;
            m.pause = caveRand() * 3.0f;
            caveMice_.push_back(m);
        }
        ++ci;
    }
    if (int(caveBats_.size() + caveMice_.size()) > kCaveLifeSlots)
        caveMice_.resize(size_t(std::max(0, kCaveLifeSlots - int(caveBats_.size()))));
    caveLifeMs_ = -1.0;
    std::printf("  caves    their life: %zu bats hanging from %zu roosts, %zu mice on %zu runs; %zu drops at once from %zu drip "
                "points\n", caveBats_.size(), caves_.front().roosts.size(), caveMice_.size(), caves_.front().runs.size(),
                caveDrips_.size(), caves_.front().drips.size());
}

void ForestApp::tickCaveLife() {
    if (caveBats_.empty() && caveMice_.empty() && caveDrips_.empty()) return;
    const double now = simMs_;
    const float dt = caveLifeMs_ < 0.0 ? 0.0f : float(std::clamp((now - caveLifeMs_) * 0.001, 0.0, 0.1));
    caveLifeMs_ = now;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 up(0.0f, 1.0f, 0.0f);
    // a grown animal's nose is its model's z 0 (World::eyesOfModel): +z points behind it, the way it goes reversed
    auto axes = [&](float yaw, Vec3 *right, Vec3 *into) {
        *into = Vec3(-std::cos(yaw), 0.0f, -std::sin(yaw));
        *right = Vec3(into->z, 0.0f, -into->x);
    };
    static double lifeOX = 1e30, lifeOZ = 1e30;
    const bool moved = ox != lifeOX || oz != lifeOZ;
    lifeOX = ox, lifeOZ = oz;
    // THE BATS: still, but now and then one eases its wings (frame 1, half a second or so) -- and now and then, or when you
    // come within kCaveBatStartleM, one drops from its roost and flies (caveBatFlight)
    const Vec3 you(float(double(player_.pos.x) + ox), player_.pos.y - clip_.datumY, float(double(player_.pos.z) + oz));
    static const bool batLog = std::getenv("V2_CAVE_BAT_LOG") != nullptr;   // every 2 s: how many fly, the first where
    static double batLogAt = 0.0;
    if (batLog && now >= batLogAt) {
        batLogAt = now + 2000.0;
        int flying = 0, first = -1;
        for (size_t i = 0; i < caveBats_.size(); ++i)
            if (caveBats_[i].state != 0) flying += 1, first = first < 0 ? int(i) : first;
        if (first >= 0) {
            const CaveBat &b = caveBats_[size_t(first)];
            std::printf("  caves    bats: %d of %zu on the wing; #%d %s at %.1f %.1f %.1f, %.1f m from you, %.1f m from home\n", flying,
                        caveBats_.size(), first, b.state == 2 ? "home-bound" : "flying", b.fx, double(b.fy), b.fz,
                        std::sqrt(std::pow(b.fx - double(you.x), 2) + std::pow(double(b.fy - you.y), 2) + std::pow(b.fz - double(you.z), 2)),
                        std::sqrt(std::pow(b.fx - b.wx, 2) + std::pow(b.fz - b.wz, 2)));
        } else {
            std::printf("  caves    bats: none on the wing\n");
        }
    }
    for (size_t i = 0; i < caveBats_.size(); ++i) {
        CaveBat &b = caveBats_[i];
        const float hangY = b.at.y - 0.5f * float(caveBatDims_[1]) * VOXEL_M;   // (its middle, hanging: over the datum)
        if (b.state == 0 && caveBatFly_[0] >= 0 && caveBatFly_[2] >= 0) {
            const float hx = float(b.wx - double(you.x)), hy = hangY - you.y, hz = float(b.wz - double(you.z));
            if (hx * hx + hy * hy + hz * hz < kCaveBatStartleM * kCaveBatStartleM)
                b.nextFlight = std::min(b.nextFlight, now + 600.0 * caveRand());
            if (now >= b.nextFlight) {   // OFF: down out of the roost, and away
                const float a = caveRand() * 6.2831853f;
                b.state = 1, b.fx = b.wx, b.fz = b.wz, b.fy = hangY;
                b.dir = normalize(Vec3(0.6f * std::cos(a), -0.8f, 0.6f * std::sin(a)));
                b.want = Vec3(std::cos(a), 0.0f, std::sin(a)), b.wantUntil = now + 800.0;
                b.flightUntil = now + 8000.0 + 17000.0 * caveRand();
                b.prevYaw = std::atan2(b.dir.z, b.dir.x), b.roll = 0.0f, b.flap = 0.0f;
            }
        }
        if (b.state != 0) {
            caveBatFlight(b, hangY, you, dt, now);
            if (b.state != 0) {
                static const int kBeat[4] = {0, 1, 2, 1};
                const int f = kBeat[int(b.flap) & 3];
                // its axes: the nose (the model's z 0) the way it flies, banked into the turn
                const Vec3 into = -b.dir;
                Vec3 right = cross(up, into);
                right = length(right) > 0.2f ? normalize(right) : Vec3(1.0f, 0.0f, 0.0f);
                Vec3 up2 = cross(into, right);
                const float cr = std::cos(b.roll), sr = std::sin(b.roll);
                const Vec3 r2 = right * cr - up2 * sr;
                up2 = up2 * cr + right * sr;
                const Vec3 mid(float(b.fx - ox), clip_.datumY + b.fy, float(b.fz - oz));
                world_.publishProp(kCaveLifeSlot0 + int(i), true, caveBatFly_[f], caveBatFlyDims_[0], caveBatFlyDims_[1],
                                   caveBatFlyDims_[2], mid, r2, up2, into, /*flush=*/false);
                b.shown = -1;   // (hanging again: published again)
                continue;
            }
        }
        if (now >= b.nextShiver) b.shiverUntil = now + 450.0 + 400.0 * caveRand(), b.nextShiver = now + 4000.0 + 16000.0 * caveRand();
        const int f = now < b.shiverUntil ? 1 : 0;
        const int slot = kCaveLifeSlot0 + int(i);
        if (f == b.shown && !moved && world_.flyerAt(slot, nullptr, nullptr)) continue;
        b.shown = f;
        Vec3 right, into;
        axes(b.yaw, &right, &into);
        const Vec3 mid(float(b.wx - ox), clip_.datumY + b.at.y - 0.5f * float(caveBatDims_[1]) * VOXEL_M, float(b.wz - oz));
        world_.publishProp(slot, true, caveBatModel_[f], caveBatDims_[0], caveBatDims_[1], caveBatDims_[2], mid, right, up, into, /*flush=*/false);
    }
    const double px = double(player_.pos.x) + ox, pz = double(player_.pos.z) + oz;
    // THE DRIPS: each drop, once its wait is over, from a drip point near you (kCaveDripNearM) -- straight down under the
    // one gravity to the floor under it, a splat there for 0.25 s, then 1.5-6 s before it falls again
    const int dripSlot0 = kCaveLifeSlot0 + int(caveBats_.size() + caveMice_.size());
    for (size_t i = 0; i < caveDrips_.size() && dripSlot0 + int(i) < kCaveLifeSlot0 + kCaveLifeSlots; ++i) {
        CaveDrip &d = caveDrips_[i];
        const int slot = dripSlot0 + int(i);
        auto hide = [&]() {
            if (d.shown != -1)
                world_.publishProp(slot, false, caveDropModel_, caveDropDims_[0], caveDropDims_[1], caveDropDims_[2],
                                   Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0), up, Vec3(0, 0, 1), /*flush=*/false);
            d.shown = -1;
        };
        if (d.cave < 0) {   // waiting for a place: one near you, if you are near a cave
            hide();
            if (now < d.startMs) continue;
            d.startMs = now + 500.0;   // (none near: ask again in a moment)
            for (size_t ci = 0; ci < caves_.size() && d.cave < 0; ++ci) {
                const CaveLive &c = caves_[ci];
                if (c.drips.empty()) continue;
                for (int t = 0; t < 12; ++t) {
                    const auto &q = c.drips[size_t(caveRand() * float(c.drips.size())) % c.drips.size()];
                    const double wx = (double(c.ci0 + q[0]) + 0.5) * double(VOXEL_M), wz = (double(c.cj0 + q[2]) + 0.5) * double(VOXEL_M);
                    if (std::hypot(wx - px, wz - pz) > double(kCaveDripNearM)) continue;
                    // the floor under it: the walk's first solid voxel down from the drip point
                    const int x = q[0], z = q[2];
                    int y = q[1] - 1;
                    while (y > 0 && !c.walk[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)]) --y;
                    if (y <= 0) continue;
                    d.cave = int(ci), d.wx = wx, d.wz = wz;
                    d.topY = float(c.baseVox + q[1]) * VOXEL_M + VOXEL_M;   // (the ceiling's underside: it forms there)
                    d.floorY = float(c.baseVox + y + 1) * VOXEL_M;
                    d.startMs = now;
                    break;
                }
            }
            continue;
        }
        const float t = float((now - d.startMs) * 0.001);
        const float fallS = std::sqrt(2.0f * std::max(0.05f, d.topY - d.floorY) / kGravity);
        if (t < 0.0f) {
            hide();
            continue;
        }
        if (t < fallS) {   // FALLING
            const float y = d.topY - 0.5f * kGravity * t * t;
            const Vec3 mid(float(d.wx - ox), clip_.datumY + y - 0.5f * float(caveDropDims_[1]) * VOXEL_M, float(d.wz - oz));
            world_.publishProp(slot, true, caveDropModel_, caveDropDims_[0], caveDropDims_[1], caveDropDims_[2], mid,
                               Vec3(1, 0, 0), up, Vec3(0, 0, 1), /*flush=*/false);
            d.shown = 0;
        } else if (t < fallS + 0.25f) {   // THE SPLAT
            if (d.shown != 1) {
                const Vec3 mid(float(d.wx - ox), clip_.datumY + d.floorY + 0.5f * VOXEL_M, float(d.wz - oz));
                world_.publishProp(slot, true, caveSplatModel_, caveSplatDims_[0], caveSplatDims_[1], caveSplatDims_[2], mid,
                                   Vec3(1, 0, 0), up, Vec3(0, 0, 1), /*flush=*/false);
                d.shown = 1;
            }
        } else {   // gone: the next drop, from a place near you then
            hide();
            d.cave = -1;
            d.startMs = now + 1500.0 + 4500.0 * caveRand();
        }
    }
    // THE MICE: from run to run, a pause at each; away from you at a run when you come within kCaveMouseFleeM
    for (size_t i = 0; i < caveMice_.size(); ++i) {
        CaveMouse &m = caveMice_[i];
        const CaveLive &c = caves_[size_t(m.cave)];
        const double fx = m.wx - px, fz = m.wz - pz;
        const double fd = std::sqrt(fx * fx + fz * fz);
        if (fd < kCaveMouseFleeM && !m.fleeing && caveInside_) {
            m.tx = m.wx + fx / std::max(fd, 0.1) * 6.0, m.tz = m.wz + fz / std::max(fd, 0.1) * 6.0;
            m.going = m.fleeing = true, m.pause = 0.0f;
        }
        bool walking = false;
        if (m.pause > 0.0f) {
            m.pause -= dt;
        } else {
            if (!m.going) {   // the next run: one 1-9 m off, a few tries
                for (int t = 0; t < 8 && !m.going; ++t) {
                    const auto &r = c.runs[size_t(caveRand() * float(c.runs.size())) % c.runs.size()];
                    const double rx = (double(c.ci0 + r[0]) + 0.5) * double(VOXEL_M), rz = (double(c.cj0 + r[2]) + 0.5) * double(VOXEL_M);
                    const double d = std::hypot(rx - m.wx, rz - m.wz);
                    if (d > 1.0 && d < 9.0) m.tx = rx, m.tz = rz, m.going = true;
                }
                if (!m.going) m.pause = 0.5f + caveRand();
            }
            if (m.going) {
                const double dx = m.tx - m.wx, dz = m.tz - m.wz, d = std::hypot(dx, dz);
                const float speed = m.fleeing ? kCaveMouseRunMS : kCaveMouseWalkMS;
                if (d < 0.25) {
                    m.going = m.fleeing = false, m.pause = 1.0f + 4.0f * caveRand();
                } else {
                    const double step = std::min(d, double(speed * dt));
                    const double nx = m.wx + dx / d * step, nz = m.wz + dz / d * step;
                    const int fl = caveFloorVox(c, nx, nz, m.yVox);
                    if (fl == INT_MIN || std::abs(fl - m.yVox) > 4) {   // a wall or a drop: a moment's pause, then elsewhere
                        m.going = m.fleeing = false, m.pause = 0.3f + 0.8f * caveRand();
                    } else {
                        m.wx = nx, m.wz = nz, m.yVox = fl;
                        // (turned toward the way it goes, quickly but not at once)
                        const float want = std::atan2(float(dz), float(dx));
                        float dy = want - m.yaw;
                        while (dy > 3.14159265f) dy -= 6.2831853f;
                        while (dy < -3.14159265f) dy += 6.2831853f;
                        m.yaw += dy * std::min(1.0f, dt * 10.0f);
                        m.phase += dt * caveMouseFps_ * (m.fleeing ? 2.0f : 1.0f);
                        walking = true;
                    }
                }
            }
        }
        const int nf = int(caveMouseFrames_.size());
        const int f = walking ? int(m.phase) % nf : 0;
        Vec3 right, into;
        axes(m.yaw, &right, &into);
        const Vec3 mid(float(m.wx - ox), clip_.datumY + float(c.baseVox + m.yVox) * VOXEL_M + 0.5f * float(caveMouseDims_[1]) * VOXEL_M,
                       float(m.wz - oz));
        world_.publishProp(kCaveLifeSlot0 + int(caveBats_.size() + i), true, caveMouseFrames_[size_t(f)], caveMouseDims_[0],
                           caveMouseDims_[1], caveMouseDims_[2], mid, right, up, into, /*flush=*/false);
    }
}

// (EVERY publishProp HERE IS flush=false: the frame sends the whole flyer band once, before the refit -- with the
//  default a call sent all ~4,600 instances twice, and 884 plants doing it a frame was 25 ms of CPU, the perf pass
//  2026-10-26)
// THE CAVES' PLANTS SWAY (user 2026-10-26: "give the vines and the foilage in the caves motion sway like the leaves of the
// trees and everything else. the mushrooms in the caves should have foilage sway too"): each its own piece (loadCaves),
// turned a little about the point it hangs or stands from -- two slow sines a way, its own phase, as a draught through
// the cave would move it (SMOOTH: a rotation of the whole piece, never a step). Only those within kCaveFloraNearM are
// moved each frame; the rest keep the pose they were last put in (all of them again when the origin moves).
void ForestApp::tickCaveFlora() {
    constexpr float kCaveFloraNearM = 45.0f;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const bool all = ox != caveFloraOX_ || oz != caveFloraOZ_;
    caveFloraOX_ = ox, caveFloraOZ_ = oz;
    const double px = double(player_.pos.x) + ox, pz = double(player_.pos.z) + oz;
    const float t = float(simMs_ * 0.001);
    int slot = kCaveFloraSlot0;
    for (const CaveLive &c : caves_)
        for (const CaveLive::Plant &pl : c.plants) {
            const int s = slot++;
            if (s >= kCaveFloraSlot0 + kCaveFloraSlots) return;
            const double dx = pl.cx - px, dz = pl.cz - pz;
            const bool nearYou = dx * dx + dz * dz < double(kCaveFloraNearM * kCaveFloraNearM);
            if (!nearYou && !all && world_.flyerAt(s, nullptr, nullptr)) continue;
            // the two small angles: about x (a lean along z) and about z (a lean along x)
            const float ph = pl.phase;
            static const bool kStill = std::getenv("V2_CAVE_NO_SWAY") != nullptr;   // (a measuring switch: the sway's part in what the eye sees)
            if (kStill && !all && world_.flyerAt(s, nullptr, nullptr)) continue;
            const float ax = nearYou && !kStill ? pl.swingRad * (0.62f * std::sin(t * 0.83f + ph) + 0.38f * std::sin(t * 1.71f + 2.3f * ph)) : 0.0f;
            const float az = nearYou && !kStill ? pl.swingRad * (0.62f * std::sin(t * 0.71f + 1.7f * ph) + 0.38f * std::sin(t * 1.53f + 0.6f * ph)) : 0.0f;
            const float cxr = std::cos(ax), sxr = std::sin(ax), czr = std::cos(az), szr = std::sin(az);
            // R = Rz(az) * Rx(ax): its columns are where the piece's own x, up and z go
            const Vec3 right(czr, szr, 0.0f);
            const Vec3 up(-szr * cxr, czr * cxr, sxr);
            const Vec3 into(szr * sxr, -czr * sxr, cxr);
            // the middle swung about the pivot
            const Vec3 rel(float(pl.cx - pl.px), pl.cy - pl.py, float(pl.cz - pl.pz));
            const Vec3 rot = right * rel.x + up * rel.y + into * rel.z;
            const Vec3 mid(float(pl.px - ox) + rot.x, clip_.datumY + pl.py + rot.y, float(pl.pz - oz) + rot.z);
            world_.publishProp(s, true, pl.model, pl.sx, pl.sy, pl.sz, mid, right, up, into, /*flush=*/false);
        }
}

// -- THE TOOLS IN THE CAVE (see app_cave.inl) ----------------------------------------------------------------------------
namespace {
// a cave voxel's stuff, for the chunk and the blow's sound: the granite and its quartz, the drips -- stone; the moss; the
// soil, the gravel, the roots -- earth; the hillside's own colours by their bucket (cave::kSurface0: rock, soil, grass)
uint8_t caveMatOf(uint8_t v) {
    if (v >= cave::kSurface0) {
        const int b = (int(v) - cave::kSurface0) / 8;
        return b == 0 ? mat::STONE_0 : b == 2 ? mat::GRASS_0 : mat::DIRT;
    }
    switch (v) {
    case cave::kGraniteA: case cave::kGraniteB: case cave::kGraniteC: case cave::kGraniteWet: case cave::kQuartz: case cave::kDrip:
        return mat::STONE_0;
    case cave::kMossDark: case cave::kMoss: case cave::kMossBright: return mat::MOSS;
    default: return mat::DIRT;
    }
}
}   // namespace

void ForestApp::caveSwing(Swing *s) {
    caveHit_ = CaveHit{};
    if (caves_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 eye = pos_, dir = forward();
    const float best = s->hit ? s->dist : swingReachM(dir);
    for (size_t ci = 0; ci < caves_.size(); ++ci) {
        const CaveLive &c = caves_[ci];
        // the eye in the model's voxels
        const double ex = (double(eye.x) + ox) / double(VOXEL_M) - double(c.ci0);
        const double ey = double(eye.y - clip_.datumY) / double(VOXEL_M) - double(c.baseVox);
        const double ez = (double(eye.z) + oz) / double(VOXEL_M) - double(c.cj0);
        const double reachV = double(best) / double(VOXEL_M);
        if (ex < -reachV || ez < -reachV || ex > c.sx + reachV || ez > c.sz + reachV || ey < -reachV || ey > c.sy + reachV) continue;
        int vx = int(std::floor(ex)), vy = int(std::floor(ey)), vz = int(std::floor(ez));
        const int sx = dir.x > 0.0f ? 1 : -1, sy = dir.y > 0.0f ? 1 : -1, sz = dir.z > 0.0f ? 1 : -1;
        const double kInf = 1e30;
        const double ax = std::fabs(dir.x) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.x));
        const double ay = std::fabs(dir.y) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.y));
        const double az = std::fabs(dir.z) < 1e-9f ? kInf : 1.0 / std::fabs(double(dir.z));
        double tx = ax == kInf ? kInf : (dir.x > 0.0f ? double(vx) + 1.0 - ex : ex - double(vx)) * ax;
        double ty = ay == kInf ? kInf : (dir.y > 0.0f ? double(vy) + 1.0 - ey : ey - double(vy)) * ay;
        double tz = az == kInf ? kInf : (dir.z > 0.0f ? double(vz) + 1.0 - ez : ez - double(vz)) * az;
        double t = 0.0;
        for (int guard = 0; guard < 4096 && t <= reachV; ++guard) {
            if (vx >= 0 && vy >= 0 && vz >= 0 && vx < c.sx && vy < c.sy && vz < c.sz) {
                const uint8_t v = c.vox[size_t(vx) + size_t(vz) * size_t(c.sx) + size_t(vy) * size_t(c.sx) * size_t(c.sz)];
                if (v) {
                    const float dist = float(t) * VOXEL_M;
                    if (s->hit && dist >= s->dist) break;
                    *s = Swing{};
                    s->hit = true;
                    s->kind = Swing::Ground;
                    s->dist = dist;
                    s->point = eye + dir * dist;
                    s->material = caveMatOf(v);
                    s->anyTool = true;   // (every tool works the cave: "let me use all the stone tools")
                    s->eye = eye, s->dir = dir, s->reach = swingReachM(dir);
                    caveHit_.on = true, caveHit_.cave = int(ci), caveHit_.x = vx, caveHit_.y = vy, caveHit_.z = vz;
                    caveHit_.point = s->point;
                    return;
                }
            }
            if (tx <= ty && tx <= tz) t = tx, tx += ax, vx += sx;
            else if (ty <= tz) t = ty, ty += ay, vy += sy;
            else t = tz, tz += az, vz += sz;
        }
    }
}

bool ForestApp::caveDig(int r, std::vector<uint8_t> *spoil, int *n, Vec3 *at) {
    if (!caveHit_.on || caveHit_.cave < 0 || caveHit_.cave >= int(caves_.size()) || r < 0) return false;
    CaveLive &c = caves_[size_t(caveHit_.cave)];
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const int cx = caveHit_.x, cy = caveHit_.y, cz = caveHit_.z;
    const int side = 2 * r + 1;
    spoil->assign(size_t(side) * size_t(side) * size_t(side), mat::AIR);
    *n = side;
    *at = Vec3(float((double(c.ci0 + cx) + 0.5) * double(VOXEL_M) - ox), clip_.datumY + (float(c.baseVox + cy) + 0.5f) * VOXEL_M,
               float((double(c.cj0 + cz) + 0.5) * double(VOXEL_M) - oz));
    // WHAT MAY GO: a dug column anywhere; a hollow one only inside its hollow -- the 2 voxels of rock past it stay (past
    // them the ground is drawn, and the ground's tracer skips it for a ray from the cave's air: a hole there was the sky)
    auto diggable = [&](int x, int y, int z) {
        const size_t col = size_t(x) + size_t(z) * size_t(c.sx);
        if (col < c.dugMask.size() && c.dugMask[col]) return true;
        const uint32_t hv = col < c.hollow.size() ? c.hollow[col] : 0u;
        if (!hv) return false;
        const int yAbs = c.baseVox + y;
        return yAbs >= int(hv & 0xFFFFu) && yAbs < int(hv >> 16);
    };
    std::set<int> tiles;
    std::set<std::pair<int, int>> cols;
    int taken = 0;
    for (int dy = -r; dy <= r; ++dy)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy + dz * dz > r * r) continue;
                const int x = cx + dx, y = cy + dy, z = cz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz) continue;
                const size_t i = size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz);
                const uint8_t v = c.vox[i];
                if (!v || !diggable(x, y, z)) continue;
                (*spoil)[size_t(dx + r) + size_t(dz + r) * size_t(side) + size_t(dy + r) * size_t(side) * size_t(side)] = caveMatOf(v);
                c.vox[i] = 0;
                if (i < c.walk.size()) c.walk[i] = 0;
                tiles.insert((x / kCaveTile) + (z / kCaveTile) * c.tilesX);
                cols.insert({x, z});
                ++taken;
            }
    if (!taken) return false;
    // ...THE WALK'S COLUMN TOPS where it took any
    for (const auto &cz2 : cols) {
        int top = 0;
        for (int y = c.sy - 1; y >= 0; --y)
            if (c.walk[size_t(cz2.first) + size_t(cz2.second) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz)]) { top = y + 1; break; }
        c.colTop[size_t(cz2.first) + size_t(cz2.second) * size_t(c.sx)] = int16_t(top);
    }
    // ...AND THE TILES IT TOUCHED, meshed again on a worker and swapped in when done (pumpCaveMeshes) -- the loader's
    // whole path was ~52 ms a tile on the main thread, a hitch a blow (the first cut, 2026-10-26)
    for (int ti : tiles)
        if (ti >= 0 && ti < int(c.tiles.size()) && ti < kCaveSlots) caveTileRemesh(c, ti);
    return true;
}

// A DUG TILE MESHED AGAIN: its same box (the instance's transform stays), its voxels as the model's entries through the
// model's own entry -> id table -- addFlyerModel's own meshAsset, minus the palette work -- on a worker
void ForestApp::caveTileRemesh(CaveLive &c, int ti) {
    CaveLive::Tile &t = c.tiles[size_t(ti)];
    if (t.model < 0 || t.ids.empty()) return;
    if (t.meshF.valid()) {
        t.again = true;   // (one at a time: the next starts when this one lands)
        return;
    }
    t.again = false;
    VoxModel m;
    m.sx = t.w, m.sy = t.d, m.sz = t.h;   // (MagicaVoxel's: x, depth, up -- as caveTileBuild cut it)
    m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
    for (int y = 0; y < t.h; ++y)
        for (int z = 0; z < t.d; ++z)
            for (int x = 0; x < t.w; ++x)
                m.m[size_t(x) + size_t(z) * size_t(t.w) + size_t(y) * size_t(t.w) * size_t(t.d)] =
                    c.vox[size_t(t.x0 + x) + size_t(t.z0 + z) * size_t(c.sx) + size_t(t.y0 + y) * size_t(c.sx) * size_t(c.sz)];
    t.meshF = std::async(std::launch::async, [a = toWorldWhole(m), ids = t.ids]() { return meshAsset(a, ids, VOXEL_M); });
}

void ForestApp::pumpCaveMeshes() {
    for (CaveLive &c : caves_)
        for (int ti = 0; ti < int(c.tiles.size()) && ti < kCaveSlots; ++ti) {
            CaveLive::Tile &t = c.tiles[size_t(ti)];
            if (!t.meshF.valid() || t.meshF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
            const VoxMesh mesh = t.meshF.get();
            if (mesh.triCount() > 0) {
                world_.replaceFlyerMesh(t.model, mesh);
                world_.requestTlasRebuild();
                caveTilePublish(c, ti);   // (the slot's instance takes the new structure)
            } else {   // dug to nothing
                world_.publishProp(kCaveSlot0 + ti, false, t.model, t.msx, t.msy, t.msz, Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1), false);
            }
            if (t.again) caveTileRemesh(c, ti);
        }
}

}   // namespace v2
