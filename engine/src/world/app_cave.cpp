// ---------------------------------------------------------------------------
// app_cave.cpp -- THE CAVES' ForestApp side (declared in world/app_cave.inl; the shape and its dressing are
// world/cavegen.h). User 2026-10-26: "we need caves to our terrain. We need natural caves. caves that are lush and green
// with light sources. caves full of life ... any libraries we can use? we attempted caves in the past but failed" ->
// "yes" to one prototype cave near spawn, judged in motion before any spread.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <map>
#include <set>
#include <unordered_set>
#include <future>
#include <filesystem>
#include "world/cavegen.h"
#include "world/cavefield.h"
#include "world/cavekit.h"
#include "world/plantgen.h"
#include "ai/batgen.h"
#include "ai/mammalgen.h"
#include "ai/critters.h"

namespace v2 {

// WHERE THE CAVES ARE (user 2026-10-27: "Can you put the caves all over the map?" + "keep them somewhat rare"): the map's
// <name>.vbcavesites beside its .vbdem (tools/cave_spread.py -- the foot of a steep face, the best 4 km apart at least, a
// line a cave: the mouth, the way in, its noise seed; the first line the first cave, -8377 11529). ONE is grown at a time
// -- the nearest, once you come within kCaveLoadM of its mouth -- off the main thread, put in a few pieces a frame, and
// taken out again past kCaveDropM (caveStream). No file: the first cave alone, as before.
// THE KARST-PLACED SCAN (user 2026-10-26: "Use the USGS karst map as the placement rule" -- then "can you revert changes,
// bring back my old cave"): the real Elaphes, laid by tools/cave_sites.py's .vbcaves, only with V2_CAVE_SCAN=1
namespace {
constexpr double kCaveLoadM = 900.0;    // a site's mouth this near: its cave grown (~10 s from here to its walls)
constexpr double kCaveDropM = 1500.0;
// CAVES 2 (caveFieldScan): the field's entrances are looked for in a kCaveScanR square round you, again each time you
// cross into another kCaveScanCellM cell; a kCaveSiteCellM cell keeps its best one (caves somewhat rare -- user
// 2026-10-27: "keep them somewhat rare"), every kCaveScanStepM metres asked
constexpr double kCaveScanCellM = 400.0, kCaveScanR = 800.0, kCaveSiteCellM = 1000.0, kCaveScanStepM = 12.0;   // ...and the live cave taken out past this (never while you are in it)
constexpr double kCaveStepMs = 4.0;     // the main thread's share a frame while one comes in (the ground read, models)
constexpr double kCaveNearM = 300.0, kCaveNearStepMs = 40.0;   // ...and when you are this near its mouth (40: 2026-10-28, "make it instant" -- a few slower frames on arrival, not a second of them)
// ...AND ITS TILES' SHARE THEN (user 2026-10-27: "when teleporting to a cave, the cave generation was still very
// delayed"): each frame's tiles go in as one batch, and closing it waits on the device -- measured ~56 ms a batch in
// play, 103 of them 5.8 s of a teleport's 18. A bigger share is a few long frames instead of a hundred
constexpr double kCaveNearTileMs = 90.0;

}   // namespace

// WHAT EVERY CAVE SHARES (caveSharedInit, once): the ground's colours for a model's top, the forest's mushrooms, the trees'
// spider web, the scan (V2_CAVE_SCAN), the amethyst's own materials
struct ForestApp::CaveShared {
    uint8_t surface[cave::kSurfaceN][3] = {};
    std::vector<VoxModel> shrooms;
    VoxModel orb;
    cave::Scan scan;
    bool scanOk = false;
    uint8_t crystalMtl[6] = {0, 0, 0, 0, 0, 0};   // the amethyst's three polished colours, then the diamond's
    bool crystalTried = false;   // (minted off the first cave's palette -- caveLoadStep)
    const std::vector<cave::KitPiece> *kit = nullptr;   // the cave kit's pieces, once it is in (caveKitStep)
    // CAVES 2: THE MAP'S ONE CAVE FIELD (world/cavefield.h) -- every field cave is cut from it, so where two meet their air
    // is the same air. Seed 9: the preview's (engine/tools/cavefield_preview.cpp, recordings/17-19)
    std::shared_ptr<const cavefield::Field> field;
};

// A CAVE ON ITS WAY IN (caveLoadStep): 0 its shape on a worker, 1 the ground over its frame read (a few rows a frame),
// 2 grown on a worker (cave::build and everything made of it that is not the world's), 3 its plants' models, 4 its
// tiles' models, 5 the hill opened over it -- then it is caves_'s
struct ForestApp::CaveLoad {
    int site = -1, stage = 0;
    std::chrono::steady_clock::time_point t0;
    std::future<cave::Shape> shapeF;
    cave::Shape shape;
    int64_t bi0 = 0, bj0 = 0;
    int bw = 0, bd = 0, row = 0;
    std::vector<int> top, look;   // the ground over the frame: its top (voxels over the datum, INT_MIN water), its colour
    // ...read through ONE ground view and one rock view for the whole frame, made at the first row (2026-11-13, the frame-
    // budget pass: a view a 16-row piece was ~20 ms each -- ~90 frames of 22 ms a cave)
    std::shared_ptr<DemTiles::View> view;
    std::shared_ptr<RockTiles::View> rocks;
    std::future<std::shared_ptr<CaveGrown>> growF;
    std::shared_ptr<CaveGrown> g;
    // (its walk cut, built on a worker through stage 4 -- ClipGround::buildWalkCut; stage 5 swaps it in, 2026-11-12)
    std::future<std::shared_ptr<const ClipGround::EditMap>> walkF;
    std::shared_ptr<const ClipGround::EditMap> walkBase;
    int next = 0;
    int calls = 0;                 // frames it has had (the log's)
    int slots = 0, noSlot = 0;     // the tiles' slots handed out (stage 4), and the tiles left without one
    double stageMs[6] = {};        // when each step ended, ms from the start
    double plantMs = 0.0, tileMs = 0.0, worstMs = 0.0;   // the main thread's own: in addFlyerModel / caveTileBuild, the worst one
    double batchMs = 0.0, trimMs = 0.0;   // ...and the tiles' batch drained, their seen-faces meshes made and put in
    int tileFrames = 0;
    // THE TILES MESHED ON EVERY CORE (2026-10-28, "make the caves generate like the rest of the world"): each tile's rows
    // found and its seen faces meshed off the main thread, against the template's colour table; done[ti] once its mesh is in
    struct TileOut { int y0 = 0, h = 0, d = 0; VoxMesh mesh; };
    std::vector<TileOut> tileOut;
    std::unique_ptr<std::atomic<uint8_t>[]> tileDone;
    std::vector<std::future<void>> tileWork;
    std::vector<int> tileOrder;   // (the order they go in: nearest the player first)
    void waitTiles() {
        for (auto &f : tileWork)
            if (f.valid()) f.wait();
    }
    // ...AND THE PLANTS THE SAME (out.y0/h/d: the model's dims, x, up, depth)
    std::vector<TileOut> plantOut;
    std::unique_ptr<std::atomic<uint8_t>[]> plantDone;
    std::vector<std::future<void>> plantWork;
    void waitPlants() {
        for (auto &f : plantWork)
            if (f.valid()) f.wait();
    }
    // A KIT CAVE (cavekit.h): its layout, laid in step 0 under the hill as a coarse copy of it has it (every kCoarse-th
    // column, round the mouth) -- the shape the ground is copied for and grown is only its way in
    bool kit = false;
    cave::KitLayout K;
    static constexpr int kCoarse = 8;
    std::vector<int> coarse;
    int64_t cgx0 = 0, cgz0 = 0;
    int cgn = 0;
    int coarseTop(int64_t ci, int64_t cj) const {
        const int64_t a = std::clamp<int64_t>((ci - cgx0 + kCoarse / 2) / kCoarse, 0, cgn - 1);
        const int64_t b = std::clamp<int64_t>((cj - cgz0 + kCoarse / 2) / kCoarse, 0, cgn - 1);
        return coarse[size_t(b) * size_t(cgn) + size_t(a)];
    }
};
struct ForestApp::CaveGrown {
    bool ok = false;
    CaveLive c;
    std::vector<VoxModel> plantModels;   // c.plants' own, in order (their models made on the main thread)
    std::vector<std::pair<int64_t, int64_t>> dug, owned;
    std::vector<uint32_t> hollow;
    std::vector<uint8_t> dugMask;
    double genMs = 0.0;
    std::vector<int> tileKit, tileY0;   // a kit cave's: each tile's kit tile (| its turn << 16) or -1, and its bottom row
};

// THE CAVE KIT ON ITS WAY IN (caveKitStart, caveKitStep): its pieces grown on a worker, then every piece's 16 tiles meshed on
// every core against the tile template and put in as clones of it -- the models every kit cave's tiles ARE
struct ForestApp::CaveKit {
    std::future<void> grow;
    std::vector<cave::KitPiece> pieces;
    std::array<std::array<uint8_t, 4>, 255> pal{};
    struct T { int model = -1, h = 0; VoxMesh mesh; };
    std::vector<T> tiles;   // piece * 16 + its row * 4 + its column
    std::unique_ptr<std::atomic<uint8_t>[]> done;
    std::vector<std::future<void>> work;
    int stage = 0, next = 0;
    std::chrono::steady_clock::time_point t0;
    double growMs = 0.0;
};

// THE GEMS A DIAMOND'S LIGHT SEES: diamond voxels with air beside them within 2.5 m of model voxel (lx, ly, lz) -- grown,
// then after each bite that takes one (caveDig: under half of what it saw grown, the deposit is mined and it goes dark)
template <class Cave> static int caveGemsInSight(const Cave &c, int lx, int ly, int lz, std::vector<uint32_t> *cells = nullptr) {
    constexpr int R = 25;
    const size_t plane = size_t(c.sx) * size_t(c.sz);
    auto at = [&](int X, int Y, int Z) { return c.vox[size_t(X) + size_t(Z) * size_t(c.sx) + size_t(Y) * plane]; };
    auto open = [&](int X, int Y, int Z) { return X >= 0 && Y >= 0 && Z >= 0 && X < c.sx && Y < c.sy && Z < c.sz && at(X, Y, Z) == 0; };
    int n = 0;
    for (int y = std::max(0, ly - R); y <= std::min(c.sy - 1, ly + R); ++y)
        for (int z = std::max(0, lz - R); z <= std::min(c.sz - 1, lz + R); ++z)
            for (int x = std::max(0, lx - R); x <= std::min(c.sx - 1, lx + R); ++x) {
                const uint8_t g = at(x, y, z);
                if (g < cave::kDiamond || g > cave::kDiamondTip) continue;
                if (open(x + 1, y, z) || open(x - 1, y, z) || open(x, y + 1, z) || open(x, y - 1, z) || open(x, y, z + 1) || open(x, y, z - 1)) {
                    ++n;
                    if (cells) cells->push_back(uint32_t(size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane));
                }
            }
    return n;
}

void ForestApp::caveKitStart() {
    // (OFF by default since 2026-10-29 -- user: "the caves have really small tunnels. restore the previous caves": every
    //  cave grown whole from the noise again; V2_CAVE_KIT=1 the kit, as 10-28)
    const char *kitEnv = std::getenv("V2_CAVE_KIT");
    if (caveKit_ || !(kitEnv && kitEnv[0] == '1') || !caveShared_) return;
    caveKit_ = std::make_shared<CaveKit>();
    CaveKit *K = caveKit_.get();
    std::shared_ptr<const CaveShared> sh = caveShared_;
    K->t0 = std::chrono::steady_clock::now();
    K->pieces.resize(size_t(cave::kKitKinds) * cave::kKitBands);
    K->grow = std::async(std::launch::async, [K, sh]() {
        for (int k = 0; k < cave::kKitKinds; ++k)
            for (int b = 0; b < cave::kKitBands; ++b)
                cave::kitBuild(k, b, sh->surface, &sh->shrooms, &sh->orb, &K->pieces[size_t(cave::kitPieceIndex(k, b))], &K->pal);
        K->growMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - K->t0).count();
    });
    std::printf("  caves    the kit: %d pieces growing (V2_CAVE_KIT=1)\n", cave::kKitKinds * cave::kKitBands);
}

bool ForestApp::caveKitStep(bool wait) {
    if (!caveKit_) return true;
    CaveKit &K = *caveKit_;
    if (K.stage == 2) return true;
    if (K.stage == 0) {
        if (!wait && K.grow.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        K.grow.get();
        caveEnsureMaterials(K.pal);
        if (caveTileBase_ < 0) {
            std::printf("  caves    WARNING: the kit has no tile template -- kit caves off\n");
            caveKit_.reset();
            return true;
        }
        const std::vector<uint8_t> ids = *world_.flyerEntryIds(caveTileBase_);
        const int nT = int(K.pieces.size()) * 16;
        K.tiles.assign(size_t(nT), {});
        K.done.reset(new std::atomic<uint8_t>[size_t(nT)]);
        for (int i = 0; i < nT; ++i) K.done[size_t(i)] = 0;
        auto next = std::make_shared<std::atomic<int>>(0);
        CaveKit *kp = &K;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency() - 1u);
        for (unsigned w = 0; w < nt; ++w)
            K.work.push_back(std::async(std::launch::async, [kp, next, ids, nT]() {
                constexpr int N = cave::kKitCell, kT = 32;
                for (int k; (k = (*next)++) < nT;) {
                    const cave::KitPiece &P = kp->pieces[size_t(k / 16)];
                    const int tx0 = (k % 4) * kT, tz0 = ((k % 16) / 4) * kT;
                    // ITS SEEN FACES (meshCaveTile): every voxel off the piece's block is rock -- the next piece's, or the hill's
                    CaveTileIn in;
                    in.w = kT, in.h = P.h, in.d = kT;
                    in.vox.resize(size_t(kT) * kT * size_t(P.h));
                    for (int y = 0; y < P.h; ++y)
                        for (int z = 0; z < kT; ++z)
                            for (int x = 0; x < kT; ++x)
                                in.vox[size_t(x) + size_t(z) * kT + size_t(y) * kT * kT] =
                                    P.vox[size_t(tx0 + x) + size_t(tz0 + z) * N + size_t(y) * N * N];
                    const int W = kT + 2;
                    in.occ.assign(size_t(W) * W * size_t(P.h + 2), 1);
                    for (int yy = 0; yy < P.h + 2; ++yy)
                        for (int zz = 0; zz < W; ++zz)
                            for (int xx = 0; xx < W; ++xx) {
                                const int X = tx0 + xx - 1, Y = yy - 1, Z = tz0 + zz - 1;
                                if (X < 0 || Z < 0 || Y < 0 || X >= N || Z >= N || Y >= P.h) continue;
                                in.occ[size_t(xx) + size_t(zz) * W + size_t(yy) * W * W] = P.vox[size_t(X) + size_t(Z) * N + size_t(Y) * N * N] ? 1 : 0;
                            }
                    kp->tiles[size_t(k)].h = P.h;
                    kp->tiles[size_t(k)].mesh = meshCaveTile(in, ids);
                    kp->done[size_t(k)].store(1, std::memory_order_release);
                }
            }));
        K.stage = 1;
    }
    int clones = 0;
    for (; K.next < int(K.tiles.size()); ++K.next) {
        if (!wait && K.done[size_t(K.next)].load(std::memory_order_acquire) == 0) return false;
        if (wait) while (K.done[size_t(K.next)].load(std::memory_order_acquire) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (clones >= World::kLooseBuildsPerFrame) {
            if (!wait) return false;
            world_.loadSyncPoint(), clones = 0;
        }
        CaveKit::T &t = K.tiles[size_t(K.next)];
        if (t.mesh.triCount() > 0) {
            t.model = world_.cloneFlyerMesh(caveTileBase_, t.mesh, 32, t.h, 32);
            clones += t.model >= 0;
        }
        t.mesh = VoxMesh{};
    }
    for (auto &f : K.work) f.wait();
    K.work.clear();
    world_.requestTlasRebuild();
    world_.assignModelTables();
    caveShared_->kit = &K.pieces;
    K.stage = 2;
    size_t tris = 0;
    int models = 0;
    for (const CaveKit::T &t : K.tiles)
        if (t.model >= 0) tris += world_.flyerTris(t.model), ++models;
    std::printf("  caves    the kit: %zu pieces grown in %.0f ms; %d tile models (%zu triangles) shared by every cave, %.0f ms in all\n",
                K.pieces.size(), K.growMs, models, tris,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - K.t0).count());
    return true;
}

// THE POLISH AND THE TILE TEMPLATE (once, off the first cave's palette or the kit's -- see caveLoadStep's steps 3 and 4)
void ForestApp::caveEnsureMaterials(const std::array<std::array<uint8_t, 4>, 255> &pal) {
        if (!caveShared_->crystalTried) {
            caveShared_->crystalTried = true;
            const uint8_t entries[6] = {cave::kAmethystDark, cave::kAmethyst, cave::kAmethystLight,
                                        cave::kDiamond, cave::kDiamondLight, cave::kDiamond};   // (the gems: the last a repeat, unused)
            for (int k = 0; k < 5; ++k) {
                const uint8_t id = world_.palette.forModelColor(pal[size_t(entries[k]) - 1], /*conifer=*/false, /*exact=*/true);
                if (id == mat::AIR) continue;
                world_.noteHeldMtl(id);
                world_.palette.setNoShare(id);
                world_.setMaterialGlass(id, 1.0f, 0.05f, 0.08f, 1.0f);
                caveShared_->crystalMtl[k] = id;
            }
            int got = 0;
            for (uint8_t m : caveShared_->crystalMtl) got += m != 0;
            std::printf("  caves    the amethyst and the diamonds polished: %d of 5 colours on entries of their own\n", got);
        }
        if (caveTileBase_ < 0) {   // THE TEMPLATE (once): one voxel of every entry a tile can hold, the glow colours forced as caveTileBuild's
            VoxModel m;
            const int nE = cave::kSurface0 + cave::kSurfaceN - 1;
            m.sx = nE, m.sy = 1, m.sz = 1;
            m.pal = pal;
            m.m.resize(size_t(nE));
            for (int e = 0; e < nE; ++e) m.m[size_t(e)] = uint8_t(e + 1);
            const size_t forcedWas = world_.forcedColour_.size();
            world_.forceModelColour(cave::kGlowWormRgb[0], cave::kGlowWormRgb[1], cave::kGlowWormRgb[2], world_.behaviourMtl(4));
            world_.forceModelColour(cave::kGlowCapRgb[0], cave::kGlowCapRgb[1], cave::kGlowCapRgb[2], world_.behaviourMtl(0));
            world_.forceModelColour(cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], world_.behaviourMtl(0));
            if (caveAmethystMtl_)
                world_.forceModelColour(cave::kAmethystGlowRgb[0], cave::kAmethystGlowRgb[1], cave::kAmethystGlowRgb[2], caveAmethystMtl_);
            if (caveDiamondMtl_)
                world_.forceModelColour(cave::kDiamondGlowRgb[0], cave::kDiamondGlowRgb[1], cave::kDiamondGlowRgb[2], caveDiamondMtl_);
            // (the diamond ore's gems are in the rock: polished as the amethyst's crystals are -- crystalMtl 3, 4)
            for (int k = 3; k < 5; ++k)
                if (caveShared_->crystalMtl[k]) {
                    const auto &col = pal[size_t(k == 3 ? cave::kDiamond : cave::kDiamondLight) - 1];
                    world_.forceModelColour(col[0], col[1], col[2], caveShared_->crystalMtl[k]);
                }
            int sx = 0, sy = 0, sz = 0;
            caveTileBase_ = world_.addFlyerModel(m, "cave tile template", &sx, &sy, &sz, /*keepVoxels=*/false, /*matchTol=*/0);
            world_.forcedColour_.resize(forcedWas);
            world_.assignModelTables();
            if (caveTileBase_ < 0) std::printf("  caves    WARNING: the tiles' template did not load -- no tiles\n");
        }
}

void ForestApp::caveSharedInit() {
    if (caveShared_) return;
    auto sh = std::make_shared<CaveShared>();
    // THE GROUND'S COLOURS for the model's top: the photograph's eight (the cover's own ramp, as the ground draws a bare
    // column), as rock (half granite), as soil, as grass (greened) -- so the hillside over the cave reads as the hillside
    const DemTiles &dt = clip_.demTiles();
    for (int p = 0; p < 8; ++p) {
        const int q = std::min(p, std::max(0, dt.rampCount - 1));
        const int r = dt.rampCount > 0 ? dt.ramp[3 * q] : 140, g = dt.rampCount > 0 ? dt.ramp[3 * q + 1] : 132,
                  b = dt.rampCount > 0 ? dt.ramp[3 * q + 2] : 120;
        const uint8_t rock[3] = {uint8_t((r + 150) / 2), uint8_t((g + 146) / 2), uint8_t((b + 138) / 2)};
        const uint8_t soil[3] = {uint8_t(r), uint8_t(g), uint8_t(b)};
        const uint8_t grass[3] = {uint8_t(r * 8 / 10), uint8_t(std::min(255, g * 105 / 100)), uint8_t(b * 7 / 10)};
        for (int c = 0; c < 3; ++c) sh->surface[p][c] = rock[c], sh->surface[8 + p][c] = soil[c], sh->surface[16 + p][c] = grass[c];
    }
    // THE FOREST'S MUSHROOMS (user 2026-10-26: "for the mushroom use the same assets from the pine forest terrain"): EVERY
    // age of each of the four, on the forest's own seeds (treestream.cpp's mushModel) -- the same models you meet there
    // (user 2026-10-27: "the caves dont seem to have any big mushrooms?? spawn all the sizes in the caves" -- four ages a
    //  kind, 1/8..7/8 of the way, left the oldest and biggest out)
    for (int sp = 0; sp < plantgen::kShKinds; ++sp)
        for (int i = 0; i < plantgen::kShVariants[sp]; ++i) {
            VoxModel m = plantgen::plBuildChecked(0x5A00u + uint32_t(sp), uint32_t(i),
                                                  [sp, i](plantgen::PlRng &r, bool full) { return plantgen::plShroomRaw(sp, i, r, full); });
            if (m.sx > 0) sh->shrooms.push_back(std::move(m));
        }
    // ...AND THE TREES' SPIDER WEB, hung from its walls (user 2026-10-27: "add spider webs to the caves" -> "same ones on
    // the trees"): orbWebModel, the same 17-voxel orb
    sh->orb = orbWebModel(nullptr, nullptr, nullptr);
    // THE AMETHYST'S TIPS GLOW (user 2026-10-27: "yes make the crystal tips glow" -- under the berries' amber bulbs the
    // purple read as black): the tip colour minted its own id, kept from every other model (setNoShare), and made an
    // emitter -- it renders violet and lights nothing, so no bulb slot and nothing to switch on or off
    if (!caveAmethystMtl_) {
        const uint8_t id = world_.palette.forModelColor(
            {cave::kAmethystGlowRgb[0], cave::kAmethystGlowRgb[1], cave::kAmethystGlowRgb[2], 255}, /*conifer=*/false, /*exact=*/true);
        if (id != mat::AIR && tracer_.addEmitter(id, Vec3(1.6f, 0.75f, 3.2f))) {
            world_.noteHeldMtl(id);
            world_.palette.setNoShare(id);
            world_.uploadMaterials();
            caveAmethystMtl_ = id;
        } else {
            std::printf("  caves    the amethyst's glow: %s -- its tips stay plain\n", id == mat::AIR ? "no palette room" : "no emitter slot");
        }
    }
    // ...AND THE DIAMONDS' (user 2026-10-28: "make them glow a cyan color similar to the purple crystals"): the same, cyan
    diamondGlowMtl();
    sh->field = std::make_shared<cavefield::Field>(9u);
    caveShared_ = sh;
}

// THE DIAMONDS' CYAN GLOW, minted once (see caveSharedInit) -- and asked for by the menus' empty squares too (user
// 2026-10-28: "make the squares emmisve cyan like the diamonds"), whichever comes first. 0: no room for it
uint8_t ForestApp::diamondGlowMtl() {
    if (caveDiamondMtl_) return caveDiamondMtl_;
    const uint8_t id = world_.palette.forModelColor(
        {cave::kDiamondGlowRgb[0], cave::kDiamondGlowRgb[1], cave::kDiamondGlowRgb[2], 255}, /*conifer=*/false, /*exact=*/true);
    if (id != mat::AIR && tracer_.addEmitter(id, Vec3(0.9f, 2.9f, 3.2f))) {
        world_.noteHeldMtl(id);
        world_.palette.setNoShare(id);
        world_.uploadMaterials();
        caveDiamondMtl_ = id;
    } else {
        std::printf("  caves    the diamonds' glow: %s -- their tips stay plain\n", id == mat::AIR ? "no palette room" : "no emitter slot");
    }
    return caveDiamondMtl_;
}

int ForestApp::caveNearestSite(double wx, double wz, double *dist) const {
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < int(caveSites_.size()); ++i) {
        const double dx = caveSites_[size_t(i)].x - wx, dz = caveSites_[size_t(i)].z - wz, d = dx * dx + dz * dz;
        if (d < bd) bd = d, best = i;
    }
    if (dist) *dist = best >= 0 ? std::sqrt(bd) : 1e300;
    return best;
}

void ForestApp::loadCaves() {
    caves_.clear(), caveSites_.clear(), caveLoad_.reset(), caveLiveSite_ = -1;
    // CAVES OFF BY DEFAULT (user 2026-11-13: "can you just toggle caves off but keep them in code incase we want to turn them
    // back on") -- they were the GPU hangs of that day's tests (a low flight across a re-base hung 6 of 10 with caves, 0 of
    // 5 without) and the cave-loading hitches. All the code stays: V2_CAVES=1 brings them back (V2_NO_CAVES=1 still wins)
    static const bool kCavesOn = std::getenv("V2_CAVES") && std::atoi(std::getenv("V2_CAVES")) == 1;
    if (!kCavesOn) caveFieldCaves_ = false;
    if (opt_.playerBuild || !clip_.ok || std::getenv("V2_NO_CAVES") || !kCavesOn) return;
    // (a map's own sites, <map>.vbcavesites -- tools/cave_spread.py; Tahoe's also its first cave with none: 2026-10-28,
    //  the Weminuche has its own 27)
    const bool tahoeMap = opt_.clipDem.find("tahoe") != std::string::npos;
    // CAVES 2 BY DEFAULT (user 2026-11-02: "go ahead with the whole caves 2 plan"): the map's own cave field, its entrances
    // found as you go (caveFieldScan) -- on every streamed map. The old hand-spread sites (<map>.vbcavesites, the first
    // cave) and the scan stay behind V2_CAVE_SITES=1 / V2_CAVE_SCAN=1
    caveFieldCaves_ = std::getenv("V2_CAVE_SITES") == nullptr && std::getenv("V2_CAVE_SCAN") == nullptr;
    caveScanAt_ = INT64_MIN, caveSiteCells_.clear();
    if (!caveFieldCaves_ && !tahoeMap) {
        const size_t dot = opt_.clipDem.rfind(".vbdem");
        if (dot == std::string::npos || !std::filesystem::exists(opt_.clipDem.substr(0, dot) + ".vbcavesites")) return;
    }
    auto readCaveSpread = [](const std::string &demPath) {
        std::vector<CaveSiteRec> out;
        const size_t dot = demPath.rfind(".vbdem");
        if (dot == std::string::npos) return out;
        FILE *f = std::fopen((demPath.substr(0, dot) + ".vbcavesites").c_str(), "r");
        if (!f) return out;
        CaveSiteRec s;
        while (std::fscanf(f, "%lf %lf %f %f %d", &s.x, &s.z, &s.ux, &s.uz, &s.seed) == 5) out.push_back(s);
        std::fclose(f);
        return out;
    };
    auto readCaveScanSites = [](const std::string &demPath) {
        std::vector<CaveSiteRec> out;
        const size_t dot = demPath.rfind(".vbdem");
        if (dot == std::string::npos) return out;
        FILE *f = std::fopen((demPath.substr(0, dot) + ".vbcaves").c_str(), "r");
        if (!f) return out;
        char name[64];
        CaveSiteRec s;
        int rot = 0;
        while (std::fscanf(f, "%63s %lf %lf %f %f %f %f %d %f %f %f", name, &s.x, &s.z, &s.ux, &s.uz, &s.u0, &s.yfloor, &rot, &s.scale,
                           &s.ex, &s.ey) == 11) {
            s.scan = name, s.rot = rot != 0;
            out.push_back(s);
        }
        std::fclose(f);
        return out;
    };
    const bool useScan = std::getenv("V2_CAVE_SCAN") != nullptr;
    if (useScan) {
        caveSites_ = readCaveScanSites(opt_.clipDem);
        if (caveSites_.empty()) {
            std::printf("  caves    none: no karst cave site for this map (tools/cave_karst.py, tools/cave_sites.py)\n");
            return;
        }
        caveSites_.resize(1);   // (one scan cave, as it was)
    } else if (!caveFieldCaves_) {
        caveSites_ = readCaveSpread(opt_.clipDem);
        // YOUR CAVE'S SITE (user 2026-10-26: "can you revert changes, bring back my old cave"): the foot of a 45-50 degree
        // face 220 m east-north-east of home 2, the way in north-east -- always the first
        if (caveSites_.empty() && tahoeMap) caveSites_.push_back(CaveSiteRec{-8377.0, 11529.0, 0.70710678f, -0.70710678f, 13});
        if (const char *e = std::getenv("V2_CAVE_SEED")) caveSites_.front().seed = std::atoi(e);
    }
    caveSharedInit();
    if (!useScan && !caveFieldCaves_) caveKitStart();
    if (caveFieldCaves_) caveFieldScan(double(player_.pos.x) + clip_.originX, double(player_.pos.z) + clip_.originZ);
    if (useScan && !caveShared_->scanOk) {
        caveShared_->scanOk = cave::loadScan(v2::asset("game/assets/caves/" + caveSites_.front().scan + ".vbcave"), &caveShared_->scan);
        if (!caveShared_->scanOk) {
            std::printf("  caves    the scan %s did not load (game/assets/caves/%s.vbcave)\n", caveSites_.front().scan.c_str(),
                        caveSites_.front().scan.c_str());
            caveSites_.clear();
            return;
        }
    }
    // ...THE NEAREST, IF YOU START BY ONE: grown now, in the load (a launch that left off in it puts you back -- caveResume)
    const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
    double d = 0.0;
    const int nearest = caveNearestSite(px, pz, &d);
    std::printf("  caves    %zu sites over the map (%s), one grown at a time within %.0f m of its mouth; the nearest %.0f m off\n",
                caveSites_.size(), useScan ? "the karst scan" : "tools/cave_spread.py", kCaveLoadM, d);
    if (nearest >= 0 && d <= kCaveLoadM) {
        caveLoad_ = std::make_shared<CaveLoad>();
        caveLoad_->site = nearest;
        caveLoadStep(/*wait=*/true);
    }
}

// THE ONE CAVE'S STREAM (each frame, tickCaves): the live one dropped once you are far from it; a load carried a step on;
// with neither, the nearest site's begun once you are near it
// -- CAVES 2: THE MAP'S FIELD INTO A CAVE (user 2026-11-02: "go ahead with the whole caves 2 plan") -----------------------
// A field shape's box (cave::fieldShape) filled from the one field on the worker: every grid point's density, the column's
// own ground under it (the copy caveLoadStep read), metres over the datum as the field is asked everywhere -- so the same
// world point gives the same answer from any cave's frame. Over the ground is the hill's, never the cave's.
static constexpr float kFieldWallM = 0.4f;   // (caveFillFieldNet: the field caves' walls, metres thicker)

void ForestApp::caveFillFieldNet(cave::Shape &S, const cavefield::Field &F, double wx, double wz, float ux, float uz,
                                 double mouthY, const std::function<int(int64_t, int64_t)> &topVox) {
    cave::Net &n = S.net;
    const size_t plane = size_t(n.nu) * size_t(n.nv), N = plane * size_t(n.ny);
    n.d.assign(N, 1e9f);
    std::vector<float> prim(N, 1e9f);
    const float lx = -uz, lz = ux;
    auto groundM = [&](double x, double z) {
        const int t = topVox(int64_t(std::floor(x / VOXEL_M)), int64_t(std::floor(z / VOXEL_M)));
        return t == INT_MIN ? std::numeric_limits<float>::quiet_NaN() : float(double(t) * VOXEL_M);
    };
    // a row of the box across (v) on a thread of its own, as noiseShape's (the field and the copy are only read)
    auto row = [&](int iv) {
        for (int iu = 0; iu < n.nu; ++iu) {
            const float u = n.u0 + float(iu) * n.cell, v = n.v0 + float(iv) * n.cell;
            const double x = wx + double(u * ux + v * lx), z = wz + double(u * uz + v * lz);
            const float g = groundM(x, z);
            const float gx = groundM(x + 1.0, z) - groundM(x - 1.0, z), gz = groundM(x, z + 1.0) - groundM(x, z - 1.0);
            const float slope = std::isfinite(gx + gz) ? std::atan(0.5f * std::sqrt(gx * gx + gz * gz)) * 57.29578f : 0.0f;
            const cavefield::Column col = F.column(float(x), float(z), g, slope);
            // (2 m of rock kept inside the box's sides, as noiseShape's: a cave never ends in the box's flat wall)
            const float side = std::max({n.u0 + 2.0f - u, u - (n.u1() - 2.0f), n.v0 + 2.0f - v, v - (n.v1() - 2.0f)});
            for (int iy = 0; iy < n.ny; ++iy) {
                const float y = n.y0 + float(iy) * n.cell, yW = float(mouthY) + y;
                float d = 1e9f;
                // (~metres: a bore 1.5-3 m) -- and kFieldWallM thicker every way: the first field caves came out at 7-10 M triangles
                // against the old caves' 4.6 M, on a card the game already fills (the 10-06 VRAM census)
                if (std::isfinite(g) && yW < g + 1.0f) d = F.at(col, float(x), yW, float(z)).d * 1.5f + kFieldWallM;
                const float box = std::max({side, n.y0 + 2.0f - y, y - (n.y1() - 2.0f)});
                const size_t i = size_t(iu) + size_t(iv) * size_t(n.nu) + size_t(iy) * plane;
                n.d[i] = std::max(d, box);
                prim[i] = cave::shapeD(S, u, v, y);
            }
        }
    };
    {
        std::atomic<int> next{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(2u, std::thread::hardware_concurrency());
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (int iv; (iv = next++) < n.nv;) row(iv);
            });
        for (auto &t : ts) t.join();
    }
    long air = 0;
    for (float d : n.d) air += d < 0.0f;
    // ONLY WHAT THE WAY IN REACHES (cave::netFlood): the field's other air in the box -- pockets no one could ever walk
    // to -- is rock again (the first field cave kept it all: 12.3 M triangles of walls round air nobody could reach)
    n.kept = 0, n.dropped = 0;
    cave::netFlood(S, prim, cave::NetTune{}.passM);
    std::printf("  caves    field net %d x %d x %d at %.1f m: %.1f%% air, %ld cells reached from the way in, %ld cut off%c", n.nu,
                n.nv, n.ny, double(n.cell), 100.0 * double(air) / double(std::max<size_t>(1, N)), n.kept, n.dropped, 10);
}

// THE FIELD'S ENTRANCES ROUND YOU (caves 2): where the field opens to the ground (cavefield's entrances -- steep ground,
// its entrance noise high) and air lies 12-48 m on into the hill, 4-30 m under the mouth, a site: its way in UP the
// slope. The best a kCaveSiteCellM cell; a cell once looked at keeps its answer (caveSiteCells_)
void ForestApp::caveFieldScan(double wx, double wz) {
    if (!caveShared_ || !caveShared_->field || !clip_.ok) return;
    const int64_t cx = int64_t(std::floor(wx / kCaveScanCellM)), cz = int64_t(std::floor(wz / kCaveScanCellM));
    const int64_t key = (cx << 32) ^ (cz & 0xFFFFFFFFll);
    if (key == caveScanAt_) return;
    DemTiles *dt = clip_.demTilesForMesh();
    if (!dt || dt->w0 <= 0) return;
    caveScanAt_ = key;
    const auto t0 = std::chrono::steady_clock::now();
    const cavefield::Field &F = *caveShared_->field;
    const cavefield::Tune &T = F.tune();
    const double R = kCaveScanR;
    const DemTiles::View v = dt->view(1, wx - R - 8.0, wz - R - 8.0, wx + R + 8.0, wz + R + 8.0);
    if (v.w <= 0) return;
    struct Best { double x = 0.0, z = 0.0; float ux = 1.0f, uz = 0.0f; int score = 0; };
    std::map<int64_t, Best> best;
    auto cellOf = [](double x, double z) {
        return (int64_t(std::floor(x / kCaveSiteCellM)) << 32) ^ (int64_t(std::floor(z / kCaveSiteCellM)) & 0xFFFFFFFFll);
    };
    for (double z = std::floor((wz - R) / kCaveScanStepM) * kCaveScanStepM; z <= wz + R; z += kCaveScanStepM)
        for (double x = std::floor((wx - R) / kCaveScanStepM) * kCaveScanStepM; x <= wx + R; x += kCaveScanStepM) {
            const int64_t sc = cellOf(x, z);
            if (caveSiteCells_.count(sc)) continue;
            if ((v.cover(x, z) >> 4) == 5) continue;   // (no cave under a lake)
            const float g = v.heightM(x, z);
            const float gx = (v.heightM(x + 2.0, z) - v.heightM(x - 2.0, z)) * 0.25f;
            const float gz = (v.heightM(x, z + 2.0) - v.heightM(x, z - 2.0)) * 0.25f;
            const float grade = std::sqrt(gx * gx + gz * gz);
            const float slope = std::atan(grade) * 57.29578f;
            if (slope < T.slopeLoDeg || slope > T.slopeHiDeg + 6.0f || grade < 1e-4f) continue;
            const cavefield::Column col = F.column(float(x), float(z), g, slope);
            if (col.open < 0.5f) continue;
            const float ux = gx / grade, uz = gz / grade;   // (up the slope: into the hill)
            int score = 0;
            for (float u = 12.0f; u <= 48.0f; u += 6.0f) {
                const double qx = x + double(ux * u), qz = z + double(uz * u);
                const float qg = v.heightM(qx, qz);
                const cavefield::Column qc = F.column(float(qx), float(qz), qg, 0.0f);
                for (float dd = 4.0f; dd <= 30.0f; dd += 4.0f) score += F.at(qc, float(qx), g - dd, float(qz)).d < 0.0f;
            }
            if (score < 6) continue;
            Best &b = best[sc];
            if (score > b.score) b = Best{x, z, ux, uz, score};
        }
    int added = 0;
    for (const auto &kv : best) {
        CaveSiteRec rec;
        rec.x = kv.second.x, rec.z = kv.second.z, rec.ux = kv.second.ux, rec.uz = kv.second.uz, rec.field = true;
        // (its own seed, from where it is: every site's spiral its own -- see the shape, caveGrow)
        rec.seed = int((uint32_t(int64_t(std::floor(rec.x))) * 73856093u ^ uint32_t(int64_t(std::floor(rec.z))) * 19349663u) & 0x7FFFFFFFu);
        caveSites_.push_back(rec);
        caveSiteCells_.insert(kv.first);
        ++added;
    }
    // (every site cell wholly inside the square is settled -- found its site, or has none)
    for (double z = std::ceil((wz - R) / kCaveSiteCellM) * kCaveSiteCellM; z + kCaveSiteCellM <= wz + R; z += kCaveSiteCellM)
        for (double x = std::ceil((wx - R) / kCaveSiteCellM) * kCaveSiteCellM; x + kCaveSiteCellM <= wx + R; x += kCaveSiteCellM)
            caveSiteCells_.insert(cellOf(x + 1.0, z + 1.0));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  caves    field scan round (%.0f, %.0f): %d new entrance%s (%zu known), %.0f ms%c", wx, wz, added,
                added == 1 ? "" : "s", caveSites_.size(), ms, 10);
    std::fflush(stdout);
}

void ForestApp::caveStream() {
    const double px = double(player_.pos.x) + (clip_.ok ? clip_.originX : 0.0);
    const double pz = double(player_.pos.z) + (clip_.ok ? clip_.originZ : 0.0);
    if (caveFieldCaves_) caveFieldScan(px, pz);   // (CAVES 2: the field's entrances as you go)
    if (caveSites_.empty()) return;
    if (!caves_.empty() && caveLiveSite_ >= 0 && !caveInside_) {
        const CaveSiteRec &s = caveSites_[size_t(caveLiveSite_)];
        if (std::hypot(s.x - px, s.z - pz) > kCaveDropM) {
            const auto tu = std::chrono::steady_clock::now();
            caveUnload();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tu).count();
            if (ms > 20.0) std::printf("slow: caveUnload %.0f ms\n", ms), std::fflush(stdout);
        }
    }
    if (caveLoad_) {
        // (THE FRAME'S SLICE, platform/framebudget.h: a frame the streaming has already spent passes the cave's step on --
        //  up to 4 frames running, then it goes anyway: a cave still grows in seconds, never on top of a burst of trees)
        static int passed = 0;
        if (gFrameBudget.spent() && passed < 4) {
            ++passed;
            return;
        }
        passed = 0;
        const int st = caveLoad_->stage;
        const auto tl = std::chrono::steady_clock::now();
        caveLoadStep(/*wait=*/false);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tl).count();
        if (ms > 20.0) std::printf("slow: caveLoadStep stage %d -> %d, %.0f ms\n", st, caveLoad_ ? caveLoad_->stage : -1, ms), std::fflush(stdout);
        return;
    }
    double d = 0.0;
    const int nearest = caveNearestSite(px, pz, &d);
    if (nearest < 0 || nearest == caveLiveSite_ || d > kCaveLoadM) return;
    // ...NOT BACK AND FORTH (user 2026-11-13: "investigate hitching in the game and optimize and smooth it out" -- the
    // 13:11 earth.bat log grew a cave SEVEN times, sites 3, 6, 3, 6, 13, 12, 13, 4, walking between mouths 500-750 m
    // apart: one cave lives at a time, and every change of the nearest threw it away and grew the next -- 7-14 s of
    // workers and 20-104 ms frames each). The live one stays until another's mouth is kCaveSwitchM nearer than its own
    constexpr double kCaveSwitchM = 400.0;
    if (!caves_.empty() && caveLiveSite_ >= 0 && size_t(caveLiveSite_) < caveSites_.size()) {
        const CaveSiteRec &live = caveSites_[size_t(caveLiveSite_)];
        if (std::hypot(live.x - px, live.z - pz) < d + kCaveSwitchM) return;
    }
    // NOT WHILE FLYING (user 2026-10-30: "do a fly over on lake tahoe and measure whats causing the hitching"): a cave's
    // tiles go in a batch a frame, and each batch waits on the device (~56 ms) -- a run of 70-95 ms frames over every
    // mouth flown past. A cave is walked into: it is grown once you are on foot within kCaveLoadM (~10 s to its walls)
    if (player_.fly) return;
    // ...NOR IN A PLANE OR A CAR (user 2026-11-13, the 14:44 earth.bat log: a Cessna flight grew EIGHT caves one after
    // another -- sites 3, 8, 13, 15, 16, 21, 25, 27, 31 -- each 7 s of workers and its frames, none ever walked into)
    if (car_.placed && car_.on) return;
    if (!caves_.empty()) {
        if (caveInside_) return;   // (never pulled out from under you)
        caveUnload();
    }
    caveLoad_ = std::make_shared<CaveLoad>();
    caveLoad_->site = nearest;
    std::printf("  caves    site %d (%.0f m off): growing it\n", nearest, d);
}

// ITS STEPS (see CaveLoad) -- false while it is still coming in
// (CAVES 2 -- user 2026-10-28: "when I teleport to a cave, it takes a second to generate"): a load already on its way is
// finished first -- its workers hold the copy it was given
void ForestApp::caveGrowNow(int site) {
    if (site < 0 || site >= int(caveSites_.size()) || site == caveLiveSite_) return;
    if (caveLoad_) caveLoadStep(/*wait=*/true);
    if (site == caveLiveSite_) return;
    if (!caves_.empty()) caveUnload();
    caveLoad_ = std::make_shared<CaveLoad>();
    caveLoad_->site = site;
    caveLoadStep(/*wait=*/true);
}

bool ForestApp::caveLoadStep(bool wait) {
    CaveLoad &L = *caveLoad_;
    const CaveSiteRec site = caveSites_[size_t(L.site)];
    const auto f0 = std::chrono::steady_clock::now();
    auto spent = [&]() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count(); };
    // (A CAVE RIGHT BY YOU -- a /tp to it, a walk out of a near one -- takes four times the share: user 2026-10-27, "when
    //  teleporting to a cave, its the last thing to load in by alot". One far off keeps the light one: you are not there)
    const double nearPx = double(player_.pos.x) + (clip_.ok ? clip_.originX : 0.0), nearPz = double(player_.pos.z) + (clip_.ok ? clip_.originZ : 0.0);
    // (...ON FOOT -- user 2026-10-30, a flight over the map: flying over a mouth, the near share's 40-90 ms frames were the
    //  flight's hitches; arriving at a cave, a /tp or a walk, is on foot)
    const double stepMs = std::hypot(site.x - nearPx, site.z - nearPz) < kCaveNearM && !player_.fly ? kCaveNearStepMs : kCaveStepMs;
    // (...and never past what the frame's streaming slice has left, once a first piece is done -- platform/framebudget.h)
    auto over = [&]() { return !wait && (spent() > stepMs || (spent() > 0.5 && spent() > gFrameBudget.left())); };
    const bool useScan = !site.scan.empty();
    ++L.calls;
    // GONE FAR WHILE IT CAME IN (a /tp, a fast flight): let go at a step of the main thread's -- never while a worker has it
    // (its future's end would wait it out here) -- the models it made so far given back, nothing of them shown yet
    if (!wait && (L.stage == 1 || L.stage >= 3)) {
        const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
        if (std::hypot(site.x - px, site.z - pz) > kCaveDropM) {
            L.waitTiles(), L.waitPlants();   // (they read the cave being let go)
            if (L.g) {
                for (const CaveLive::Plant &pl : L.g->c.plants)
                    if (pl.model >= 0) world_.releaseFlyerModel(pl.model);
                for (const CaveLive::Tile &t : L.g->c.tiles)
                    if (t.model >= 0 && !t.shared) world_.releaseFlyerModel(t.model);
            }
            std::printf("  caves    site %d let go on its way in (you went far)\n", L.site);
            caveLoad_.reset();
            return true;
        }
    }
    auto ended = [&](int st) {
        L.stageMs[st] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - L.t0).count();
    };
    // 0. ITS SHAPE, on a worker: the noise-laid cave (cavegen.h's Net) on the site's own seed; V2_CAVE_FIRST=1 the
    //    hand-laid first cave there; the scan placed (V2_CAVE_SCAN)
    if (L.stage == 0) {
        // A KIT CAVE (V2_CAVE_KIT): the kit in first; then its layout under the hill's coarse copy, and its way in the shape
        const bool kitOn = caveKit_ && !useScan && !std::getenv("V2_CAVE_FIRST");
        if (kitOn && !caveKitStep(wait)) return false;
        if (kitOn && caveKit_ && !L.kit && !L.shapeF.valid()) {
            L.t0 = std::chrono::steady_clock::now();
            constexpr int kHalf = 1300;   // (130 m every way round the mouth)
            L.cgn = 2 * kHalf / CaveLoad::kCoarse + 1;
            const int64_t mci = int64_t(std::floor(site.x / VOXEL_M)), mcj = int64_t(std::floor(site.z / VOXEL_M));
            L.cgx0 = mci - kHalf, L.cgz0 = mcj - kHalf;
            L.coarse.resize(size_t(L.cgn) * size_t(L.cgn));
            for (int b = 0; b < L.cgn; ++b)
                for (int a = 0; a < L.cgn; ++a)
                    L.coarse[size_t(b) * size_t(L.cgn) + size_t(a)] =
                        clip_.groundTopVox(L.cgx0 + int64_t(a) * CaveLoad::kCoarse, L.cgz0 + int64_t(b) * CaveLoad::kCoarse);
            const RockTiles::View rocks = clip_.rocksOverColumns(mci, mcj, mci + 1, mcj + 1);
            const int mouthTop = clip_.groundTopVoxRock(mci, mcj, rocks);
            const CaveLoad *lp = &L;
            auto top = [lp](int64_t ci, int64_t cj) { return lp->coarseTop(ci, cj); };
            const int span = (L.cgn - 1) * CaveLoad::kCoarse;
            if (mouthTop != INT_MIN && cave::kitLayout(site.seed, site.x, site.z, site.ux, site.uz, mouthTop, top, L.cgx0, L.cgz0, span, span, &L.K)) {
                L.kit = true;
                L.shape = cave::kitMouthShape(L.K, site.x, site.z, site.ux, site.uz, mouthTop);
                // /tp cave in: the last room laid (else the last piece), on its floor
                const cave::KitPlace *best = &L.K.cells.back();
                for (const cave::KitPlace &c : L.K.cells)
                    if (c.kind == cave::kKitRoomEnd || c.kind == cave::kKitRoomThrough || c.kind == cave::kKitRoomTee) best = &c;
                const double cx = (double(L.K.gx0) + best->cx * cave::kKitCell + cave::kKitCell / 2) * VOXEL_M - site.x;
                const double cz = (double(L.K.gz0) + best->cz * cave::kKitCell + cave::kKitCell / 2) * VOXEL_M - site.z;
                L.shape.tpU = float(cx * site.ux + cz * site.uz), L.shape.tpV = float(cx * -site.uz + cz * site.ux);
                L.shape.tpFloor = float(best->bottom + cave::kKitFloor - mouthTop) * VOXEL_M;
                if (std::getenv("V2_CAVE_KIT_LOG")) {   // (each piece's top against the REAL ground over every column of it)
                    int worst = INT_MAX, bad = 0;
                    for (const cave::KitPlace &c : L.K.cells) {
                        const int topV = c.bottom + cave::kitH(c.kind);
                        int w = INT_MAX;
                        for (int b = 0; b < cave::kKitCell; ++b)
                            for (int a = 0; a < cave::kKitCell; ++a) {
                                const int T = clip_.groundTopVox(L.K.gx0 + int64_t(c.cx) * cave::kKitCell + a, L.K.gz0 + int64_t(c.cz) * cave::kKitCell + b);
                                w = std::min(w, T == INT_MIN ? -9999 : T - topV);
                            }
                        worst = std::min(worst, w), bad += w < 0;
                        if (w < 10) std::printf("  caves    kit cover: piece %s at %d %d, %.1f m of hill over it at the least%c", cave::kitName(c.kind), c.cx, c.cz, w * 0.1, 10);
                    }
                    std::printf("  caves    kit cover: the least over any piece %.1f m; %d pieces OUT of the hill%c", worst * 0.1, bad, 10);
                }
                std::string kinds;
                for (const cave::KitPlace &c : L.K.cells) kinds += std::string(kinds.empty() ? "" : ", ") + cave::kitName(c.kind);
                std::printf("  caves    site %d laid from the kit: %zu pieces (%s), the first %.1f m under the mouth%c", L.site,
                            L.K.cells.size(), kinds.c_str(), double(mouthTop - L.K.floor0) * VOXEL_M, 10);
                if (std::getenv("V2_CAVE_KIT_LOG")) {
                    const cave::KitPlace &c0 = L.K.cells.front();
                    std::printf("  caves    kit: way in (%.3f %.3f), in from side %d; opening %.1f %.1f (%.1f %.1f off the mouth); first piece %s rot %d; "
                                "the way in's tube ends u %.1f v %.1f floor %.1f%c", site.ux, site.uz, L.K.inDir, L.K.openX, L.K.openZ,
                                L.K.openX - site.x, L.K.openZ - site.z, cave::kitName(c0.kind), c0.rot, L.shape.tubes.front().ub,
                                L.shape.tubes.front().vb, L.shape.tubes.front().fb, 10);
                }
            } else {
                std::printf("  caves    site %d: no kit layout fits its hill -- grown as before%c", L.site, 10);
            }
        }
        if (!L.kit && !L.shapeF.valid()) {
            L.t0 = std::chrono::steady_clock::now();
            const bool first = std::getenv("V2_CAVE_FIRST") != nullptr;
            // THE FIELD'S OWN SHAPES ONLY ON ASKING (user 2026-11-03: "the caves just seem to go downwards. vs the
            // tunneling system of before ... a tunnel that progressively goes deeper into the ground" -> "Long spiral"):
            // the field's caverns stood up to 54 m tall, so a field site now grows the noise cave -- noiseShape's spiral --
            // on its own seed; the field still finds where the entrances are (caveFieldScan). V2_CAVE_FIELD_SHAPE=1: the
            // field's caves, as 11-02
            const bool fieldShapes = std::getenv("V2_CAVE_FIELD_SHAPE") != nullptr;
            std::shared_ptr<const CaveShared> sh = caveShared_;
            L.shapeF = std::async(std::launch::async, [site, first, useScan, fieldShapes, sh]() {
                if (useScan) {
                    cave::ScanPlace place;
                    place.scan = &sh->scan;
                    place.u0 = site.u0, place.yfloor = site.yfloor, place.scale = site.scale, place.ex = site.ex, place.ey = site.ey,
                    place.rot180 = site.rot;
                    return cave::scanShape(place, site.scale);
                }
                if (site.field && fieldShapes) return cave::fieldShape();   // (CAVES 2: its box filled from the field in caveGrow)
                return first ? cave::firstShape() : cave::noiseShape(site.seed);
            });
        }
        if (!L.kit) {
            if (!wait && L.shapeF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
            L.shape = L.shapeF.get();
        }
        cave::frameRect(site.x, site.z, site.ux, site.uz, L.shape, &L.bi0, &L.bj0, &L.bw, &L.bd);
        L.top.assign(size_t(L.bw) * size_t(L.bd), INT_MIN);
        L.look.assign(size_t(L.bw) * size_t(L.bd), 0);
        L.stage = 1, L.row = 0;
        ended(0);
    }
    // 1. THE GROUND OVER ITS FRAME, as the walk and the drawn ground have it (ClipGround: the main thread's), a few rows a
    //    frame -- the copy the worker builds on
    if (L.stage == 1) {
        while (L.row < L.bd) {
            if (over()) return false;
            const int r1 = std::min(L.bd, L.row + 16);
            if (!L.view) {   // (the whole frame's, once -- see CaveLoad::view)
                L.view = std::make_shared<DemTiles::View>(clip_.viewWorld(double(L.bi0) * VOXEL_M - 2.0, double(L.bj0) * VOXEL_M - 2.0,
                                                                          double(L.bi0 + L.bw) * VOXEL_M + 2.0,
                                                                          double(L.bj0 + L.bd) * VOXEL_M + 2.0));
                L.rocks = std::make_shared<RockTiles::View>(clip_.rocksOverColumns(L.bi0, L.bj0, L.bi0 + L.bw, L.bj0 + L.bd));
                if (over()) return false;   // (the views were this frame's share)
            }
            const DemTiles::View &view = *L.view;
            const RockTiles::View &rocks = *L.rocks;
            for (int j = L.row; j < r1; ++j)
                for (int i = 0; i < L.bw; ++i) {
                    const size_t k = size_t(j) * size_t(L.bw) + size_t(i);
                    L.top[k] = clip_.groundTopVoxRock(L.bi0 + i, L.bj0 + j, rocks);   // (its outcrops too, near you or not)
                    const uint32_t t = clip_.groundTexel(L.bi0 + i, L.bj0 + j, view);
                    const uint32_t fam = (t >> 19) & 7u, photo = (t >> 29) & 7u;
                    const int bucket = fam == ClipGround::Rock ? 0 : (fam == ClipGround::Grass || fam == ClipGround::Moss) ? 2 : 1;
                    L.look[k] = bucket * 8 + int(photo);
                }
            L.row = r1;
        }
        L.view.reset(), L.rocks.reset();
        L.stage = 2;
        ended(1);
    }
    // 2. GROWN, on a worker
    if (L.stage == 2) {
        if (!L.growF.valid()) {
            // (L itself is read there: it lives till this future is had -- a load is never let go while it grows)
            std::shared_ptr<const CaveShared> sh = caveShared_;
            const CaveLoad *lp = &L;
            L.growF = std::async(std::launch::async, [site, lp, sh]() { return caveGrow(site, *lp, *sh); });
        }
        if (!wait && L.growF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        { const auto tq0_ = std::chrono::steady_clock::now(); L.g = L.growF.get(); const double tqm_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tq0_).count(); if (tqm_ > 20.0) { std::printf("slow: cave growF.get %.0f ms", tqm_); std::puts(""); } }
        if (!L.g || !L.g->ok) {
            std::printf("  caves    site %d did not build (no ground there?) -- left\n", L.site);
            caveSites_[size_t(L.site)].x = 1e12;   // (never asked again)
            caveLoad_.reset();
            return true;
        }
        // ...AND IF YOU WENT AWAY WHILE IT GREW: let go
        const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
        if (!wait && std::hypot(site.x - px, site.z - pz) > kCaveDropM) {
            caveLoad_.reset();
            return true;
        }
        L.stage = 3, L.next = 0;
        ended(2);
    }
    CaveLive &c = L.g->c;
    // (ONE ROUND TRIP A FRAME, not one a model: out of a batch addFlyerModel builds each structure with a wait on the device
    //  and sends the whole material buffer -- a table a model -- ~47 ms a model once the game is up, and a cave is hundreds
    //  of them. World::beginFlyerBatch records the structures and holds the materials to one drain and one upload at the
    //  end of this frame's share)
    //  NEVER A MESH REPLACED INSIDE ONE (user 2026-10-27: the streamed caves "still black" -- speckled every voxel): the
    //  batch queues the model's structure for its compaction drain, replaceFlyerMesh moved that structure out and retired
    //  its triangles, and the drain wrote the compacted OLD structure back over the new one -- drawn off triangles the pool
    //  had already handed on. So a tile's model goes in in the batch and its own mesh only once the batch is closed
    struct FlyerBatch {
        World &w;
        bool on = false;
        explicit FlyerBatch(World &world) : w(world) {}
        void begin() { if (!on) w.beginFlyerBatch(), on = true; }
        void end() { if (on) w.endFlyerBatch(), on = false; }
        ~FlyerBatch() { end(); }
    } flyerBatch(world_);
    // 3. ITS PLANTS' MODELS -- each its own swaying piece, the glow colours to their emitters while they load (the worms'
    //    green and the warm caps', the berries' -- the night eyes', the sparks'), the amethyst's tips and its polish
    if (L.stage == 3) {
        // THE AMETHYST POLISHED (user 2026-10-27, offered see-through glass three ways -- the overlay's shook and dropped
        // out under frame generation -- chose "Polished crystal"): the crystals' three colours minted entries of their own,
        // kept from every other model (setNoShare) and made smooth and bright-sheened (World::setMaterialGlass: opaque,
        // roughness 0.05, F0 0.08 -- quartz's is ~0.045, a little more so the cave's lights catch in it), sent to them while
        // the crystals load (below) -- once, off the first cave's palette. The geode's lining in the rock keeps entries of
        // its own: the same colours, a stone's surface
        // (THE FIRST CAVE'S TEMPLATES IN ONE FLYER BATCH -- user 2026-10-30, the flight's hitches: the tiles' and the
        //  plants' templates went in out of a batch, a device wait and a material upload each, ~440 ms of one frame)
        const bool firstTemplates = caveTileBase_ < 0 || cavePlantBase_ < 0;   // (once a game: every later step skips this)
        if (firstTemplates) flyerBatch.begin();
        caveEnsureMaterials(c.pal);
        const size_t forcedWas = world_.forcedColour_.size();
        world_.forceModelColour(cave::kGlowWormRgb[0], cave::kGlowWormRgb[1], cave::kGlowWormRgb[2], world_.behaviourMtl(4));
        world_.forceModelColour(cave::kGlowCapRgb[0], cave::kGlowCapRgb[1], cave::kGlowCapRgb[2], world_.behaviourMtl(0));
        world_.forceModelColour(cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], world_.behaviourMtl(0));
        if (caveAmethystMtl_)
            world_.forceModelColour(cave::kAmethystGlowRgb[0], cave::kAmethystGlowRgb[1], cave::kAmethystGlowRgb[2], caveAmethystMtl_);
        if (caveDiamondMtl_)
            world_.forceModelColour(cave::kDiamondGlowRgb[0], cave::kDiamondGlowRgb[1], cave::kDiamondGlowRgb[2], caveDiamondMtl_);
        {
            const uint8_t entries[6] = {cave::kAmethystDark, cave::kAmethyst, cave::kAmethystLight,
                                        cave::kDiamond, cave::kDiamondLight, cave::kDiamond};   // (the gems: the last a repeat, unused)
            for (int k = 0; k < 6; ++k)
                if (caveShared_->crystalMtl[k]) {
                    const auto &col = c.pal[size_t(entries[k]) - 1];
                    world_.forceModelColour(col[0], col[1], col[2], caveShared_->crystalMtl[k]);
                }
        }
        // THE PLANTS AS THE TILES (2026-10-28, "make the caves generate like the rest of the world"): CLONES of one template
        // holding every entry of the cave's palette under these same forced colours -- each plant meshed on a worker
        // (toWorldWhole + meshAsset, addFlyerModel's own two steps), put in here with its structure only recorded. A model
        // loaded per plant was ~0.25 ms of the main thread each and a device wait for the batch
        if (cavePlantBase_ < 0) {
            VoxModel m;
            m.sx = 255, m.sy = 1, m.sz = 1;
            m.pal = c.pal;
            m.m.resize(255);
            for (int e = 0; e < 255; ++e) m.m[size_t(e)] = uint8_t(e + 1);
            int sx = 0, sy = 0, sz = 0;
            cavePlantBase_ = world_.addFlyerModel(m, "cave plant template", &sx, &sy, &sz, /*keepVoxels=*/false, /*matchTol=*/0);
        }
        if (firstTemplates) {
            flyerBatch.end();
            world_.assignModelTables();
        }
        world_.forcedColour_.resize(forcedWas);
        // (COPIED, never pointed at: the table lives in World's flyers_, and every clone below grows that vector -- a
        //  pointer into it dangled once it moved, user 2026-10-28: "when I teleported to a cave my game crashed")
        const std::vector<uint8_t> *plantIdsP = cavePlantBase_ >= 0 ? world_.flyerEntryIds(cavePlantBase_) : nullptr;
        const std::vector<uint8_t> plantIdsCopy = plantIdsP ? *plantIdsP : std::vector<uint8_t>{};
        const std::vector<uint8_t> *plantIds = plantIdsP ? &plantIdsCopy : nullptr;
        if (!plantIds) {
            std::printf("  caves    WARNING: the plants' template did not load -- no plants\n");
            for (CaveLive::Plant &pl : c.plants) pl.gone = true;
            L.next = int(c.plants.size());
        }
        if (L.plantWork.empty() && plantIds && !c.plants.empty()) {
            L.plantOut.assign(c.plants.size(), {});
            L.plantDone.reset(new std::atomic<uint8_t>[c.plants.size()]);
            for (size_t i = 0; i < c.plants.size(); ++i) L.plantDone[i] = 0;
            auto next = std::make_shared<std::atomic<int>>(0);
            const unsigned nt = std::max(2u, std::thread::hardware_concurrency() - 1u);
            CaveLoad *lp = &L;
            const std::vector<uint8_t> ids = *plantIds;
            const int nP = int(c.plants.size());
            for (unsigned w = 0; w < nt; ++w)
                L.plantWork.push_back(std::async(std::launch::async, [lp, next, ids, nP]() {
                    for (int k; (k = (*next)++) < nP;) {
                        const VoxAsset a = toWorldWhole(lp->g->plantModels[size_t(k)]);
                        CaveLoad::TileOut &out = lp->plantOut[size_t(k)];
                        out.y0 = a.sx, out.h = a.sy, out.d = a.sz;   // (its dims: x, up, depth)
                        if (a.sx > 0) out.mesh = meshAsset(a, ids, VOXEL_M);
                        lp->plantDone[size_t(k)].store(1, std::memory_order_release);
                    }
                }));
        }
        int clones = 0;   // (this frame's -- World::kLooseBuildsPerFrame, the loose ring's)
        for (; L.next < int(c.plants.size()); ++L.next) {
            if (!wait && L.plantDone[size_t(L.next)].load(std::memory_order_acquire) == 0) break;
            if (wait) while (L.plantDone[size_t(L.next)].load(std::memory_order_acquire) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (over() && L.next > 0) break;
            if (clones >= World::kLooseBuildsPerFrame) {
                if (!wait) break;
                world_.loadSyncPoint(), clones = 0;   // (the load's: run what is recorded before the ring comes round)
            }
            CaveLive::Plant &pl = c.plants[size_t(L.next)];
            CaveLoad::TileOut &out = L.plantOut[size_t(L.next)];
            const auto a0 = std::chrono::steady_clock::now();
            pl.model = out.mesh.triCount() > 0 ? world_.cloneFlyerMesh(cavePlantBase_, out.mesh, out.y0, out.h, out.d) : -1;
            clones += pl.model >= 0;
            out.mesh = VoxMesh{};
            const double am = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a0).count();
            L.plantMs += am, L.worstMs = std::max(L.worstMs, am);
            if (pl.model < 0) {
                pl.gone = true;
                continue;
            }
            pl.sx = out.y0, pl.sy = out.h, pl.sz = out.d;
            pl.ids = *plantIds;
        }
        if (L.next < int(c.plants.size())) return false;
        L.waitPlants();
        L.plantWork.clear();
        world_.requestTlasRebuild();
        std::vector<VoxModel>().swap(L.g->plantModels);
        L.stage = 4, L.next = 0;
        ended(3);
    }
    // 4. ITS TILES (CaveLive::tiles): kCaveTile x kCaveTile columns each, the rows they hold. MESHED ON EVERY CORE and
    //    put in as CLONES of one template model (World::cloneFlyerMesh: its colour table, the structure only recorded --
    //    user 2026-10-28, "make the caves generate like the rest of the world"): a model loaded per tile in a flyer
    //    batch was a device wait every frame and the tile meshed twice; 3.7 s of a teleport's 9
    if (L.stage == 4) {
        // ITS WALK CUT ON A WORKER WHILE THE TILES COME IN (2026-11-12, earth.bat: setWalkCut's ~680k columns were 74-92
        // ms of stage 5's one frame) -- from the cut as it stands now; stage 5 takes it if nothing has changed the cut since
        if (!L.walkF.valid() && L.g) {
            L.walkBase = clip_.walkCutBase();
            std::shared_ptr<CaveGrown> gp = L.g;
            const auto base = L.walkBase;
            const int topVox = c.baseVox;
            L.walkF = std::async(std::launch::async, [gp, base, topVox]() { return ClipGround::buildWalkCut(base, gp->owned, topVox); });
        }
        caveEnsureMaterials(c.pal);
        // (copied -- see the plants': the clones below grow World's flyers_ under any pointer into it)
        const std::vector<uint8_t> *baseIdsP = caveTileBase_ >= 0 ? world_.flyerEntryIds(caveTileBase_) : nullptr;
        const std::vector<uint8_t> baseIdsCopy = baseIdsP ? *baseIdsP : std::vector<uint8_t>{};
        const std::vector<uint8_t> *baseIds = baseIdsP ? &baseIdsCopy : nullptr;
        if (L.tileWork.empty() && baseIds) {
            const int nT = int(c.tiles.size());
            L.tileOut.assign(size_t(nT), {});
            L.tileDone.reset(new std::atomic<uint8_t>[size_t(nT)]);
            for (int i = 0; i < nT; ++i) L.tileDone[size_t(i)] = 0;
            // (nearest the player first: a /tp to the cave sees its own end come in first)
            const double px = double(player_.pos.x) + clip_.originX, pz = double(player_.pos.z) + clip_.originZ;
            std::vector<std::pair<double, int>> ord;
            for (int ti = 0; ti < nT; ++ti) {
                const double tx = (double(c.ci0) + (ti % c.tilesX) * kCaveTile + 0.5 * kCaveTile) * VOXEL_M;
                const double tz = (double(c.cj0) + (ti / c.tilesX) * kCaveTile + 0.5 * kCaveTile) * VOXEL_M;
                ord.push_back({std::hypot(tx - px, tz - pz), ti});
            }
            std::sort(ord.begin(), ord.end());
            for (const auto &o : ord) L.tileOrder.push_back(o.second);
            auto next = std::make_shared<std::atomic<int>>(0);
            const unsigned nt = std::max(2u, std::thread::hardware_concurrency() - 1u);
            CaveLoad *lp = &L;
            const CaveLive *cp = &c;
            const std::vector<uint8_t> ids = *baseIds;
            for (unsigned w = 0; w < nt; ++w)
                L.tileWork.push_back(std::async(std::launch::async, [this, lp, cp, next, ids]() {
                    const CaveLive &cv = *cp;
                    const size_t plane = size_t(cv.sx) * size_t(cv.sz);
                    for (int k; (k = (*next)++) < int(lp->tileOrder.size());) {
                        const int ti = lp->tileOrder[size_t(k)];
                        if (ti < int(lp->g->tileKit.size()) && lp->g->tileKit[size_t(ti)] >= 0) {   // (the kit's: nothing to mesh)
                            lp->tileDone[size_t(ti)].store(1, std::memory_order_release);
                            continue;
                        }
                        const int x0 = (ti % cv.tilesX) * kCaveTile, z0 = (ti / cv.tilesX) * kCaveTile;
                        const int w2 = std::min(kCaveTile, cv.sx - x0), d2 = std::min(kCaveTile, cv.sz - z0);
                        int y0 = cv.sy, y1 = -1;
                        for (int y = 0; y < cv.sy; ++y)
                            for (int z = z0; z < z0 + d2; ++z) {
                                const uint8_t *row = &cv.vox[size_t(x0) + size_t(z) * size_t(cv.sx) + size_t(y) * plane];
                                for (int x = 0; x < w2; ++x)
                                    if (row[x]) {
                                        y0 = std::min(y0, y), y1 = y;
                                        break;
                                    }
                            }
                        CaveLoad::TileOut &out = lp->tileOut[size_t(ti)];
                        if (y1 >= y0) {
                            out.y0 = y0, out.h = y1 - y0 + 1;
                            out.mesh = meshCaveTile(caveTileInput(cv, x0, y0, z0, w2, out.h, d2), ids);
                        }
                        lp->tileDone[size_t(ti)].store(1, std::memory_order_release);
                    }
                }));
        }
        // ...PUT IN as they land, in the order they were asked, within the frame's share
        const bool nearTiles = stepMs == kCaveNearStepMs;
        int clones = 0;   // (this frame's -- World::kLooseBuildsPerFrame)
        while (L.next < int(L.tileOrder.size())) {
            const int ti = L.tileOrder[size_t(L.next)];
            if (!wait && L.tileDone[size_t(ti)].load(std::memory_order_acquire) == 0) break;
            if (wait) while (L.tileDone[size_t(ti)].load(std::memory_order_acquire) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (!wait && L.next > 0 && spent() > (nearTiles ? kCaveNearTileMs : stepMs)) break;
            if (clones >= World::kLooseBuildsPerFrame) {
                if (!wait) break;
                world_.loadSyncPoint(), clones = 0;
            }
            const auto a0 = std::chrono::steady_clock::now();
            CaveLoad::TileOut &out = L.tileOut[size_t(ti)];
            CaveLive::Tile &t = c.tiles[size_t(ti)];
            const int slot = t.slot;
            t = CaveLive::Tile{};
            t.slot = slot;
            t.x0 = (ti % c.tilesX) * kCaveTile, t.z0 = (ti / c.tilesX) * kCaveTile;
            t.w = std::min(kCaveTile, c.sx - t.x0), t.d = std::min(kCaveTile, c.sz - t.z0);
            t.y0 = out.y0, t.h = out.h;
            const int kref = ti < int(L.g->tileKit.size()) ? L.g->tileKit[size_t(ti)] : -1;
            if (kref >= 0 && caveKit_) {   // THE KIT'S OWN TILE, shared, turned (cavekit.h)
                const CaveKit::T &kt = caveKit_->tiles[size_t(kref & 0xFFFF)];
                if (kt.model >= 0) {
                    t.model = kt.model, t.shared = true, t.rot = kref >> 16;
                    t.y0 = L.g->tileY0[size_t(ti)], t.h = kt.h;
                    t.msx = 32, t.msy = kt.h, t.msz = 32;
                    t.ids = baseIdsCopy;
                }
            } else if (out.h > 0 && out.mesh.triCount() > 0) {
                t.model = world_.cloneFlyerMesh(caveTileBase_, out.mesh, t.w, t.h, t.d);
                clones += t.model >= 0;
                if (t.model >= 0) {
                    t.msx = t.w, t.msy = t.h, t.msz = t.d;
                    t.ids = baseIdsCopy;
                }
            }
            VoxMesh().position.swap(out.mesh.position), std::vector<uint32_t>().swap(out.mesh.index), std::vector<uint16_t>().swap(out.mesh.tri);
            // A SLOT ONLY FOR A TILE WITH SOMETHING IN IT (the deeper caves, 2026-10-27: the grid of 32-column tiles over
            // the 140 m box is ~1200, past kCaveSlots, but only ~460 hold rock -- the slot by grid place left the far end
            // undrawn): the slots handed out in order, a tile past them given back (counted, the log says)
            if (t.model >= 0 && t.slot < 0) {
                if (L.slots < kCaveSlots) t.slot = L.slots++;
                else {
                    if (!t.shared) world_.releaseFlyerModel(t.model);
                    t.model = -1, ++L.noSlot;
                }
            }
            const double am = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a0).count();
            L.tileMs += am, L.worstMs = std::max(L.worstMs, am);
            ++L.next;
        }
        ++L.tileFrames;
        if (L.next < int(L.tileOrder.size())) return false;
        L.waitTiles();
        L.tileWork.clear();
        world_.requestTlasRebuild();
        L.stage = 5;
        ended(4);
    }
    // 5. THE HILL OPENED OVER IT. THE GROUND, THREE WAYS (cavegen.h, Out): dug to the cave's bottom where it comes out (the
    //    shelter's mouth, the skylight -- the model is the ground there), a hollow under its own top everywhere else, and
    //    every owned column cut down for the walk, which stands on the cave's voxels instead
    auto lap = [t = std::chrono::steady_clock::now()](const char *what) mutable {   // (a TEST trace: the go-live's steps)
        const auto n = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(n - t).count();
        if (ms > 20.0) std::printf("slow: cave %s %.0f ms\n", what, ms), std::fflush(stdout);
        t = n;
    };
    clip_.carveColumns(L.g->dug, c.baseVox, c.ci0, c.cj0, c.ci0 + c.sx, c.cj0 + c.sz, &caveCarveUndo_);
    lap("carveColumns");
    trees_.addNoPlace(c.ci0, c.cj0, c.sx, c.sz, std::move(L.g->dugMask));   // (nothing streamed stands over the dug ground)
    lap("addNoPlace");
    if (L.walkF.valid()) {   // (stage 4's worker -- see there; the old way if the cut moved under it)
        std::shared_ptr<const ClipGround::EditMap> wm = L.walkF.get();
        if (clip_.walkCutBase() == L.walkBase && wm) clip_.setWalkCutMap(std::move(wm));
        else clip_.setWalkCut(L.g->owned, c.baseVox);
    } else {
        clip_.setWalkCut(L.g->owned, c.baseVox);   // (on only while the player is inside -- tickCaves)
    }
    lap("setWalkCut");
    if (caveSpans()) {
        std::vector<uint32_t> runs = caveSpanRuns(c, L.g->hollow);
        caveSpanAir(c, runs);   // (the coarse air map first: setHollow below bumps the version the tracer uploads it by)
        clip_.setHollow(c.ci0, c.cj0, c.sx, c.sz, std::move(runs), kCaveSpanRuns);
    } else {
        clip_.setHollow(c.ci0, c.cj0, c.sx, c.sz, std::move(L.g->hollow));
    }
    lap("setHollow");
    size_t tris = 0;
    int shown = 0;
    for (const CaveLive::Tile &t : c.tiles)
        if (t.model >= 0) tris += world_.flyerTris(t.model), ++shown;
    caves_.clear();
    lap("caves_.clear");
    caves_.push_back(std::move(c));
    lap("push_back");
    caveLiveSite_ = L.site;
    caveOriginX_ = caveOriginZ_ = 1e30;   // (published on the next tick)
    caveFloraOX_ = caveFloraOZ_ = 1e30;
    // ...AND A LOOSE BODY IN IT STANDS ON ITS ROCK (a chunk cut in the cave fell through: its window and the backstop
    // asked the column's ground, which over a cave is the hillside -- VoxelTerrain::bodyCaveTopVox)
    world_.terrain.bodyCaveTopVox = [this](int i, int j, int yVox) { return caveBodyTopVox(i, j, yVox); };
    const CaveLive &k = caves_.back();
    std::printf("  caves    the model's mesh: %zu triangles in %d tiles of %d x %d columns; %zu swaying plants\n", tris, shown,
                kCaveTile, kCaveTile, k.plants.size());
    if (L.noSlot > 0)
        std::printf("  caves    WARNING: %d tiles with rock past the %d slots -- not drawn\n", L.noSlot, kCaveSlots);
    std::printf("  caves    site %d at world %.0f %.0f (seed %d): %d x %d x %d voxels, %zu columns under it (%zu dug open), %zu lights "
                "(%.0f ms to grow, %.0f ms in all) -- /tp cave, /tp cave in\n",
                L.site, site.x, site.z, site.seed, k.sx, k.sy, k.sz, L.g->owned.size(), L.g->dug.size(), k.lights.size(), L.g->genMs,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - L.t0).count());
    ended(5);
    std::printf("  caves    ...its steps (ms from the start, %d frames): shape %.0f, the ground copied %.0f (%d x %d columns), grown "
                "%.0f, plants %.0f, tiles %.0f, opened %.0f\n", L.calls, L.stageMs[0], L.stageMs[1], L.bw, L.bd, L.stageMs[2],
                L.stageMs[3], L.stageMs[4], L.stageMs[5]);
    std::printf("  caves    ...the main thread's own: %.0f ms in the plants' models, %.0f ms in the tiles', the worst one %.1f ms\n",
                L.plantMs, L.tileMs, L.worstMs);
    std::printf("  caves    ...the tiles over %d frames: %.0f ms their batches drained, %.0f ms their seen faces meshed and put in\n",
                L.tileFrames, L.batchMs, L.trimMs);
    lap("prints");
    caveLoad_.reset();
    lap("caveLoad_.reset");
    loadCaveLife();
    lap("loadCaveLife");
    // ITS COLOUR TABLES (user 2026-10-27, the first cave streamed in: "they are black on the insdie" -- every voxel some other
    // shade): a model added after the load's top-up of World::assignModelTables (app_load.cpp, after loadCaves) keeps
    // matBase 0 and reads its entries out of the wood's table. Each of its tiles, plants and the life's models given one
    // now, before anything of it is published (the next tick)
    world_.assignModelTables();
    lap("assignModelTables");
    {
        int none = 0, all = 0;
        for (const CaveLive &cv : caves_) {
            for (const CaveLive::Tile &t : cv.tiles)
                if (t.model >= 0) ++all, none += world_.flyerMatBase(t.model) == 0u;
            for (const CaveLive::Plant &pl : cv.plants)
                if (pl.model >= 0) ++all, none += world_.flyerMatBase(pl.model) == 0u;
        }
        std::printf("  caves    its colour tables: %d of its %d models without one\n", none, all);
    }
    return true;
}

// THE LIVE CAVE OUT (caveStream: you went far from it, or nearer another): its tiles, plants and life hidden and their models
// given back (World::releaseFlyerModel -- frames later, nothing draws them by then), the ground under it as it was (the
// mouth filled, the walk's cut and the hollow gone), the trees over its dug mouth let stand again. What was dug in it is
// forgotten: grown again, it is whole
void ForestApp::caveUnload() {
    if (caves_.empty()) return;
    auto lap = [t = std::chrono::steady_clock::now()](const char *what) mutable {   // (its parts timed, 2026-11-12)
        const auto n = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(n - t).count();
        if (ms > 10.0) std::printf("slow: caveUnload -- %s %.0f ms%c", what, ms, 10), std::fflush(stdout);
        t = n;
    };
    CaveLive &c = caves_.front();
    const Vec3 away(0.0f, -1.0e4f, 0.0f), X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
    for (int ti = 0; ti < int(c.tiles.size()); ++ti) {
        CaveLive::Tile &t = c.tiles[size_t(ti)];
        if (t.meshF.valid()) t.meshF.wait();   // (a re-mesh on its worker: had, never used)
        if (t.model < 0) continue;
        if (t.slot >= 0) world_.publishProp(kCaveSlot0 + t.slot, false, t.model, t.msx, t.msy, t.msz, away, X, Y, Z, false);
        if (!t.shared) world_.releaseFlyerModel(t.model);   // (the kit's stay: every kit cave's)
    }
    for (int pi = 0; pi < int(c.plants.size()) && pi < kCaveFloraSlots; ++pi) {
        const CaveLive::Plant &pl = c.plants[size_t(pi)];
        if (pl.model < 0) continue;
        world_.publishProp(kCaveFloraSlot0 + pi, false, pl.model, pl.sx, pl.sy, pl.sz, away, X, Y, Z, false);
        world_.releaseFlyerModel(pl.model);
    }
    lap("tiles + plants");
    if (caveDropModel_ >= 0)   // (its life's slots: the bats, the mice, the drops -- the models stay, shared)
        for (int s = kCaveLifeSlot0; s < kCaveLifeSlot0 + kCaveLifeSlots; ++s)
            world_.publishProp(s, false, caveDropModel_, caveDropDims_[0], caveDropDims_[1], caveDropDims_[2], away, X, Y, Z, false);
    caveBats_.clear(), caveMice_.clear(), caveDrips_.clear(), caveFrogs_.clear();
    gCaveMiceSlot0 = 0, gCaveMiceN = 0;
    clip_.uncarveColumns(caveCarveUndo_, c.ci0, c.cj0, c.ci0 + c.sx, c.cj0 + c.sz);
    caveCarveUndo_.clear();
    lap("uncarveColumns");
    clip_.clearWalkCut();
    lap("clearWalkCut");
    clip_.setHollow(0, 0, 0, 0, {});
    lap("setHollow");
    trees_.removeNoPlace(c.ci0, c.cj0);
    if (caveGlowWas_ >= 0.0f) opt_.r.sparkGlow = caveGlowWas_, caveGlowWas_ = -1.0f;
    caveInside_ = false;
    caveHit_ = CaveHit{};
    std::printf("  caves    site %d taken out\n", caveLiveSite_);
    lap("removeNoPlace..print");
    {   // (FREED ON A WORKER -- its ~1 GB volume and the rest took 56-60 ms of this frame, 2026-11-12; nothing reads it
        //  after this, and its tiles' re-mesh futures were waited on above)
        auto dead = std::make_shared<std::vector<CaveLive>>();
        dead->swap(caves_);
        std::thread([d = std::move(dead)]() mutable { d.reset(); }).detach();
    }
    lap("caves_.clear");
    caveLiveSite_ = -1;
    world_.requestTlasRebuild();
}

// THE CAVE GROWN (a worker's: nothing of the world's but the ground copied for it) -- cave::build and all the cave is that
// the world is not: its plants as voxels, the sky's window, its lights merged, what lies round each column, its tiles
std::shared_ptr<ForestApp::CaveGrown> ForestApp::caveGrow(const CaveSiteRec &site, const CaveLoad &L, const CaveShared &shared) {
    auto G = std::make_shared<CaveGrown>();
    const std::vector<int> &snapTop = L.top, &snapLook = L.look;
    const auto t0 = std::chrono::steady_clock::now();
    auto snapAt = [&](const std::vector<int> &v, int64_t ci, int64_t cj) {   // (a column off the copy: its nearest edge's)
        const int64_t i = std::clamp<int64_t>(ci - L.bi0, 0, L.bw - 1), j = std::clamp<int64_t>(cj - L.bj0, 0, L.bd - 1);
        return v[size_t(j) * size_t(L.bw) + size_t(i)];
    };
    auto topVox = [&](int64_t ci, int64_t cj) { return snapAt(snapTop, ci, cj); };
    auto lookAt = [&](int64_t ci, int64_t cj) { return snapAt(snapLook, ci, cj); };
    cave::Out out;
    const int mouthTop = topVox(int64_t(std::floor(site.x / VOXEL_M)), int64_t(std::floor(site.z / VOXEL_M)));
    // CAVES 2: A FIELD CAVE'S BOX FILLED HERE, off the ground copied for it (fieldShape)
    cave::Shape fieldS;
    if (L.shape.fieldNet && shared.field && mouthTop != INT_MIN) {
        fieldS = L.shape;
        caveFillFieldNet(fieldS, *shared.field, site.x, site.z, site.ux, site.uz, double(mouthTop) * VOXEL_M, topVox);
    }
    const cave::Shape &shape = fieldS.fieldNet ? fieldS : L.shape;
    if (L.kit && shared.kit) {
        // A KIT CAVE: its way in grown for its hillside, the pieces set in round it (cavekit.h)
        cave::Out mouth;
        if (!cave::build(site.x, site.z, site.ux, site.uz, topVox, lookAt, shared.surface, &mouth, shape, &shared.shrooms, &shared.orb)) return G;
        const std::function<int(int64_t, int64_t)> topAny = [&](int64_t ci, int64_t cj) {
            const bool in = ci >= L.bi0 && cj >= L.bj0 && ci < L.bi0 + L.bw && cj < L.bj0 + L.bd;
            return in ? snapAt(snapTop, ci, cj) : L.coarseTop(ci, cj);
        };
        cave::kitAssemble(L.K, *shared.kit, mouth, &out, &G->tileKit, &G->tileY0, topAny);
        out.laps = mouth.laps, out.headLifted = mouth.headLifted, out.floorShaved = mouth.floorShaved, out.floorFilled = mouth.floorFilled;
        out.floorLowered = mouth.floorLowered, out.floorLoweredMax = mouth.floorLoweredMax, out.floorLoweredMouth = mouth.floorLoweredMouth;
        out.islandVox = mouth.islandVox;
        if (std::getenv("V2_CAVE_KIT_LOG")) {   // (the way in's join looked at: air along the line mouth -> opening, a metre over the floor)
            std::string line;
            for (int m = 0; m <= 26; ++m) {
                const double t = double(m) / 22.0;
                const double wx = site.x + (L.K.openX - site.x) * t, wz = site.z + (L.K.openZ - site.z) * t;
                const int x = int(std::floor(wx / VOXEL_M)) - int(out.ci0), z = int(std::floor(wz / VOXEL_M)) - int(out.cj0);
                char ch = '?';
                if (x >= 0 && z >= 0 && x < out.sx && z < out.sz) {
                    int air = 0, first = -1;
                    for (int y = 0; y < out.sy; ++y) {
                        const bool w = out.walk[size_t(x) + size_t(z) * size_t(out.sx) + size_t(y) * size_t(out.sx) * size_t(out.sz)] != 0;
                        if (!w && y > 0 && out.walk[size_t(x) + size_t(z) * size_t(out.sx) + size_t(y - 1) * size_t(out.sx) * size_t(out.sz)] && first < 0) first = y;
                        air += !w;
                    }
                    (void)air;
                    char b2[32];
                    std::snprintf(b2, sizeof b2, " %.1f", first < 0 ? -99.0 : double(out.baseVox + first - L.K.floor0) * VOXEL_M);
                    line += b2;
                    continue;
                }
                line += " ?";
                (void)ch;
            }
            std::printf("  caves    kit join: lowest floor (m over the first piece's) along mouth -> opening, every %.1f m:%s%c",
                        std::hypot(L.K.openX - site.x, L.K.openZ - site.z) / 22.0, line.c_str(), 10);
        }
    } else if (!cave::build(site.x, site.z, site.ux, site.uz, topVox, lookAt, shared.surface, &out, shape, &shared.shrooms, &shared.orb)) {
        return G;
    }
    G->genMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  caves    grown: %.0f m3 of air, %ld voxels of it lifted for headroom (2.6 m over every floor)%c",
                double(out.carved) * 0.001, out.headLifted, 10);
    std::printf("  caves    deposits: %ld coal, %ld iron, %ld amethyst geodes, %ld gold veins (past 30 m down), %ld diamond geodes (past 55 m)%c",
                out.coal, out.iron, out.amethyst, out.gold, out.diamonds, 10);
    std::printf("  caves    dug columns short of their ground: %ld (up to %.1f m)%c", out.dugShort, double(out.dugShortMax) * 0.1, 10);
    std::printf("  caves    the floors smoothed: %ld voxels shaved off, %ld filled in%c", out.floorShaved, out.floorFilled, 10);
    std::printf("  caves    its growing, ms a step: %s%c", out.laps.c_str(), 10);
    std::printf("  caves    the roof sealed under the hill past the mouth: %ld columns' floors lowered (up to %.1f m; %.1f m at the doorway's front)%c",
                out.floorLowered, double(out.floorLoweredMax) * 0.1, double(out.floorLoweredMouth) * 0.1, 10);
    std::printf("  caves    floating rock taken out: %ld voxels held up by nothing%c", out.islandVox, 10);
    if (shape.net.on)
        std::printf("  caves    its noise: %.0f m3 reached of the box, %.0f m3 cut off; its heart %.0f m in, its floor %.0f m under the mouth%c",
                    double(shape.net.kept) * 0.125, double(shape.net.dropped) * 0.125, double(shape.tpU), double(-shape.tpFloor), 10);
    CaveLive &c = G->c;
    // ...EVERY PLANT ITS OWN MODEL (cave::Out::flora -- see tickCaveFlora): its voxels in their own box, the cave's
    // palette; its middle at rest and the point it swings about
    int webN = 0;
    // (THE RARE ONES FIRST: past kCaveFloraSlots a plant is left out -- and the crystals, laid last, were all of them in the
    //  twice-as-deep cave, 2026-10-28: "0 amethyst lights". Crystals, webs, mushrooms and blossoms take their slots before
    //  the vines and ferns, which share what is left)
    std::vector<size_t> floraOrder(out.flora.size());
    for (size_t i = 0; i < floraOrder.size(); ++i) floraOrder[i] = i;
    auto rank = [&](size_t i) {
        const uint8_t k = out.flora[i].kind;
        return k == cave::Out::kFloraCrystal ? 0 : k == cave::Out::kFloraWeb ? 1 : k == cave::Out::kFloraShroom ? 2
             : k == cave::Out::kFloraBlossom ? 3 : 4;
    };
    std::stable_sort(floraOrder.begin(), floraOrder.end(), [&](size_t a, size_t b) { return rank(a) < rank(b); });
    for (const size_t fi : floraOrder) {
        const cave::Out::Flora &f0 = out.flora[fi];
        if (int(c.plants.size()) >= kCaveFloraSlots) break;
        // A SPIDER WEB IN PIECES (user 2026-10-27: "you have the spider web swaying as one chunk but it should be seperated
        // into multiple chunks like the pine forest web" -- TreeStream's web kit): its sheet cut into kWebPatch-voxel
        // patches across and down, each a plant of its own that billows on its own phase from the web's one top edge;
        // a blow anywhere on it still takes the whole web (caveDig, by Plant::web)
        std::vector<cave::Out::Flora> parts;
        int wx0 = 1 << 30, wy0 = 1 << 30, wy1 = -(1 << 30), wz0 = 1 << 30, wx1 = -(1 << 30), wz1 = -(1 << 30);
        if (f0.kind == cave::Out::kFloraWeb) {
            for (const auto &cc : f0.cells)
                wx0 = std::min(wx0, cc[0]), wx1 = std::max(wx1, cc[0]), wz0 = std::min(wz0, cc[2]), wz1 = std::max(wz1, cc[2]),
                wy0 = std::min(wy0, cc[1]), wy1 = std::max(wy1, cc[1]);
            const bool thinX = (wx1 - wx0) <= (wz1 - wz0);
            constexpr int kWebPatch = 4;
            std::map<std::pair<int, int>, size_t> at;
            for (const auto &cc : f0.cells) {
                const int across = thinX ? cc[2] : cc[0];
                const std::pair<int, int> key{across / kWebPatch, cc[1] / kWebPatch};
                auto it = at.find(key);
                if (it == at.end()) {
                    cave::Out::Flora pf = f0;
                    pf.cells.clear();
                    it = at.emplace(key, parts.size()).first;
                    parts.push_back(std::move(pf));
                }
                parts[it->second].cells.push_back(cc);
            }
        } else {
            parts.push_back(f0);
        }
        const int webId = f0.kind == cave::Out::kFloraWeb ? webN++ : -1;
        const bool webThinX = (wx1 - wx0) <= (wz1 - wz0);
        const int webFirst = int(c.plants.size());
    for (const cave::Out::Flora &f : parts) {
        if (int(c.plants.size()) >= kCaveFloraSlots) break;
        int x0 = 1 << 30, y0 = 1 << 30, z0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30), z1 = -(1 << 30);
        for (const auto &cc : f.cells)
            x0 = std::min(x0, cc[0]), x1 = std::max(x1, cc[0]), y0 = std::min(y0, cc[1]), y1 = std::max(y1, cc[1]),
            z0 = std::min(z0, cc[2]), z1 = std::max(z1, cc[2]);
        VoxModel pm;
        pm.sx = x1 - x0 + 1, pm.sy = z1 - z0 + 1, pm.sz = y1 - y0 + 1;   // (MagicaVoxel's: x, depth, up)
        pm.pal = out.model.pal;
        pm.m.assign(size_t(pm.sx) * size_t(pm.sy) * size_t(pm.sz), 0);
        for (const auto &cc : f.cells)
            pm.m[size_t(cc[0] - x0) + size_t(cc[2] - z0) * size_t(pm.sx) + size_t(cc[1] - y0) * size_t(pm.sx) * size_t(pm.sy)] = uint8_t(cc[3]);
        CaveLive::Plant pl;
        pl.kind = f.kind;
        pl.cx = (double(out.ci0 + x0) + 0.5 * double(x1 - x0 + 1)) * double(VOXEL_M);
        pl.cz = (double(out.cj0 + z0) + 0.5 * double(z1 - z0 + 1)) * double(VOXEL_M);
        pl.cy = (float(out.baseVox + y0) + 0.5f * float(y1 - y0 + 1)) * VOXEL_M;
        // (a hanger swings from its top face, a plant from its foot)
        const bool hangs = f.kind == cave::Out::kFloraVine || f.kind == cave::Out::kFloraBlossom;
        pl.px = (double(out.ci0 + f.px) + 0.5) * double(VOXEL_M), pl.pz = (double(out.cj0 + f.pz) + 0.5) * double(VOXEL_M);
        pl.py = float(out.baseVox + f.py + (hangs ? 1 : 0)) * VOXEL_M;
        // (a SPIDER WEB hangs from its top edge's middle -- the WHOLE web's, every patch -- and billows through its face
        //  from there, tickCaveFlora; each patch its own phase, a little more the further down the sheet it is)
        // ...IN PIECES, AS THE PINES' (user 2026-10-28: "spider webs are still swaying in the wind as one peice"): every
        // patch had its web's one pivot and its web's one phase (both off the web's anchor), so the sheet rocked whole.
        // Now each patch swings from its OWN top edge on its OWN phase -- loose in the middle of the sheet, near still at
        // its edges and where it hangs from (TreeStream's web: uN * vN)
        float webLoose = 1.0f;
        if (f.kind == cave::Out::kFloraWeb) {
            pl.px = (double(out.ci0) + 0.5 * double(x0 + x1 + 1)) * double(VOXEL_M);
            pl.pz = (double(out.cj0) + 0.5 * double(z0 + z1 + 1)) * double(VOXEL_M);
            pl.py = float(out.baseVox + y1 + 1) * VOXEL_M;
            pl.web = webId, pl.webThinX = webThinX;
            const float acr = webThinX ? 0.5f * float(z0 + z1) : 0.5f * float(x0 + x1);
            const float lo = webThinX ? float(wz0) : float(wx0), hi = webThinX ? float(wz1) : float(wx1);
            const float uN = std::clamp(1.0f - std::fabs(acr - 0.5f * (lo + hi)) / std::max(1.0f, 0.5f * (hi - lo)), 0.0f, 1.0f);
            const float vN = std::clamp((float(wy1) - 0.5f * float(y0 + y1)) / std::max(1.0f, float(wy1 - wy0)), 0.0f, 1.0f);
            webLoose = std::clamp(2.0f * std::sqrt(uN * vN), 0.2f, 1.0f);
        }
        // HOW FAR: a long vine a little less per metre than a short one, a fern more, a mushroom's cap a touch
        const float len = float(y1 - y0 + 1) * VOXEL_M;
        pl.swingRad = f.kind == cave::Out::kFloraVine ? std::min(0.07f, 0.05f / std::max(0.6f, std::sqrt(len)))
                    : f.kind == cave::Out::kFloraFern ? 0.07f : f.kind == cave::Out::kFloraBlossom ? 0.05f
                    : f.kind == cave::Out::kFloraCrystal ? 0.0f
                    : f.kind == cave::Out::kFloraWeb ? (0.10f + 0.08f * float((uint32_t(x0) * 2654435761u ^ uint32_t(y0) * 40503u) % 1000u) * 0.001f) * webLoose
                                                      : 0.025f;   // (a web's patch: ~10 cm at its foot, the pines' push -- each its own)
        pl.phase = f.kind == cave::Out::kFloraWeb   // (a web's patch its own: off the patch, not the web's one anchor)
                       ? float((uint32_t(x0) * 73856093u ^ uint32_t(z0) * 19349663u ^ uint32_t(y0) * 83492791u) % 6283u) * 0.001f
                       : float((uint32_t(f.px) * 73856093u ^ uint32_t(f.pz) * 19349663u ^ uint32_t(f.py) * 83492791u) % 6283u) * 0.001f;
        // ...and its voxels kept, for the tools (CaveLive::Plant)
        pl.bx0 = x0, pl.by0 = y0, pl.bz0 = z0, pl.bw = pm.sx, pl.bd = pm.sy, pl.bh = pm.sz;
        pl.m = pm.m;
        if (f.kind == cave::Out::kFloraWeb && shared.orb.sz > 0 && &f == &parts.front()) {   // (its frame, for its spider -- CaveLive::webAt)
            CaveLive::WebAt w;
            w.plant = webFirst;
            if (pm.sy == 1) w.ux = f.px == x0 ? 1 : -1;   // (a sheet across x: its u along x, out from the rock)
            else w.uz = f.pz == z0 ? 1 : -1;
            w.x = f.px, w.y = f.py - shared.orb.sz / 2, w.z = f.pz;
            c.webAt.push_back(w);
        }
        c.plants.push_back(std::move(pl));
        G->plantModels.push_back(std::move(pm));
    }
    }
    // THE GROUND'S PART (opened on the main thread, the last step): the dug columns, every owned one, the hollow, and the
    // dug mask (nothing streamed stands over the dug ground -- the first look at the 2x mouth: a boulder in the air there)
    G->dug = out.dug, G->owned = out.owned;
    {
        std::vector<uint8_t> dugMask(size_t(out.sx) * size_t(out.sz), 0);
        for (const auto &cc : out.dug) {
            const int64_t x = cc.first - out.ci0, z = cc.second - out.cj0;
            if (x >= 0 && z >= 0 && x < out.sx && z < out.sz) dugMask[size_t(x) + size_t(z) * size_t(out.sx)] = 1;
        }
        c.dugMask = dugMask;
        // (...and where the rocky mouth's boulders and flagstones stand -- no streamed tree or shrub through them; the
        //  cave's own dug mask stays the dug columns only)
        for (const auto &cc : out.rocky) {
            const int64_t x = cc.first - out.ci0, z = cc.second - out.cj0;
            if (x >= 0 && z >= 0 && x < out.sx && z < out.sz) dugMask[size_t(x) + size_t(z) * size_t(out.sx)] = 1;
        }
        std::printf("  caves    the rocky mouth: %ld boulders, %ld voxels with the flagstones, over %zu columns (%ld left out, floating)\n",
                    out.mouthBoulders, out.mouthRock, out.rocky.size(), out.mouthLoose);
        G->dugMask = std::move(dugMask);
    }
    c.hollow = out.hollow;
    G->hollow = std::move(out.hollow);
    c.sx = out.sx, c.sy = out.sy, c.sz = out.sz;
    c.vox = std::move(out.model.m), c.pal = out.model.pal;
    c.ci0 = out.ci0, c.cj0 = out.cj0;
    c.baseVox = out.baseVox;
    c.walk = std::move(out.walk);
    c.colTop = std::move(out.colTop);
    c.surf = std::move(out.surf);
    c.lights = std::move(out.lights);
    c.mouthX = site.x, c.mouthZ = site.z, c.inX = site.ux, c.inZ = site.uz;
    c.mouthTopVox = mouthTop;
    if (!site.scan.empty() || shape.net.on || L.kit) c.roomU = shape.tpU, c.roomV = shape.tpV, c.roomFloorM = shape.tpFloor;
    else c.roomU = shape.rooms.front().u - 6.0f, c.roomV = 0.0f, c.roomFloorM = shape.rooms.front().floor;   // (6 m short of the chamber's middle)
    c.roosts = std::move(out.roosts), c.runs = std::move(out.runs), c.drips = std::move(out.drips);
    c.deposits = out.deposits;
    for (int pi = 0; pi < int(c.plants.size()); ++pi) {   // (each plant voxel -> its plant: caveSwing's ray meets them)
        const CaveLive::Plant &pl = c.plants[size_t(pi)];
        for (int y = 0; y < pl.bh; ++y)
            for (int z = 0; z < pl.bd; ++z)
                for (int x = 0; x < pl.bw; ++x)
                    if (pl.m[size_t(x) + size_t(z) * size_t(pl.bw) + size_t(y) * size_t(pl.bw) * size_t(pl.bd)])
                        c.plantAt[CaveLive::plantKey(pl.bx0 + x, pl.by0 + y, pl.bz0 + z)] = pi;
    }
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
    // ...AND NEVER MORE THAN THE SLOTS HOLD (the noise cave, 2026-10-27: a bigger cave has more berried vines): the cube
    // grows a metre at a time until every light fits in publishCaveLights' kBulbSlots - 4 -- past that the nearest set
    // would change as you walk, the lights switching on and off the user asked never to see
    // ...AND THE AMETHYST LIGHTS ITS GEODE (user 2026-10-27: "Im not 100 percent sure that the purple crystals are emmitting
    // any light like the berries are off the vines. double check this" -- they were not: the tips' emitter glows only
    // itself). A light at each crystal's glowing tip, VIOLET (tint 1 -- publishCaveLights, TraceLights' bulbTintOf),
    // merged with the rest but never into an amber one: its own cubes
    c.lightTint.assign(c.lights.size(), uint8_t(0));
    {
        int tips = 0, diaTips = 0;
        for (const CaveLive::Plant &pl : c.plants) {
            if (pl.kind != cave::Out::kFloraCrystal) continue;
            double sx = 0.0, sy = 0.0, sz = 0.0;
            int n = 0;
            bool dia = false;   // (a diamond's tips light CYAN -- tint 2, TraceLights' bulbTintOf)
            for (int y = 0; y < pl.bh; ++y)
                for (int z = 0; z < pl.bd; ++z)
                    for (int x = 0; x < pl.bw; ++x) {
                        const uint8_t pv = pl.m[size_t(x) + size_t(z) * size_t(pl.bw) + size_t(y) * size_t(pl.bw) * size_t(pl.bd)];
                        if (pv == cave::kAmethystTip || pv == cave::kDiamondTip) sx += x + 0.5, sy += y + 0.5, sz += z + 0.5, ++n, dia = dia || pv == cave::kDiamondTip;
                    }
            if (!n) continue;
            const int X = pl.bx0 + int(sx / n), Y = pl.by0 + int(sy / n), Z = pl.bz0 + int(sz / n);
            if (X >= 0 && Y >= 0 && Z >= 0 && X < c.sx && Y < c.sy && Z < c.sz &&
                c.vox[size_t(X) + size_t(Z) * size_t(c.sx) + size_t(Y) * size_t(c.sx) * size_t(c.sz)])
                continue;   // (a tip in the rock lights only its cracks -- the grain)
            c.lights.push_back({(double(c.ci0) + pl.bx0 + sx / n) * double(VOXEL_M), double(c.baseVox) + pl.by0 + sy / n,
                                (double(c.cj0) + pl.bz0 + sz / n) * double(VOXEL_M)});
            c.lightTint.push_back(uint8_t(dia ? 2 : 1));
            ++(dia ? diaTips : tips);
        }
        for (const auto &d : c.deposits) {   // THE DIAMOND ORE's: a cyan light a little out from its face (tint 2)
            if (d[3] != 4) continue;
            const double X = d[0] + 0.5 + 3.0 * d[4], Y = d[1] + 0.5 + 3.0 * d[5], Z = d[2] + 0.5 + 3.0 * d[6];
            c.lights.push_back({(double(c.ci0) + X) * double(VOXEL_M), double(c.baseVox) + Y, (double(c.cj0) + Z) * double(VOXEL_M)});
            c.lightTint.push_back(uint8_t(2));
            ++diaTips;
        }
        std::printf("  caves    %d amethyst lights (violet) and %d diamond lights (cyan), at the crystals' tips and the diamond ore\n", tips, diaTips);
    }
    {
        double kCellM = 5.0;
        std::map<std::array<int64_t, 4>, std::vector<std::array<double, 3>>> cell;   // (tint, cube)
        for (;; kCellM += 1.0) {
            cell.clear();
            for (size_t li = 0; li < c.lights.size(); ++li) {
                const auto &l = c.lights[li];
                cell[{int64_t(c.lightTint[li]), int64_t(std::floor(l[0] / kCellM)), int64_t(std::floor(l[1] * double(VOXEL_M) / kCellM)),
                      int64_t(std::floor(l[2] / kCellM))}]
                    .push_back(l);
            }
            if (cell.size() <= size_t(kBulbSlots) - 4 || kCellM > 40.0) break;
        }
        const size_t was = c.lights.size();
        int inRock = 0;   // (how many the middles would have buried)
        c.lights.clear();
        c.lightTint.clear();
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
            c.lightTint.push_back(uint8_t(kv.first[0]));
        }
        std::printf("  caves    %zu lights merged into %zu (one a %.0f m cube, at one of its own -- %d middles would have stood in the rock)\n",
                    was, c.lights.size(), kCellM, inRock);
        // (each diamond light's gems in sight, grown: the mark its going dark is measured against -- caveDig)
        c.lightGems.assign(c.lights.size(), {});
        for (size_t li = 0; li < c.lights.size(); ++li)
            if (c.lightTint[li] == 2)
                caveGemsInSight(c, int(std::floor(c.lights[li][0] / VOXEL_M)) - int(c.ci0), int(std::floor(c.lights[li][1])) - c.baseVox,
                                int(std::floor(c.lights[li][2] / VOXEL_M)) - int(c.cj0), &c.lightGems[li]);
    }
    for (cave::Out::Shroom &sh : out.shrooms)
        c.shrooms.push_back(CaveLive::Shroom{sh.x0, sh.z0, sh.w, sh.d, sh.y0, sh.h, std::move(sh.top), std::move(sh.vol)});
    // WHAT LIES ROUND IT (CaveLive::colKind ...): each column's kind, its model's lowest and highest voxel, and off the
    // cave the ground's own top -- what caveTileInput reads to leave out the faces nobody can see
    {
        const size_t cols = size_t(c.sx) * size_t(c.sz);
        c.colKind.assign(cols, 0), c.colLo.assign(cols, int16_t(32767)), c.colHi.assign(cols, int16_t(-1)), c.gTop.assign(cols, 0);
        for (int y = 0; y < c.sy; ++y) {
            const uint8_t *row = c.vox.data() + size_t(y) * cols;
            for (size_t i = 0; i < cols; ++i)
                if (row[i]) c.colLo[i] = std::min(c.colLo[i], int16_t(y)), c.colHi[i] = int16_t(y);
        }
        for (int z = 0; z < c.sz; ++z)
            for (int x = 0; x < c.sx; ++x) {
                const size_t i = size_t(x) + size_t(z) * size_t(c.sx);
                if (c.surf[i] != INT_MIN) {
                    c.colKind[i] = (i < c.dugMask.size() && c.dugMask[i]) ? 2 : 1;
                } else {
                    const int g = topVox(c.ci0 + x, c.cj0 + z);
                    c.gTop[i] = int16_t(std::clamp(g == INT_MIN ? -1 : g - c.baseVox, -1, 32000));
                }
            }
    }
    // THE TILES (CaveLive::tiles): kCaveTile x kCaveTile columns each, the rows they hold
    c.tilesX = (c.sx + kCaveTile - 1) / kCaveTile, c.tilesZ = (c.sz + kCaveTile - 1) / kCaveTile;
    c.tiles.clear(), c.tiles.resize(size_t(c.tilesX) * size_t(c.tilesZ));   // (resize: a tile holds a future, never copied)
    G->ok = true;
    return G;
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

// (see app_cave.inl) -- the saved feet height, under the cave's own column top by half a metre or more: the walk's cut on
// (as /tp cave in), the feet back where they were, a hair over so they settle onto the floor
bool ForestApp::caveResume() {
    if (caves_.empty() || !resumeHasY_ || resumeFly_) return false;
    const Vec3 was = player_.pos;
    player_.pos = Vec3(opt_.camX, resumeY_ + 0.05f, opt_.camZ);
    if (!caveInsideNow()) {
        player_.pos = was;
        return false;
    }
    clip_.walkCutOn = caveInside_ = true;
    player_.fly = false, player_.vy = 0.0f, player_.onGround = false;
    pos_ = player_.eyePosition();
    std::printf("  spawn    back in the cave where you left off (feet %.1f m, the hillside's top over you)\n", double(resumeY_));
    return true;
}

// ...AND IN A PLACED CABIN (user 2026-10-30: "spawn me in the cabin"): the saved feet over one of [B]'s houses -- inside its
// footprint, half a metre or more over its base -- are put back there, a hair over, so they settle onto its floor (the
// house's walls and floors are walkWorld's solids: houseSolids). It was "on the ground under him", at the tower's foot
bool ForestApp::houseResume() {
    if (houses_.empty() || houseModel_ < 0 || !clip_.ok || opt_.camGiven) return false;   // (--cam-x named a place: there)
    auto stand = [&](const Vec3 &feet, float yaw, const char *why, float pitch = 0.0f) {
        player_.pos = Vec3(feet.x, feet.y + 0.05f, feet.z);
        player_.fly = false, player_.vy = 0.0f, player_.onGround = false;
        pos_ = player_.eyePosition();
        yaw_ = yaw, pitch_ = pitch;
        // ...and HELD there until the walk has the floor (the house's solids come with its voxels -- app_capture)
        houseHoldMs_ = simMs_, houseHoldOk_ = 0;
        houseHoldWX_ = clip_.originX + double(feet.x), houseHoldWZ_ = clip_.originZ + double(feet.z), houseHoldY_ = feet.y + 0.02f;
        std::printf("  spawn    %s (feet %.1f m), facing %.0f\n", why, double(feet.y), double(yaw));
        return true;
    };
    // THE MAP'S FIRST LAUNCH ONLY (user 2026-10-30: "only spawn the player in the cabin on the first launch. then from there
    // it saves the players position"): no line of this map's own -- the newest cabin's spot, on its floor, looking out of
    // its window (findHouseSpot; the footprint's middle was the stairwell: "you spawned me through the floor")
    Vec3 feet;
    float yaw = 0.0f;
    // (...AND EVERY DEVELOPER LAUNCH since 2026-10-31 -- they start at /home, which is this cabin: see HomeSpot)
    if (!resumedHere_)
        return lookoutHouse() && cabinSpot(*lookoutHouse(), &feet, &yaw) &&
               stand(feet, yaw, opt_.playerBuild ? "in the cabin, the map's first launch" : "in the cabin -- /home");
    if (!resumeHasY_ || resumeFly_) return false;
    // ...AFTER THAT, WHERE YOU WERE -- in a cabin too (the saved feet over its footprint, half a metre or more over its
    // base): exactly there when there is floor under them, else (a stair's well, an old save) its spot
    const double wx = double(opt_.camX) + clip_.originX, wz = double(opt_.camZ) + clip_.originZ;
    for (const House &h : houses_) {
        const std::vector<uint8_t> &v = world_.flyerVoxels(houseKind(h).model);   // (its own building)
        const int hsx = houseKind(h).sx, hsy = houseKind(h).sy, hsz = houseKind(h).sz;
        if (wx < h.wx || wz < h.wz || wx > h.wx + hsx * VOXEL_M || wz > h.wz + hsz * VOXEL_M) continue;
        if (resumeY_ < h.baseY + 0.5f || resumeY_ > h.baseY + hsy * VOXEL_M) continue;
        const int lx = int((wx - h.wx) / VOXEL_M), lz = int((wz - h.wz) / VOXEL_M);
        const int ly = int(std::lround((resumeY_ - h.baseY) / VOXEL_M)) - 1;   // the voxel under the feet
        const size_t plane = size_t(hsx) * size_t(hsz);
        bool floor = false;
        for (int y = ly - 1; y <= ly + 1 && !floor; ++y)
            for (int c = -1; c <= 1 && !floor; ++c)
                for (int r = -1; r <= 1 && !floor; ++r) {
                    const int x = lx + r, z = lz + c;
                    floor = x >= 0 && z >= 0 && y >= 0 && x < hsx && z < hsz && y < hsy &&
                            v.size() == plane * size_t(hsy) && v[size_t(x) + size_t(z) * size_t(hsx) + size_t(y) * plane] != 0;
                }
        if (floor) return stand(Vec3(opt_.camX, resumeY_, opt_.camZ), opt_.yaw, "back in the cabin where you left off", opt_.pitch);
        if (cabinSpot(h, &feet, &yaw)) return stand(feet, yaw, "in the cabin, on its floor (no floor where you left off)");
    }
    return false;
}

int ForestApp::caveBodyTopVox(int i, int j, int yVox) const {
    if (caves_.empty() || !clip_.ok) return INT_MIN;
    const int64_t ci = int64_t(i) + std::llround(clip_.originX / double(VOXEL_M)), cj = int64_t(j) + std::llround(clip_.originZ / double(VOXEL_M));
    const int datumVox = int(std::lround(double(clip_.datumY) / double(VOXEL_M)));   // (World voxels = datum voxels + this)
    for (const CaveLive &c : caves_) {
        const int64_t x = ci - c.ci0, z = cj - c.cj0;
        if (x < 0 || z < 0 || x >= c.sx || z >= c.sz || c.surf[size_t(x) + size_t(z) * size_t(c.sx)] == INT_MIN) continue;
        const int y = yVox - datumVox - c.baseVox;
        if (y < 0 || y >= c.sy) return INT_MIN;   // (under or over the cave's rock: the column's ground)
        const size_t col = size_t(x) + size_t(z) * size_t(c.sx), plane = size_t(c.sx) * size_t(c.sz);
        auto solid = [&](int k) { return c.walk[col + size_t(k) * plane] != 0; };
        int t = y;
        if (solid(t)) {
            while (t + 1 < c.sy && solid(t + 1)) ++t;   // in the rock: its top (a wall stands to it)
        } else {
            while (t >= 0 && !solid(t)) --t;           // in the air: the floor under it
            if (t < 0) return INT_MIN;
        }
        return t + c.baseVox + datumVox;
    }
    return INT_MIN;
}

// THE TOP OF A CAVE'S DUG MOUTH, to the woods' animals (lifeGroundM): over a column the cave dug open (its ground cut to
// the cave's bottom, carveColumns) the top of its rock model -- the floor drawn there; NaN anywhere else
float ForestApp::caveDugTopM(float x, float z) const {
    if (caves_.empty() || !clip_.ok) return std::numeric_limits<float>::quiet_NaN();
    const int64_t ci = int64_t(std::floor((double(x) + clip_.originX) / double(VOXEL_M)));
    const int64_t cj = int64_t(std::floor((double(z) + clip_.originZ) / double(VOXEL_M)));
    for (const CaveLive &c : caves_) {
        const int64_t mx = ci - c.ci0, mz = cj - c.cj0;
        if (mx < 0 || mz < 0 || mx >= c.sx || mz >= c.sz) continue;
        const size_t col = size_t(mx) + size_t(mz) * size_t(c.sx);
        if (col >= c.dugMask.size() || !c.dugMask[col]) return std::numeric_limits<float>::quiet_NaN();
        return clip_.datumY + float(c.baseVox + c.colTop[col]) * VOXEL_M;
    }
    return std::numeric_limits<float>::quiet_NaN();
}

// A CAVE'S ROCK AT A POINT, to a dropped item (user 2026-10-27: "WHEN DROPPING a hand held item on the ground in the
// caves, it went straight through the ground"): the walk's voxels at LOCAL (x, y, z) -- Drops' wall, so a tossed item
// stops at the rock instead of flying through it into the passage under it (its floor is World::caveOrTerrainM's)
bool ForestApp::caveSolidAt(float x, float y, float z) const {
    if (caves_.empty() || !clip_.ok) return false;
    const int64_t ci = int64_t(std::floor((double(x) + clip_.originX) / double(VOXEL_M)));
    const int64_t cj = int64_t(std::floor((double(z) + clip_.originZ) / double(VOXEL_M)));
    for (const CaveLive &c : caves_) {
        const int64_t mx = ci - c.ci0, mz = cj - c.cj0;
        if (mx < 0 || mz < 0 || mx >= c.sx || mz >= c.sz || c.surf[size_t(mx) + size_t(mz) * size_t(c.sx)] == INT_MIN) continue;
        const int ky = int(std::floor((y - clip_.datumY) / VOXEL_M)) - c.baseVox;
        if (ky < 0 || ky >= c.sy) return false;
        return c.walk[size_t(mx) + size_t(mz) * size_t(c.sx) + size_t(ky) * size_t(c.sx) * size_t(c.sz)] != 0;
    }
    return false;
}

// A CAVE VOXEL OFF THE WALK: what cavegen's putSolid made solid (a crystal) taken -- else its hitbox stands in the air
template <class Cave> static void caveUnwalk(Cave &c, int x, int y, int z) {
    if (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz) return;
    const size_t i = size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz);
    if (i < c.walk.size()) c.walk[i] = 0;
}

// A CAVE MUSHROOM STILL STANDING: any of its columns' top voxels still the plant's (CaveLive::plantAt) -- a blow that
// took it, or its cap, takes them out of the map
template <class Cave, class Sh> static bool caveShroomStands(const Cave &c, const Sh &sh) {
    for (int z = 0; z < sh.d; ++z)
        for (int x = 0; x < sh.w; ++x) {
            const int t = sh.top[size_t(x) + size_t(z) * size_t(sh.w)];
            if (t > 0 && c.plantAt.count(Cave::plantKey(sh.x0 + x, sh.y0 + t - 1, sh.z0 + z))) return true;
        }
    return false;
}

void ForestApp::bodyFloorSolids(const Vec3 &centre, float reachM, std::vector<Solid> *out) const {
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // THE WOODS' MUSHROOMS, as the walk has them (App::walkWorld's mushroomsNear)
    if (trees_.ok) trees_.mushroomsNear(double(centre.x) + ox, double(centre.z) + oz, reachM, ox, oz, out);
    // ...AND A CAVE'S (caveSolids' Shroom hitboxes, round this point rather than the player)
    for (const CaveLive &c : caves_) {
        const float tx = float(double(c.ci0) * double(VOXEL_M) - ox), tz = float(double(c.cj0) * double(VOXEL_M) - oz);
        for (const CaveLive::Shroom &sh : c.shrooms) {
            Solid so;
            so.tx = tx + float(sh.x0) * VOXEL_M, so.tz = tz + float(sh.z0) * VOXEL_M;
            so.hx = 0.5f * float(sh.w) * VOXEL_M, so.hz = 0.5f * float(sh.d) * VOXEL_M;
            so.cx = so.tx + so.hx, so.cz = so.tz + so.hz;
            const float dx = std::max(0.0f, std::fabs(centre.x - so.cx) - so.hx);
            const float dz = std::max(0.0f, std::fabs(centre.z - so.cz) - so.hz);
            if (dx * dx + dz * dz > reachM * reachM) continue;
            if (!caveShroomStands(c, sh)) continue;   // (knocked down: its hitbox with it)
            so.yaw = 0;
            so.baseY = clip_.datumY + float(c.baseVox + sh.y0) * VOXEL_M;
            so.top = so.baseY + float(sh.h) * VOXEL_M;
            so.col = sh.top.data();
            so.msx = int16_t(sh.w), so.msz = int16_t(sh.d);
            // (ITS VOXELS, user 2026-10-28 "random hitboxes": a heightfield alone made the cap's whole footprint a column
            //  to the floor -- walked under its edge, you were put up on it. Now the stem and the cap where they are)
            if (!sh.vol.empty()) so.vol = sh.vol.data(), so.vsy = int16_t(sh.h);
            so.standable = true;
            so.bouncy = true;
            so.modelKind = 3;   // (the tools' soft kind, as the forest's)
            out->push_back(so);
        }
    }
    // ...AND [B]'S HOUSES, their own voxels as the walk's (user 2026-10-30: "when taking chunks out of the cabin, the chunks
    // fall and clip through"): a chip off a wall fell through the floors and the balcony to the ground 21 m under them
    if (houseModel_ >= 0) {
        for (const House &h : houses_) {
            if (!houseVol(h)) continue;
            const float hx = 0.5f * float(houseKind(h).sx) * VOXEL_M, hz = 0.5f * float(houseKind(h).sz) * VOXEL_M;
            const float cx = float(h.wx - ox) + hx, cz = float(h.wz - oz) + hz;
            const float dx = std::max(0.0f, std::fabs(centre.x - cx) - hx), dz = std::max(0.0f, std::fabs(centre.z - cz) - hz);
            if (dx * dx + dz * dz > reachM * reachM) continue;
            Solid so;
            houseSolid(h, &so);
            out->push_back(so);
        }
    }
}

bool ForestApp::caveBodyInRock(const Vec3 &feet) {
    std::vector<Solid> sol;
    caveSolids(&sol, 0.0f);
    const float hw = player_.halfWidth, lo = player_.stepUp, hi = kBodyHeightM;
    for (const Solid &s : sol)
        if (s.interior && solidBoxOverlap(s, feet.x, feet.y + lo, feet.z, feet.y + hi, hw, VOXEL_M)) return true;
    return false;
}

void ForestApp::caveKeepOut() {
    if ((caves_.empty() && houses_.empty()) || player_.fly || player_.dead) return;
    std::vector<Solid> sol;
    if (!caves_.empty()) caveSolids(&sol, 0.0f);   // (over a cave's box only: its walk voxels, Solid::interior -- and any mushroom under you)
    // ...AND [B]'S CABINS, the same (user 2026-10-30: "I keep getting stuck in the corner of the cabin on the balcony"): a
    // body that ever ends up in a cabin's voxels -- a jump's head in the eave, then let through the wall by moveAxis's
    // `stuck` and landed in the window frame -- is put at the nearest clear spot, as in a cave's rock
    houseSolids(&sol, 1.0f);
    // THE BODY'S BOX as the walls test it (Player::blockedAt): from the step-up to kBodyHeightM, its half width -- a bump
    // under the step-up is walked over, not "in the rock"
    const float hw = player_.halfWidth, lo = player_.stepUp, hi = kBodyHeightM;
    auto inRock = [&](const Vec3 &p) {
        for (const Solid &s : sol)
            if (s.interior && solidBoxOverlap(s, p.x, p.y + lo, p.z, p.y + hi, hw, VOXEL_M)) return true;
        return false;
    };
    if (sol.empty()) return;
    const Vec3 at = player_.pos;
    if (!inRock(at)) {
        caveClearPos_ = at, caveClearHave_ = true;
        return;
    }
    // THE NEAREST PLACE OUT: down first (a head in the roof), then up (feet in a ledge), then the eight ways across, and
    // across with a lift -- 5 cm a ring, out to a metre
    static const float kDirs[][3] = {{0, -1, 0}, {0, 1, 0},  {1, 0, 0},  {-1, 0, 0}, {0, 0, 1},  {0, 0, -1},
                                     {0.7071f, 0, 0.7071f}, {-0.7071f, 0, 0.7071f}, {0.7071f, 0, -0.7071f}, {-0.7071f, 0, -0.7071f},
                                     {0.7071f, 0.7071f, 0}, {-0.7071f, 0.7071f, 0}, {0, 0.7071f, 0.7071f}, {0, 0.7071f, -0.7071f}};
    for (float r = 0.05f; r <= 1.0f; r += 0.05f)
        for (const auto &d : kDirs) {
            const Vec3 p(at.x + d[0] * r, at.y + d[1] * r, at.z + d[2] * r);
            if (inRock(p)) continue;
            player_.pos = p;
            player_.vy = std::min(player_.vy, 0.0f);
            pos_ = player_.eyePosition();
            return;
        }
    if (caveClearHave_) {   // (nothing clear within a metre: back where it last was)
        player_.pos = caveClearPos_;
        player_.vy = 0.0f;
        pos_ = player_.eyePosition();
    }
}

void ForestApp::tickCaves() {
    // (its parts timed -- the earth.bat pass, 2026-11-12: "slow: tickCaves 126-160 ms" with no part named)
    auto lap = [t = std::chrono::steady_clock::now()](const char *what) mutable {
        const auto n = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(n - t).count();
        if (ms > 20.0) std::printf("slow: tickCaves -- %s %.0f ms\n", what, ms), std::fflush(stdout);
        t = n;
    };
    {
        FrameBudget::Scope job(gFrameBudget, kJobCaves);   // (platform/framebudget.h)
        caveStream();
    }
    lap("caveStream");
    if (caves_.empty()) return;
    // THE WALK'S CUT ONLY WHILE INSIDE (the 2x cave, 2026-10-26): out on the hillside over the cave the ground's own
    // top stands -- for you, the life and anything dropped there (with the cut always on, all of it fell into the hill)
    caveInside_ = caveInsideNow();
    clip_.walkCutOn = caveInside_;
    // A BIGGER STEP IN A CAVE (user 2026-10-28: "make the player be able to traverse the cave easier and smoother while
    // walking and running on the ground"): its floors are rock, lumpy where the field's noise left them -- a ledge under
    // 0.95 m is walked up, not into (Player::stepUp; 0.62 out on the ground)
    player_.stepUp = caveInside_ ? 0.95f : 0.62f;
    pumpCaveMeshes();
    lap("pumpCaveMeshes");
    tickCaveLife();
    lap("tickCaveLife");
    tickCaveFlora();
    lap("tickCaveFlora");
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // AGAIN WHEN THE ORIGIN MOVES -- AND WHENEVER A SLOT IS NOT SHOWING (the first look, 2026-10-26: the cave was never
    // drawn -- published on the first frame, before the flyer band was in the structure, World::setFlyerInstance let it
    // go, and nothing asked again)
    // (the first cave's tiles: a tile a slot from kCaveSlot0 -- one cave for now)
    bool missing = false;
    const CaveLive &c0 = caves_.front();
    for (size_t ti = 0; ti < c0.tiles.size() && !missing; ++ti)
        if (c0.tiles[ti].model >= 0 && c0.tiles[ti].slot >= 0) missing = !world_.flyerAt(kCaveSlot0 + c0.tiles[ti].slot, nullptr, nullptr);
    // (...AND AGAIN THE FRAME AFTER, at the same place: an instance's motion is its move since its LAST publish, and these
    //  tiles are published only on a change -- after a re-base each one said "it moved 4096 m" every frame after, and the
    //  cave's history was thrown away every frame. user 2026-10-30, the tower's same fault: "it should render like
    //  everything else")
    static bool settleCave = false;
    if (ox == caveOriginX_ && oz == caveOriginZ_ && !missing && !settleCave) return;
    settleCave = !(ox == caveOriginX_ && oz == caveOriginZ_) || missing;
    caveOriginX_ = ox, caveOriginZ_ = oz;
    for (int ti = 0; ti < int(c0.tiles.size()); ++ti) caveTilePublish(c0, ti);
}

// -- CAVES 2, STEP 3: THE GROUND DRAWS THE CAVE (V2_CAVE_SPANS=1 -- user 2026-11-02, "yes" to step 3) ----------------
// Each roof column's cave air, EXACTLY, as up to kCaveSpanRuns runs (lo | hi << 16 voxels over the datum): the ground
// tracer leaves those as air and draws everything round them as its own rock (TraceGround: gClip19, its cave floors and
// ceilings) -- so the model's tiles under the roof are not drawn at all. A column with more runs than that has its
// smallest rock between two of them taken as air (the count is logged). A dug mouth column keeps the one run it had:
// the arch over the doorway is still the model's
bool ForestApp::caveSpans() {
    static const bool on = std::getenv("V2_CAVE_SPANS") != nullptr;
    return on;
}

std::vector<uint32_t> ForestApp::caveSpanRuns(const CaveLive &c, const std::vector<uint32_t> &oneRun) const {
    const size_t cols = size_t(c.sx) * size_t(c.sz), plane = cols;
    std::vector<uint32_t> out(cols * size_t(kCaveSpanRuns), 0u);
    long merged = 0, runsAll = 0, colsAny = 0;
    int most = 0;
    std::vector<std::pair<int, int>> rs;
    for (size_t i = 0; i < cols; ++i) {
        uint32_t *dst = &out[i * size_t(kCaveSpanRuns)];
        if (i >= c.colKind.size() || c.colKind[i] != 1) {   // (a dug column, or off the cave: what it had)
            dst[0] = i < oneRun.size() ? oneRun[i] : 0u;
            continue;
        }
        rs.clear();
        const int lo = std::max(0, int(c.colLo[i])), hi = std::min(c.sy - 1, int(c.colHi[i]));
        int start = -1;
        for (int y = lo; y <= hi + 1; ++y) {
            const bool air = y <= hi && c.vox[i + size_t(y) * plane] == 0;
            if (air && start < 0) start = y;
            if (!air && start >= 0) rs.push_back({start, y}), start = -1;
        }
        if (rs.empty()) continue;
        ++colsAny;
        most = std::max(most, int(rs.size()));
        while (int(rs.size()) > kCaveSpanRuns) {   // (the thinnest rock between two runs taken out)
            size_t best = 1;
            for (size_t k = 2; k < rs.size(); ++k)
                if (rs[k].first - rs[k - 1].second < rs[best].first - rs[best - 1].second) best = k;
            rs[best - 1].second = rs[best].second;
            rs.erase(rs.begin() + long(best));
            ++merged;
        }
        runsAll += long(rs.size());
        for (size_t k = 0; k < rs.size(); ++k)
            dst[k] = uint32_t(c.baseVox + rs[k].first) | uint32_t(c.baseVox + rs[k].second) << 16;
    }
    std::printf("  caves    the ground draws it (V2_CAVE_SPANS): %ld roof columns, %.2f runs a column, %d at most, %ld rock gaps "
                "merged (over %d)%c", colsAny, colsAny ? double(runsAll) / double(colsAny) : 0.0, most, merged, kCaveSpanRuns, 10);
    return out;
}

// THE SPANS' COARSE AIR MAP (TraceGround's caveAirSkip): over each 8 x 8 and 64 x 64 block of the hollow's columns, the
// air EVERY column shares -- each column's runs intersected with the block's so far, the tallest band left kept. A block
// with a column of no air (rock, a dug mouth, off the cave) has none
void ForestApp::caveSpanAir(const CaveLive &c, const std::vector<uint32_t> &runs) {
    const int K = kCaveSpanRuns;
    auto blockAir = [&](int bx, int bz, int bs) -> uint32_t {
        std::vector<std::pair<uint32_t, uint32_t>> cur, next;
        bool first = true;
        for (int z = bz * bs; z < std::min(c.sz, bz * bs + bs); ++z)
            for (int x = bx * bs; x < std::min(c.sx, bx * bs + bs); ++x) {
                const size_t i = size_t(x) + size_t(z) * size_t(c.sx);
                if (i >= c.colKind.size() || c.colKind[i] != 1) return 0u;
                const uint32_t *r = &runs[i * size_t(K)];
                next.clear();
                if (first) {
                    for (int k = 0; k < K && r[k]; ++k) next.push_back({r[k] & 0xFFFFu, r[k] >> 16});
                    first = false;
                } else {
                    for (const auto &a : cur)
                        for (int k = 0; k < K && r[k]; ++k) {
                            const uint32_t lo = std::max(a.first, r[k] & 0xFFFFu), hi = std::min(a.second, r[k] >> 16);
                            if (hi > lo) next.push_back({lo, hi});
                        }
                }
                cur.swap(next);
                if (cur.empty()) return 0u;
            }
        uint32_t best = 0u, bestH = 0u;
        for (const auto &a : cur)
            if (a.second - a.first > bestH) bestH = a.second - a.first, best = a.first | a.second << 16;
        return best;
    };
    auto build = [&](int bs, std::vector<uint32_t> *out, int *w, int *d) {
        *w = (c.sx + bs - 1) / bs, *d = (c.sz + bs - 1) / bs;
        out->assign(size_t(*w) * size_t(*d), 0u);
        long any = 0;
        for (int bz = 0; bz < *d; ++bz)
            for (int bx = 0; bx < *w; ++bx) any += ((*out)[size_t(bz) * size_t(*w) + size_t(bx)] = blockAir(bx, bz, bs)) != 0u;
        return any;
    };
    const long n8 = build(8, &clip_.hollowAir8, &clip_.hollowAir8W, &clip_.hollowAir8D);
    const long n64 = build(64, &clip_.hollowAir64, &clip_.hollowAir64W, &clip_.hollowAir64D);
    std::printf("  caves    its coarse air map: %ld of %zu 8x8 blocks, %ld of %zu 64x64 blocks share an air band%c", n8,
                clip_.hollowAir8.size(), n64, clip_.hollowAir64.size(), 10);
}

bool ForestApp::caveTileUnderRoof(const CaveLive &c, const CaveLive::Tile &t) const {
    for (int z = t.z0; z < t.z0 + t.d; ++z)
        for (int x = t.x0; x < t.x0 + t.w; ++x) {
            const size_t i = size_t(x) + size_t(z) * size_t(c.sx);
            if (i >= c.colKind.size() || c.colKind[i] != 1) return false;
        }
    return true;
}

void ForestApp::caveTilePublish(const CaveLive &c, int ti) {
    const CaveLive::Tile &t = c.tiles[size_t(ti)];
    if (t.model < 0 || t.slot < 0) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const Vec3 mid(float((double(c.ci0 + t.x0) + 0.5 * t.w) * double(VOXEL_M) - ox),
                   clip_.datumY + (float(c.baseVox + t.y0) + 0.5f * float(t.h)) * VOXEL_M,
                   float((double(c.cj0 + t.z0) + 0.5 * t.d) * double(VOXEL_M) - oz));
    static const bool kHide = std::getenv("V2_CAVE_HIDE") != nullptr;   // (a measuring switch: the model's cost)
    // (caves 2 step 3: with the ground drawing the cave's rock, a tile wholly over its roof columns is drawn by the ground --
    //  only those touching the mouth's dug columns, or off the cave's own, stay the model's: the arch, the flagstones)
    if (caveSpans() && caveTileUnderRoof(c, t)) {
        world_.publishProp(kCaveSlot0 + t.slot, false, t.model, t.msx, t.msy, t.msz, Vec3(0, 0, 0), Vec3(1, 0, 0),
                           Vec3(0, 1, 0), Vec3(0, 0, 1), /*flush=*/false);
        return;
    }
    // (a kit tile turned rot quarters about its middle -- cavekit.h's kitRot: its own x to the world's +z at one quarter)
    Vec3 X(1, 0, 0), Z(0, 0, 1);
    if (t.shared) {
        if ((t.rot & 3) == 1) X = Vec3(0, 0, 1), Z = Vec3(-1, 0, 0);
        else if ((t.rot & 3) == 2) X = Vec3(-1, 0, 0), Z = Vec3(0, 0, -1);
        else if ((t.rot & 3) == 3) X = Vec3(0, 0, -1), Z = Vec3(1, 0, 0);
    }
    world_.publishProp(kCaveSlot0 + t.slot, !kHide, t.model, t.msx, t.msy, t.msz, mid, X, Vec3(0, 1, 0), Z, /*flush=*/false);
}

ForestApp::CaveTileIn ForestApp::caveTileInput(const CaveLive &c, int x0, int y0, int z0, int w, int h, int d) const {
    CaveTileIn in;
    in.w = w, in.h = h, in.d = d;
    const size_t plane = size_t(c.sx) * size_t(c.sz);
    auto vox = [&](int x, int y, int z) { return c.vox[size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane]; };
    in.vox.resize(size_t(w) * size_t(d) * size_t(h));
    for (int y = 0; y < h; ++y)
        for (int z = 0; z < d; ++z)
            for (int x = 0; x < w; ++x) in.vox[size_t(x) + size_t(z) * size_t(w) + size_t(y) * size_t(w) * size_t(d)] = vox(x0 + x, y0 + y, z0 + z);
    // WHAT COVERS A FACE: rock, or an empty cell that is buried -- the ground under the cave, the hill over a roof column,
    // a column off the cave under its own ground. The cave's air, the sky over a dug column and past the model's box: seen
    const int W = w + 2, D = d + 2;
    in.occ.assign(size_t(W) * size_t(D) * size_t(h + 2), 0);
    for (int zz = 0; zz < D; ++zz)
        for (int xx = 0; xx < W; ++xx) {
            const int X = x0 + xx - 1, Z = z0 + zz - 1;
            const bool inBox = X >= 0 && Z >= 0 && X < c.sx && Z < c.sz;
            const size_t ci = inBox ? size_t(X) + size_t(Z) * size_t(c.sx) : 0;
            for (int yy = 0; yy < h + 2; ++yy) {
                const int Y = y0 + yy - 1;
                bool o = false;
                if (!inBox) o = false;
                else if (Y < 0) o = true;
                else if (Y < c.sy && vox(X, Y, Z)) o = true;
                // (a roof column: the hill over its model -- but only UNDER that column's own ground; on a steep face the
                //  neighbour's ground can stand lower than this rock, and a face there culled as buried was a hole into
                //  the hollow by the mouth -- user 2026-10-27, "theres a chunk missing here")
                else if (c.colKind[ci] == 1) o = Y < c.colLo[ci] || (Y > c.colHi[ci] && Y < c.surf[ci] - c.baseVox);
                else if (c.colKind[ci] == 2) o = Y < c.colLo[ci];
                else o = Y < c.gTop[ci];
                in.occ[size_t(xx) + size_t(zz) * size_t(W) + size_t(yy) * size_t(W) * size_t(D)] = o ? 1 : 0;
            }
        }
    return in;
}

VoxMesh ForestApp::meshCaveTile(const CaveTileIn &in, const std::vector<uint8_t> &ids) {
    VoxMesh m;
    const float s = VOXEL_M;
    const int W = in.w + 2, D = in.d + 2;
    auto covered = [&](int x, int y, int z) { return in.occ[size_t(x + 1) + size_t(z + 1) * size_t(W) + size_t(y + 1) * size_t(W) * size_t(D)] != 0; };
    for (int y = 0; y < in.h; ++y)
        for (int z = 0; z < in.d; ++z)
            for (int x = 0; x < in.w; ++x) {
                const uint8_t v = in.vox[size_t(x) + size_t(z) * size_t(in.w) + size_t(y) * size_t(in.w) * size_t(in.d)];
                if (!v || v >= ids.size()) continue;
                const uint8_t id = ids[v];
                if (id == mat::AIR) continue;
                const float x0 = float(x) * s, x1 = x0 + s, y0 = float(y) * s, y1 = y0 + s, z0 = float(z) * s, z1 = z0 + s;
                // (wound as meshAsset's: counter-clockwise seen from outside)
                if (!covered(x, y + 1, z)) m.addQuad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, id, face::POS_Y);
                if (!covered(x, y - 1, z)) m.addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, id, face::NEG_Y);
                if (!covered(x + 1, y, z)) m.addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, id, face::POS_X);
                if (!covered(x - 1, y, z)) m.addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, id, face::NEG_X);
                if (!covered(x, y, z + 1)) m.addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, id, face::POS_Z);
                if (!covered(x, y, z - 1)) m.addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, id, face::NEG_Z);
            }
    return m;
}

void ForestApp::caveTileBuild(CaveLive &c, int ti, bool trim) {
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
    const int old = t.model, slot = t.slot;
    t = CaveLive::Tile{};
    t.slot = slot;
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
        if (caveAmethystMtl_)
            world_.forceModelColour(cave::kAmethystGlowRgb[0], cave::kAmethystGlowRgb[1], cave::kAmethystGlowRgb[2], caveAmethystMtl_);
        if (caveDiamondMtl_)
            world_.forceModelColour(cave::kDiamondGlowRgb[0], cave::kDiamondGlowRgb[1], cave::kDiamondGlowRgb[2], caveDiamondMtl_);
        const auto tt1 = std::chrono::steady_clock::now();
        t.model = world_.addFlyerModel(m, "cave tile", &t.msx, &t.msy, &t.msz, /*keepVoxels=*/false, /*matchTol=*/0);
        if (kTime)
            std::printf("v2: cave tile %d: %d x %d x %d -- %.1f ms to cut, %.1f ms to load (%zu tris)\n", ti, m.sx, m.sz, m.sy,
                        std::chrono::duration<double, std::milli>(tt1 - tt0).count(),
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tt1).count(), world_.flyerTris(t.model));
        world_.forcedColour_.resize(forcedWas);
        t.y0 = y0, t.h = y1 - y0 + 1;
        if (const std::vector<uint8_t> *ids = world_.flyerEntryIds(t.model)) t.ids = *ids;
        // ...ITS SEEN FACES ONLY (meshCaveTile): the loader's mesh walls the tile's every side and the shell's outside
        static const bool kAllFaces = std::getenv("V2_CAVE_ALL_FACES") != nullptr;   // (an A/B switch: the old mesh)
        if (trim && t.model >= 0 && !t.ids.empty() && !kAllFaces) {
            const VoxMesh mesh = meshCaveTile(caveTileInput(c, x0, y0, z0, w, t.h, d), t.ids);
            if (mesh.triCount() > 0) world_.replaceFlyerMesh(t.model, mesh);
        }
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
        // same mushrooms in the pine forest"; taken off 10-27 for "random hitboxes", then "MAKE THE MUSHROOMs in the cave
        // have hitboxes" the same evening): each a standable, BOUNCY Solid over its own column tops -- what
        // TreeStream::mushroomsNear hands for every fly agaric in the woods -- and ONLY WHILE IT STANDS: the random ones
        // were mushrooms already knocked down, their hitboxes left in the air (caveShroomStands)
        for (const CaveLive::Shroom &sh : c.shrooms) {
            Solid so;
            so.tx = tx + float(sh.x0) * VOXEL_M, so.tz = tz + float(sh.z0) * VOXEL_M;
            so.hx = 0.5f * float(sh.w) * VOXEL_M, so.hz = 0.5f * float(sh.d) * VOXEL_M;
            so.cx = so.tx + so.hx, so.cz = so.tz + so.hz;
            const float ddx = std::max(0.0f, std::fabs(player_.pos.x - so.cx) - so.hx);
            const float ddz = std::max(0.0f, std::fabs(player_.pos.z - so.cz) - so.hz);
            if (ddx * ddx + ddz * ddz > reachM * reachM) continue;
            if (!caveShroomStands(c, sh)) continue;   // (knocked down: its hitbox with it)
            so.yaw = 0;
            so.baseY = clip_.datumY + float(c.baseVox + sh.y0) * VOXEL_M;
            so.top = so.baseY + float(sh.h) * VOXEL_M;
            so.col = sh.top.data();
            so.msx = int16_t(sh.w), so.msz = int16_t(sh.d);
            // (ITS VOXELS, user 2026-10-28 "random hitboxes": a heightfield alone made the cap's whole footprint a column
            //  to the floor -- walked under its edge, you were put up on it. Now the stem and the cap where they are)
            if (!sh.vol.empty()) so.vol = sh.vol.data(), so.vsy = int16_t(sh.h);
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
        uint8_t tint;
    };
    std::vector<Near> lit;
    for (const CaveLive &c : caves_)
        for (size_t li = 0; li < c.lights.size(); ++li) {
            const auto &l = c.lights[li];
            const Vec3 p(float(l[0] - ox), clip_.datumY + float(l[1]) * VOXEL_M, float(l[2] - oz));
            const float dx = p.x - pos_.x, dy = p.y - pos_.y, dz = p.z - pos_.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 <= kReachM * kReachM) lit.push_back(Near{d2, p, li < c.lightTint.size() ? c.lightTint[li] : uint8_t(0)});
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
        tracer_.bulbGain.push_back(kGain + 100.0f * float(lit[i].tint));   // (its colour: Shared.slang's bulbTintOf)
    }
    if (tracer_.bulbMtl == 0xFFFFFFFFu) {   // the wood: the list is all fire, so the ember's colour (publishSparkLights)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        // (30 cm, not a spark's 5: the light falls off as 1 / max(d^2, r^2), and a berry a hand from the wall lit a
        //  pin-point of it thousands of times over -- every bounce that met one a bright speck, the cave's grain)
        tracer_.bulbRadius = 0.30f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// THE CLIFFS' VINES (user 2026-11-12: "can you add moss to the cliffs" + "with lights, like the cave" -> "make the moss look
// like vines instead" + "make the glow look like the cave golden berries" + "the moss should be way less on the cliffs. the
// vines pattern should do that well. dont render them in the distance" + "make sure they sway in the wind"): not the ground
// any more -- the ground's columns cannot move -- but swaying MODELS, as the caves' berried vines are: a few vine templates
// (a wandering stem a voxel thick, leaves in pairs off it, some with the caves' golden glow berries -- kGlowBerryRgb, the
// berries' emitter material), hung on a 4 m world lattice (about one cell in nine) where the DEM is a cliff (slope past
// 1.2), from the column's top as drawn (texelAny: the grooves' rise counted), lying along the face down its fall line, and
// swinging from where they hang -- side to side across the face, a little out from it, two slow sines and a gust, each its
// own phase. Only within kReachM (none in the distance), the nearest kCliffVineSlots; recomputed when you have moved 4 m.
// The berried ones' lights: publishCliffMossLights, the caves' amber at a cave berry's gain.
namespace {
// (SEGMENTED + STABLE, user 2026-11-12: "make the vines on the cliffs break up into more peices when they sway like the
//  trees" + "when walking the vines glitch out" + "I want you to 3x the render distance of the vines")
constexpr int kVineSegVox = 15;                                // a piece 1.5 m long
constexpr int kVineSegMax = 6;                                 // a 9 m vine is six pieces
constexpr int kVineMax = kCliffVineFarSlots / kVineSegMax;     // vines at once, each a block of kVineSegMax slots
constexpr int kStemSegVox = 8;                                 // a NEAR vine's stem piece: 0.8 m
struct CliffVine {
    Vec3 pivot;          // WORLD x, ASL y, WORLD z -- where it hangs from
    Vec3 up, out, side;  // along the face (up it), out of the face, across it
    int tmpl = 0;
    float len = 0.0f, phase = 0.0f;
    bool berries = false;
    int block = -1;      // its slot block (kVineSegMax slots from kCliffVineSlot0 + block * kVineSegMax), -1 none yet
    int nearBlock = -1;  // its NEAR block (stem by stem, kCliffVineNearBlock slots past the far ones), -1 none
    float cellM = 1e9f;  // the ground column's width it was placed from (re-placed once a finer level holds it)
    int cx = 0, cz = 0;  // its lattice cell
    bool posed = false;  // published since it took its block (a far one is posed once, then left)
    // ON THE ROCK AS DRAWN (user 2026-11-13: "these vines arnt even attached" -- laid flat along the DEM's slope, a vine
    // touched the cliff at its top and stood out over the meadow at its foot, the drawn face being far steeper): the
    // hinges of its pieces at rest, WORLD x / ASL y / WORLD z, found by walking down the drawn ground's own top
    std::vector<Vec3> boardH;                 // the whole hanging's (the far drawing)
    std::vector<std::vector<Vec3>> stemH;     // each stem's (the near drawing)
    Vec3 mid;                                 // half way down, for its berries' light
};
std::unordered_map<uint64_t, CliffVine> gCliffVines;   // by its lattice cell -- worked out ONCE, so it never jumps
std::vector<int> gVineFreeBlocks;
std::vector<int> gVineNearFree;                        // the near drawing's blocks (kCliffVineNearMax)
struct CliffVineSeg {
    int model = -1, sx = 0, sy = 0, sz = 0;
    float h = 0.0f;   // metres
};
// A STEM'S PIECE (the near drawing): only that stem's voxels in its 0.8 m band, cropped across; cxOff its middle's
// offset across from the stem's axis at the band's top, axisDx how far the axis wanders across the band (voxels)
struct CliffStemPiece {
    int model = -1, sx = 0, sy = 0, sz = 0;
    float h = 0.0f, cxOff = 0.0f, axisDx = 0.0f;
};
struct CliffStem {
    std::vector<CliffStemPiece> pieces;   // top first
    float lat = 0.0f;                     // its axis at the top, across from the hanging's middle (metres)
};
struct CliffVineTmpl {
    std::vector<CliffVineSeg> segs;   // top first
    std::vector<CliffStem> stems;
    float len = 0.0f, wid = 0.0f;
    bool berries = false;
};
std::vector<CliffVineTmpl> gCliffVineTmpl;
// (clipground.cpp's hashVoxel, the same numbers -- the lattice is world-fixed)
uint32_t cliffHash(int x, int y, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 1103515245u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
}   // namespace

void ForestApp::tickCliffVines() {
    // REMOVED (user 2026-11-17, specks hanging in the open sky: "there are still vines in the air: just do me a favor and
    // remove vines from the game"): off for good -- every one hung is taken down and the cache emptied, so the berries'
    // lights (publishCliffMossLights, which reads the cache) go with them. V2_CLIFF_VINES=1 brings them back
    static const bool kOff = !(std::getenv("V2_CLIFF_VINES") && std::atoi(std::getenv("V2_CLIFF_VINES")) == 1);
    constexpr double kReachM = 210.0, kCellM = 6.0, kSwayM = 80.0;   // (3x the 70 m -- user 2026-11-12; swung within kSwayM)
    static bool shownAny = false;
    const auto hideAll = [&]() {
        if (!shownAny) return;
        for (int i = 0; i < kCliffVineSlots; ++i)
            world_.publishProp(kCliffVineSlot0 + i, false, -1, 0, 0, 0, Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0), Vec3(0, 1, 0),
                               Vec3(0, 0, 1), false);
        world_.flushFlyerInstances();
        shownAny = false;
    };
    if (kOff || !clip_.ok) {
        if (!gCliffVines.empty()) {
            gCliffVines.clear();
            gVineFreeBlocks.clear();
            gVineNearFree.clear();
        }
        hideAll();
        return;
    }
    // THE TEMPLATES, once -- IVY STRANDS (user 2026-11-12: "make the vines look like this" + a photo of ivy garlands --
    // long trailing stems, distinct three-lobed leaves alternating along them, a few greens, the wall showing between --
    // + "make them stringy" + "not patches"): twelve hangings of 1..4 long stems each, 3..9 m, wandering as they fall
    // and now and then branching; along each stem an IVY LEAF every 2..4 voxels, alternating sides on a short stalk --
    // an arrow or a three-lobed leaf 3..4 voxels across, its own green of five with a paler middle, some lifted off the
    // stone; four hangings carry the caves' golden berries in small bunches. Was blob patches, then curtains, then threads
    if (gCliffVineTmpl.empty()) {
        world_.beginFlyerBatch();
        for (int t = 0; t < 12; ++t) {
            uint32_t rs = 0x9E3779B9u * uint32_t(t + 1) + 4242u;
            const auto rnd = [&rs]() { rs = rs * 1664525u + 1013904223u; return float(rs >> 8) * (1.0f / 16777216.0f); };
            CliffVineTmpl T;
            T.berries = (t % 3) == 0;
            const int nStems = 1 + int(rnd() * 4.0f);
            const int W = 12 + nStems * 8 + int(rnd() * 8.0f);   // voxels across
            const int L = 30 + int(rnd() * 61.0f);                // voxels down (3..9 m)
            VoxModel m;
            m.sx = W, m.sy = 4, m.sz = L;   // (x across, y out of the face -- 0 against the stone -- z up)
            m.pal[0] = {70, 52, 34, 255};     // 1 a stem, brown
            m.pal[1] = {28, 66, 24, 255};     // 2 a deep leaf
            m.pal[2] = {40, 88, 30, 255};     // 3 a leaf
            m.pal[3] = {56, 110, 38, 255};    // 4 a leaf
            m.pal[4] = {78, 132, 50, 255};    // 5 a light leaf
            m.pal[5] = {112, 154, 72, 255};   // 6 a leaf's pale middle / a new leaf
            m.pal[6] = {cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], 255};   // 7 a golden berry
            m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
            const auto at = [&](int x, int y, int z) -> uint8_t & {
                return m.m[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)];
            };
            // (WHOSE each voxel is -- the stem drawing it, a branch its stem's: the near drawing cuts the stems apart)
            std::vector<int8_t> own(m.m.size(), int8_t(-1));
            int curOwner = 0;
            const auto put = [&](int x, int y, int z, uint8_t v, bool over) {
                if (x < 0 || y < 0 || z < 0 || x >= m.sx || y >= m.sy || z >= m.sz) return;
                if (over || at(x, y, z) == 0) {
                    at(x, y, z) = v;
                    own[size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy)] = int8_t(curOwner);
                }
            };
            // AN IVY LEAF at (cx, cz), its point down: an arrow (3 across) or three lobes (4..5 across), y its layer
            const auto leaf = [&](int cx, int cz, int y) {
                const float r = rnd();
                const uint8_t c = uint8_t(r < 0.25f ? 2 : r < 0.55f ? 3 : r < 0.82f ? 4 : 5);
                if (rnd() < 0.5f) {   // the arrow:  #.# / ### / .#.
                    put(cx - 1, y, cz + 1, c, false), put(cx + 1, y, cz + 1, c, false);
                    put(cx - 1, y, cz, c, false), put(cx, y, cz, 6, false), put(cx + 1, y, cz, c, false);
                    put(cx, y, cz - 1, c, false);
                    if (rnd() < 0.5f) put(cx, y, cz + 1, c, false);
                } else {              // three lobes:  .#. / ##### / .###. / ..#..
                    put(cx, y, cz + 2, c, false);
                    for (int dx = -2; dx <= 2; ++dx) put(cx + dx, y, cz + 1, (dx == 0) ? uint8_t(6) : c, false);
                    for (int dx = -1; dx <= 1; ++dx) put(cx + dx, y, cz, c, false);
                    put(cx, y, cz - 1, c, false);
                }
            };
            struct Stem {
                float x;
                int z0, z1;
                float dx;
                int owner;
            };
            std::vector<Stem> stems;
            for (int k = 0; k < nStems; ++k)
                stems.push_back({float(W) * (float(k) + 0.5f) / float(nStems) + (rnd() - 0.5f) * 4.0f, L - 1,
                                 int(float(L) * (rnd() * 0.45f)), 0.0f, k});
            // (each first stem's axis down its length -- the near drawing's hinges; -1 where it does not reach)
            std::vector<std::vector<float>> axisAt(size_t(nStems), std::vector<float>(size_t(L), -1.0f));
            for (size_t k = 0; k < stems.size() && k < 10; ++k) {
                Stem st = stems[k];
                curOwner = st.owner;
                int nextLeaf = 1 + int(rnd() * 2.0f), side = rnd() < 0.5f ? -1 : 1;
                for (int z = st.z0; z >= st.z1; --z) {
                    st.dx = std::clamp(st.dx + (rnd() - 0.5f) * 0.35f, -0.45f, 0.45f);
                    st.x += st.dx;
                    if (st.x < 3.0f) st.x = 3.0f, st.dx = std::fabs(st.dx);
                    if (st.x > float(W - 4)) st.x = float(W - 4), st.dx = -std::fabs(st.dx);
                    const int x = int(st.x);
                    if (int(k) < nStems) axisAt[k][size_t(z)] = float(x);
                    put(x, 0, z, 1, true);
                    if (--nextLeaf <= 0) {   // a leaf off this side, on its stalk, then the other side next
                        const int lx = x + side * (2 + int(rnd() * 1.5f));
                        put(x + side, 0, z, 1, false);   // (the stalk)
                        leaf(lx, z - 1, rnd() < 0.7f ? 1 : 2);
                        side = -side;
                        nextLeaf = 2 + int(rnd() * 3.0f);
                    }
                    if (T.berries && rnd() < 0.04f) {   // a small bunch of golden berries
                        put(x + side, 2, z, 7, true);
                        if (rnd() < 0.6f) put(x + side, 2, z - 1, 7, true);
                        if (rnd() < 0.4f) put(x, 2, z - 1, 7, true);
                    }
                    if (rnd() < 0.02f && stems.size() < 10)   // a branch off it (its stem's own, in the near drawing)
                        stems.push_back({st.x, z, std::max(0, z - int(float(L) * (0.15f + 0.35f * rnd()))), (rnd() < 0.5f ? -0.4f : 0.4f),
                                         st.owner});
                }
            }
            // IN PIECES (user: "break up into more peices when they sway like the trees"): 1.5 m lengths from the top,
            // each its own model, swung each from the foot of the one above (tickCliffVines)
            const size_t forcedWas = world_.forcedColour_.size();
            world_.forceModelColour(cave::kGlowBerryRgb[0], cave::kGlowBerryRgb[1], cave::kGlowBerryRgb[2], world_.behaviourMtl(0));
            for (int top = L; top > 0 && int(T.segs.size()) < kVineSegMax; top -= kVineSegVox) {
                const int z0 = std::max(0, top - kVineSegVox), hh = top - z0;
                VoxModel sm;
                sm.sx = W, sm.sy = m.sy, sm.sz = hh;
                sm.pal = m.pal;
                sm.m.assign(size_t(sm.sx) * size_t(sm.sy) * size_t(sm.sz), 0);
                bool any = false;
                for (int z = 0; z < hh; ++z)
                    for (int y = 0; y < m.sy; ++y)
                        for (int x = 0; x < W; ++x) {
                            const uint8_t v = at(x, y, z0 + z);
                            sm.m[size_t(x) + size_t(y) * size_t(sm.sx) + size_t(z) * size_t(sm.sx) * size_t(sm.sy)] = v;
                            any |= v != 0;
                        }
                CliffVineSeg sg;
                sg.h = float(hh) * VOXEL_M;
                if (any) sg.model = world_.addFlyerModel(sm, "cliff ivy", &sg.sx, &sg.sy, &sg.sz, /*keepVoxels=*/false, /*matchTol=*/0);
                T.segs.push_back(sg);
            }
            // ...AND STEM BY STEM, for the near drawing (user 2026-11-13: "the vines are still swaying stiffly" -- a board
            // 6 m across turned all its stems as one): each stem's own voxels (its branches' with it) in 0.8 m bands,
            // cropped across to them -- a chain each stem swings on its own
            const int Lc = std::min(L, kVineSegVox * kVineSegMax);   // (the boards' length: the same vine)
            for (int o = 0; o < nStems; ++o) {
                CliffStem S;
                float axisPrev = -1.0f;
                for (int zz = L - 1; zz >= 0 && axisPrev < 0.0f; --zz) axisPrev = axisAt[size_t(o)][size_t(zz)];
                if (axisPrev < 0.0f) continue;
                S.lat = (axisPrev + 0.5f - 0.5f * float(W)) * VOXEL_M;
                int lastAny = -1;
                for (int top = L; top > L - Lc && int(S.pieces.size()) * 4 < kCliffVineNearBlock; top -= kStemSegVox) {
                    const int z0 = std::max(L - Lc, top - kStemSegVox), hh = top - z0;
                    int px0 = W, px1 = -1;
                    for (int z = z0; z < top; ++z)
                        for (int y = 0; y < m.sy; ++y)
                            for (int x = 0; x < W; ++x) {
                                const size_t i = size_t(x) + size_t(y) * size_t(m.sx) + size_t(z) * size_t(m.sx) * size_t(m.sy);
                                if (m.m[i] != 0 && own[i] == o) px0 = std::min(px0, x), px1 = std::max(px1, x);
                            }
                    // the axis at the band's top and foot (the stem's own column; where it has ended, as last seen)
                    float aTop = axisAt[size_t(o)][size_t(top - 1)], aBot = axisAt[size_t(o)][size_t(z0)];
                    if (aTop < 0.0f) aTop = axisPrev;
                    if (aBot < 0.0f) aBot = aTop;
                    CliffStemPiece pc;
                    pc.h = float(hh) * VOXEL_M;
                    pc.axisDx = aBot - aTop;
                    if (px1 >= px0) {
                        VoxModel sm;
                        sm.sx = px1 - px0 + 1, sm.sy = m.sy, sm.sz = hh;
                        sm.pal = m.pal;
                        sm.m.assign(size_t(sm.sx) * size_t(sm.sy) * size_t(sm.sz), 0);
                        for (int z = 0; z < hh; ++z)
                            for (int y = 0; y < m.sy; ++y)
                                for (int x = px0; x <= px1; ++x) {
                                    const size_t i = size_t(x) + size_t(y) * size_t(m.sx) + size_t(z0 + z) * size_t(m.sx) * size_t(m.sy);
                                    if (own[i] == o)
                                        sm.m[size_t(x - px0) + size_t(y) * size_t(sm.sx) + size_t(z) * size_t(sm.sx) * size_t(sm.sy)] = m.m[i];
                                }
                        pc.cxOff = 0.5f * float(px0 + px1 + 1) - (aTop + 0.5f);
                        pc.model = world_.addFlyerModel(sm, "cliff ivy stem", &pc.sx, &pc.sy, &pc.sz, /*keepVoxels=*/false, /*matchTol=*/0);
                        lastAny = int(S.pieces.size());
                    }
                    S.pieces.push_back(pc);
                    axisPrev = aBot;
                }
                S.pieces.resize(size_t(lastAny + 1));   // (none past its last voxels)
                if (!S.pieces.empty()) T.stems.push_back(S);
            }
            world_.forcedColour_.resize(forcedWas);
            T.len = float(std::min(L, kVineSegVox * kVineSegMax)) * VOXEL_M;
            T.wid = float(W) * VOXEL_M;
            gCliffVineTmpl.push_back(T);
        }
        world_.endFlyerBatch();
        {
            std::string st;
            for (const CliffVineTmpl &T : gCliffVineTmpl) {
                size_t np = 0;
                for (const CliffStem &S : T.stems) np += S.pieces.size();
                st += " " + std::to_string(T.stems.size()) + "/" + std::to_string(np);
            }
            std::printf("v2: cliff vines -- %zu ivy hangings (long strands, ivy leaves); stems/pieces:%s\n", gCliffVineTmpl.size(), st.c_str());
        }
        std::fflush(stdout);
    }
    // WHERE THEY HANG -- STABLE (user: "when walking the vines glitch out": the whole list was worked out again every
    // 4 m, each vine's clearance read off whatever level of the ground was in by then, and the nearest set re-dealt to
    // the slots -- vines jumped and swapped). Now a vine is worked out ONCE, when its cell first comes in reach, keeps
    // its slot block while you are within kReachM + 20 m, and is dropped past that. 3x THE REACH (user: "I want you to
    // 3x the render distance of the vines"): 210 m; only those within kSwayM are swung every frame, the rest posed once
    static double atX = 1e30, atZ = 1e30, oxWas = 1e30, ozWas = 1e30;
    const double px = double(pos_.x) + clip_.originX, pz = double(pos_.z) + clip_.originZ;
    if (gVineFreeBlocks.empty() && gCliffVines.empty()) {
        for (int b = kVineMax - 1; b >= 0; --b) gVineFreeBlocks.push_back(b);
        gVineNearFree.clear();
        for (int b = kCliffVineNearMax - 1; b >= 0; --b) gVineNearFree.push_back(b);
    }
    const auto hideSlot = [&](int slot) {
        world_.publishProp(slot, false, -1, 0, 0, 0, Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1), false);
    };
    const auto hideBlock = [&](int b) {
        for (int k = 0; k < kVineSegMax; ++k) hideSlot(kCliffVineSlot0 + b * kVineSegMax + k);
    };
    const auto nearSlot0 = [](int nb) { return kCliffVineSlot0 + kCliffVineFarSlots + nb * kCliffVineNearBlock; };
    const auto hideNear = [&](int nb) {
        for (int k = 0; k < kCliffVineNearBlock; ++k) hideSlot(nearSlot0(nb) + k);
    };
    if ((px - atX) * (px - atX) + (pz - atZ) * (pz - atZ) > 64.0) {
        atX = px, atZ = pz;
        // out of reach (with 20 m to spare): its block back
        for (auto it = gCliffVines.begin(); it != gCliffVines.end();) {
            const double dx = double(it->second.pivot.x) - px, dz = double(it->second.pivot.z) - pz;
            if (dx * dx + dz * dz > (kReachM + 20.0) * (kReachM + 20.0)) {
                if (it->second.block >= 0) hideBlock(it->second.block), gVineFreeBlocks.push_back(it->second.block);
                if (it->second.nearBlock >= 0) hideNear(it->second.nearBlock), gVineNearFree.push_back(it->second.nearBlock);
                it = gCliffVines.erase(it);
            } else {
                ++it;
            }
        }
        // WHERE ONE HANGS (its lattice cell -> the vine; false: no vine there). The ground's top and the clearance are read
        // off the finest level that holds the point, and cellM says which -- a vine placed from a coarse far level is
        // placed again when a finer one has it (below)
        const auto placeVine = [&](int cx, int cz, CliffVine &v) {
            const uint32_t h = cliffHash(cx, cz, 2251);
            if ((h & 1023u) >= 430u) return false;
            const double x = (double(cx) + 0.1 + 0.8 * double((h >> 10) & 1023u) / 1023.0) * kCellM;
            const double z = (double(cz) + 0.1 + 0.8 * double((h >> 20) & 1023u) / 1023.0) * kCellM;
            const float sx = (clip_.demHeightM(x + 1.5, z) - clip_.demHeightM(x - 1.5, z)) / 3.0f;
            const float sz = (clip_.demHeightM(x, z + 1.5) - clip_.demHeightM(x, z - 1.5)) / 3.0f;
            const float sl = std::sqrt(sx * sx + sz * sz);
            if (!(sl > 1.2f)) return false;
            uint32_t tv = 0;
            float cellM = 1e9f;
            if (!clip_.texelAny(x, z, &tv, &cellM)) return false;
            if (((tv >> 19) & 7u) != uint32_t(ClipGround::Rock)) return false;   // (on the stone only -- not snow, water, a meadow)
            const float gx = sx / sl, gz = sz / sl, n1 = std::sqrt(1.0f + sl * sl);
            v.up = Vec3(gx / n1, sl / n1, gz / n1);
            v.out = Vec3(-gx * sl / n1, 1.0f / n1, -gz * sl / n1);
            v.side = normalize(cross(v.up, v.out));
            const float topY = float(tv & 0xFFFFu) * VOXEL_M;
            v.pivot = Vec3(float(x), topY, float(z)) + v.out * 0.2f;
            const uint32_t h2 = cliffHash(cx, cz, 2253);
            v.tmpl = int(h2 % uint32_t(gCliffVineTmpl.size()));
            const CliffVineTmpl &TT = gCliffVineTmpl[size_t(v.tmpl)];
            // ON THE ROCK AS DRAWN (user 2026-11-13: "these vines arnt even attached"): the hanging's hinges are found by
            // walking DOWNHILL from its top along the drawn ground's own top (texelAny -- the cliff relief's ribs counted, the
            // highest of three across, so it never sinks into a groove), a point every 10 cm, a hinge every piece's length
            // along that line; it starts where the face first falls steeper than 45 degrees and ENDS where it stops doing so
            // -- no vine lies out over the meadow at a cliff's foot. Each hinge then 0.22 m out from the stone
            const double hx = -double(gx), hz = -double(gz);   // downhill, level
            const auto topAt = [&](double qx, double qz, float *hOut) {
                float best = -1e30f;
                for (const double a : {-0.15, 0.0, 0.15}) {
                    uint32_t qv = 0;
                    if (!clip_.texelAny(qx + double(v.side.x) * a, qz + double(v.side.z) * a, &qv)) continue;
                    best = std::max(best, float(qv & 0xFFFFu) * VOXEL_M);
                }
                *hOut = best;
                return best > -1e29f;
            };
            const auto walk = [&](double lat, const std::vector<float> &lens, std::vector<Vec3> *out) {
                out->clear();
                const double sx0 = x + double(v.side.x) * lat, sz0 = z + double(v.side.z) * lat;
                constexpr double kStep = 0.1;
                // (the start: the first point the face falls steeply from, within 2.5 m of the top -- a crest's flat
                //  first metre skipped)
                double s = 0.0;
                float h0 = 0.0f;
                if (!topAt(sx0, sz0, &h0)) return;
                for (;; s += kStep) {
                    float ha = 0.0f, hb = 0.0f;
                    if (s > 2.5 || !topAt(sx0 + hx * s, sz0 + hz * s, &ha) || !topAt(sx0 + hx * (s + 0.4), sz0 + hz * (s + 0.4), &hb))
                        return;
                    if ((ha - hb) / 0.4f > 1.0f) break;
                }
                // THE ROCK'S OUTER LINE, not every rib (2026-11-13: measured along each 10 cm up-and-down of the relief's
                // grooves, a 4.5 m vine ran out of length in its first metre of drop): the tops ahead read first, then each
                // the highest of it and the next 0.3 m (the ribs' tips -- the vine lies on them) and never above the one
                // before (it only goes down)
                std::vector<float> raw;
                for (int i = 0; i <= 220; ++i) {
                    float h = 0.0f;
                    if (!topAt(sx0 + hx * (s + kStep * i), sz0 + hz * (s + kStep * i), &h)) break;
                    raw.push_back(h);
                }
                if (raw.size() < 8) return;
                std::vector<float> env(raw.size()), tip(raw.size());
                for (size_t i = 0; i < raw.size(); ++i) {
                    float e = raw[i];
                    for (size_t k = i; k <= i + 3 && k < raw.size(); ++k) e = std::max(e, raw[k]);   // (ahead only: a rib's
                    tip[i] = e;                                                                          //  tip below, not the rock above)
                }
                // ...AND ACROSS THE GROUND'S STEPS (its columns are cells, not 10 cm: walked in 10 cm steps a face is flats and
                // drops -- a 0.6 m mean makes it a slope), never rising
                for (size_t i = 0; i < raw.size(); ++i) {
                    float sum = 0.0f;
                    int n = 0;
                    for (size_t k = i >= 3 ? i - 3 : 0; k <= i + 3 && k < raw.size(); ++k) sum += tip[k], ++n;
                    const float e = std::max(sum / float(n), tip[i] - 0.1f);
                    env[i] = i > 0 ? std::min(e, env[i - 1]) : e;
                }
                const double s0 = s;
                Vec3 prev(float(sx0 + hx * s0), env[0], float(sz0 + hz * s0));
                std::vector<Vec3> pts{prev};
                double arc = 0.0, want = lens.empty() ? 1e9 : double(lens[0]);
                size_t li = 0;
                for (size_t i = 1; i < env.size() && li < lens.size(); ++i) {
                    const float h = env[i];
                    const Vec3 p(float(sx0 + hx * (s0 + kStep * double(i))), h, float(sz0 + hz * (s0 + kStep * double(i))));
                    if (i >= 12 && (env[i - 12] - h) < 0.85f) break;   // (the foot: under 0.85 m down in the last 1.2 m)
                    const double seg = double(length(p - prev));
                    while (li < lens.size() && arc + seg >= want) {   // a hinge on this step, where the arc reaches it
                        const float f = float((want - arc) / std::max(seg, 1e-6));
                        pts.push_back(prev + (p - prev) * f);
                        if (++li < lens.size()) want += double(lens[li]);
                    }
                    arc += seg;
                    prev = p;
                }
                if (pts.size() < 2) return;
                // 0.22 m out from the stone, each along the face's normal there (its piece's -- the last its piece above)
                for (size_t k = 0; k < pts.size(); ++k) {
                    const Vec3 dn = k + 1 < pts.size() ? pts[k + 1] - pts[k] : pts[k] - pts[k - 1];
                    const Vec3 up = normalize(Vec3(0.0f, 0.0f, 0.0f) - dn);
                    const Vec3 o = normalize(cross(v.side, up));
                    out->push_back(pts[k] + o * 0.22f);
                }
            };
            std::vector<float> lens;
            for (const CliffVineSeg &sg : TT.segs) lens.push_back(sg.h);
            walk(0.0, lens, &v.boardH);
            if (v.boardH.size() < 2) return false;   // (no face falls here as drawn: no vine)
            v.stemH.assign(TT.stems.size(), {});
            for (size_t si = 0; si < TT.stems.size(); ++si) {
                lens.clear();
                for (const CliffStemPiece &pc : TT.stems[si].pieces) lens.push_back(pc.h);
                walk(double(TT.stems[si].lat), lens, &v.stemH[si]);
            }
            v.pivot = v.boardH.front();
            v.mid = v.boardH[v.boardH.size() / 2];
            v.berries = TT.berries;
            v.len = TT.len;
            v.phase = float((h2 >> 8) % 6283u) * 0.001f;
            v.cellM = cellM;
            v.cx = cx, v.cz = cz;
            return true;
        };
        // ...PLACED AGAIN FROM THE FINE GROUND (user 2026-11-12 night: "the vines are not rendering properly when moving"):
        // one first placed 200 m off was laid on a coarse level's columns -- metres off the face's real grooves -- and
        // kept that place as you walked up to it, hanging in the air or sunk in the rock. Once, when a finer level holds
        // its spot (while it is still tens of metres off), it is laid again on that
        for (auto &kv : gCliffVines) {
            CliffVine &v = kv.second;
            if (v.cellM <= 0.25f) continue;
            uint32_t tv = 0;
            float cellNow = 1e9f;
            const double vx = (double(v.cx) + 0.5) * kCellM, vz = (double(v.cz) + 0.5) * kCellM;
            if (!clip_.texelAny(vx, vz, &tv, &cellNow) || cellNow >= v.cellM) continue;
            CliffVine nv;
            if (placeVine(v.cx, v.cz, nv)) {
                nv.block = v.block;
                nv.nearBlock = v.nearBlock;
                nv.posed = false;
                v = nv;
            } else {
                // (the fine ground says no vine after all -- no face falls here as drawn: it goes, drawn nowhere; its cell
                //  is not asked again at this level)
                v.cellM = cellNow;
                v.boardH.clear();
                v.stemH.clear();
            }
        }
        struct NewOne {
            double d2;
            uint64_t key;
            CliffVine v;
        };
        std::vector<NewOne> fresh;
        const int c0x = int(std::floor((px - kReachM) / kCellM)), c1x = int(std::floor((px + kReachM) / kCellM));
        const int c0z = int(std::floor((pz - kReachM) / kCellM)), c1z = int(std::floor((pz + kReachM) / kCellM));
        for (int cz = c0z; cz <= c1z; ++cz)
            for (int cx = c0x; cx <= c1x; ++cx) {
                const uint64_t key = (uint64_t(uint32_t(cx)) << 32) | uint64_t(uint32_t(cz));
                if (gCliffVines.count(key)) continue;   // (worked out already: kept as it is)
                const double ax = (double(cx) + 0.5) * kCellM, az = (double(cz) + 0.5) * kCellM;
                const double d2 = (ax - px) * (ax - px) + (az - pz) * (az - pz);
                if (d2 > kReachM * kReachM) continue;
                CliffVine v;
                if (!placeVine(cx, cz, v)) continue;
                fresh.push_back({d2, key, v});
            }
        std::sort(fresh.begin(), fresh.end(), [](const NewOne &a, const NewOne &b) { return a.d2 < b.d2; });
        for (NewOne &f : fresh) {   // (the nearest first take the free blocks)
            if (gVineFreeBlocks.empty()) break;
            f.v.block = gVineFreeBlocks.back();
            gVineFreeBlocks.pop_back();
            gCliffVines.emplace(f.key, f.v);
        }
        static size_t told = size_t(-1);
        if (gCliffVines.size() != told) {
            told = gCliffVines.size();
            std::printf("v2: cliff vines -- %zu hung within %.0f m\n", gCliffVines.size(), kReachM);
            // (V2_VINE_LOG=1, a MEASURING switch: the nearest few -- where they hang, the way their face looks out, how far
            //  down the rock as drawn their hinges run)
            static const bool kVineLog = std::getenv("V2_VINE_LOG") != nullptr;
            if (kVineLog) {
                std::vector<std::pair<double, const CliffVine *>> nv;
                for (const auto &kv : gCliffVines)
                    if (kv.second.boardH.size() >= 2)
                        nv.push_back({(double(kv.second.pivot.x) - px) * (double(kv.second.pivot.x) - px) +
                                          (double(kv.second.pivot.z) - pz) * (double(kv.second.pivot.z) - pz), &kv.second});
                std::sort(nv.begin(), nv.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
                for (size_t i = 0; i < nv.size() && i < 6; ++i) {
                    const CliffVine &v = *nv[i].second;
                    const Vec3 &e = v.boardH.back();
                    std::printf("  vine at world (%.1f, %.1f, %.1f) out (%.2f, %.2f, %.2f), %zu hinges to (%.1f, %.1f, %.1f), %zu stems\n",
                                double(v.pivot.x), double(v.pivot.y), double(v.pivot.z), double(v.out.x), double(v.out.y),
                                double(v.out.z), v.boardH.size(), double(e.x), double(e.y), double(e.z), v.stemH.size());
                }
            }
            std::fflush(stdout);
        }
    }
    // THE SWAY, IN PIECES (user: "break up into more peices when they sway like the trees"): each 1.5 m piece swung from
    // the foot of the one above, its own small lean added to the lean it hangs from -- the vine bends down its length,
    // the bottom swinging most, a slow wind and its gusts. Within kSwayM every frame; past it posed once at rest. A
    // re-based frame poses them all again (their local places moved)
    const bool rebased = clip_.originX != oxWas || clip_.originZ != ozWas;
    oxWas = clip_.originX, ozWas = clip_.originZ;
    (void)rebased;
    const float t = float(simMs_ * 0.001);
    const float gust = 0.6f + 0.4f * std::sin(t * 0.23f) * std::sin(t * 0.61f + 1.3f);
    const auto local = [&](const Vec3 &w) {
        return Vec3(float(double(w.x) - clip_.originX), clip_.datumY + w.y, float(double(w.z) - clip_.originZ));
    };
    // ONE CHAIN DOWN ITS HINGES (rest: hinges[k] -> hinges[k+1] each piece's line on the rock): each piece swung from
    // the foot of the one above by the lean so far (a across the face, b out from it -- `sway` adds its own each piece),
    // its middle cxOff across from the hinge, the next hinge axisDx across and the piece's length down from it. A chain
    // shorter than its pieces (the face ended) draws no more
    const auto chain = [&](const std::vector<Vec3> &H, int nPieces, const auto &pieceAt, int slot0, const auto &sway,
                           const Vec3 &across) {
        float a = 0.0f, b = 0.0f;
        Vec3 cur = H.empty() ? Vec3(0.0f, 0.0f, 0.0f) : local(H[0]);
        for (int k = 0; k < nPieces; ++k) {
            const int slot = slot0 + k;
            int model = -1, sx = 0, sy = 0, sz = 0;
            float h = 0.0f, cxOff = 0.0f, axisDx = 0.0f;
            pieceAt(k, &model, &sx, &sy, &sz, &h, &cxOff, &axisDx);
            if (size_t(k) + 1 >= H.size()) {
                hideSlot(slot);
                continue;
            }
            const Vec3 dn = H[size_t(k) + 1] - H[size_t(k)];
            const float chord = length(dn);
            const Vec3 up0 = normalize(Vec3(0.0f, 0.0f, 0.0f) - dn);
            const Vec3 out0 = normalize(cross(across, up0));   // (off the stone: across x up, as the vine's own frame)
            const Vec3 side0 = normalize(cross(up0, out0));
            sway(k, &a, &b);
            Vec3 up = up0 * std::cos(a) + side0 * std::sin(a);
            const Vec3 side = side0 * std::cos(a) - up0 * std::sin(a);
            up = normalize(up * std::cos(b) - out0 * std::sin(b));
            const Vec3 out = normalize(cross(side, up));
            if (model >= 0)
                world_.publishProp(slot, true, model, sx, sy, sz, cur + side * (cxOff * VOXEL_M) - up * (0.5f * h), side, up, out, false);
            else
                hideSlot(slot);
            cur = cur + side * (axisDx * VOXEL_M) - up * chord;   // (the next piece hangs from this one's foot)
        }
    };
    for (auto &kv : gCliffVines) {
        CliffVine &v = kv.second;
        if (v.block < 0) continue;
        const double dx = double(v.pivot.x) - px, dz = double(v.pivot.z) - pz;
        const double d2 = dx * dx + dz * dz;
        const CliffVineTmpl &T = gCliffVineTmpl[size_t(v.tmpl)];
        // NEAR: STEM BY STEM, each its own chain of 0.8 m pieces (a near block, kSwayM in, kSwayM + 8 m out); FAR: the
        // whole hanging in its 1.5 m boards, at rest on the rock. (EVERY ONE EVERY FRAME: a slot's motion is what its
        // LAST publish said -- a far vine posed once kept a re-base's jump as its motion for good)
        if (v.nearBlock < 0 && d2 < kSwayM * kSwayM && !gVineNearFree.empty() && !T.stems.empty() && v.boardH.size() >= 2) {
            v.nearBlock = gVineNearFree.back(), gVineNearFree.pop_back();
            hideBlock(v.block);       // (the boards go as the stems come -- the same voxels at rest)
            hideNear(v.nearBlock);    // (its slots past the stems' pieces stay hidden)
        } else if (v.nearBlock >= 0 && (d2 > (kSwayM + 8.0) * (kSwayM + 8.0) || v.boardH.size() < 2))
            hideNear(v.nearBlock), gVineNearFree.push_back(v.nearBlock), v.nearBlock = -1;
        if (v.boardH.size() < 2) {   // (no face as drawn: nowhere)
            if (!v.posed) hideBlock(v.block);
            v.posed = true;
            continue;
        }
        if (v.nearBlock >= 0) {
            int slot = nearSlot0(v.nearBlock);
            for (size_t si = 0; si < T.stems.size() && si < v.stemH.size(); ++si) {
                const CliffStem &S = T.stems[si];
                const float ph = v.phase + 1.3f * float(si);
                // THE WIND DOWN A STEM (user 2026-11-13: "the vines are still swaying stiffly"): each piece adds a lean that
                // grows toward the tip, its phase lagging piece by piece -- a wave runs down the stem, so it curls and
                // ripples rather than swinging as a rod; two frequencies, a slow gust, each stem its own phase
                const auto sway = [&](int k, float *a, float *b) {
                    const float fk = float(k);
                    const float amp = 0.024f * gust * (1.0f + 0.22f * fk);
                    *a += amp * (0.62f * std::sin(1.25f * t - 0.55f * fk + ph) + 0.38f * std::sin(2.5f * t - 0.95f * fk + 2.1f * ph));
                    *b += 0.35f * amp * (0.5f + 0.5f * std::sin(0.9f * t - 0.5f * fk + 1.7f * ph));   // (out only)
                };
                const auto pieceAt = [&](int k, int *m, int *sx, int *sy, int *sz, float *h, float *cx, float *ax) {
                    const CliffStemPiece &pc = S.pieces[size_t(k)];
                    *m = pc.model, *sx = pc.sx, *sy = pc.sy, *sz = pc.sz, *h = pc.h, *cx = pc.cxOff, *ax = pc.axisDx;
                };
                chain(v.stemH[si], int(S.pieces.size()), pieceAt, slot, sway, v.side);
                slot += int(S.pieces.size());
            }
        } else {
            const auto still = [](int, float *, float *) {};
            const auto pieceAt = [&](int k, int *m, int *sx, int *sy, int *sz, float *h, float *cx, float *ax) {
                if (k >= int(T.segs.size())) {
                    *m = -1, *h = 0.0f, *cx = 0.0f, *ax = 0.0f;
                    return;
                }
                const CliffVineSeg &sg = T.segs[size_t(k)];
                *m = sg.model, *sx = sg.sx, *sy = sg.sy, *sz = sg.sz, *h = sg.h, *cx = 0.0f, *ax = 0.0f;
            };
            chain(v.boardH, kVineSegMax, pieceAt, kCliffVineSlot0 + v.block * kVineSegMax, still, v.side);
        }
        v.posed = true;
    }
    shownAny = !gCliffVines.empty();
    world_.flushFlyerInstances();
}

// THE VINES' GOLDEN BERRIES, LIT (user 2026-11-12: "with lights, like the cave" + "make the glow look like the cave golden
// berries"): a bulb by each berried vine within kReachM, nearest first, at the caves' own berry colour (tint 0: the list's
// radiance, the ember's -- as publishCaveLights) and a cave light's gain, hung half way down the vine and 0.4 m out from
// the face (never in the rock: a bulb inside it leaks through the cracks as sparkles). In the slots a cave leaves.
void ForestApp::publishCliffMossLights() {
    static const bool kOff = std::getenv("V2_NO_CLIFF_MOSS_LIGHTS") != nullptr;
    if (kOff || !clip_.ok || gCliffVines.empty()) return;
    constexpr size_t kMost = 8;       // (24 -> 8 and within kLightM, 2026-11-12 night: every slot is scanned at every point)
    constexpr double kLightM = 60.0;
    constexpr float kGain = 1.25f;   // (the caves' own -- 0.8 was faint at night)
    const size_t room = size_t(kBulbSlots) > tracer_.bulbs.size() + 4 ? size_t(kBulbSlots) - tracer_.bulbs.size() - 4 : 0;
    size_t n = 0;
    tracer_.bulbGain.resize(tracer_.bulbs.size(), 1.0f);
    // (the nearest berried vines of the cache -- it is not sorted)
    const double px = double(pos_.x) + clip_.originX, pz = double(pos_.z) + clip_.originZ;
    std::vector<std::pair<double, const CliffVine *>> berried;
    for (const auto &kv : gCliffVines)
        if (kv.second.berries && kv.second.block >= 0 && kv.second.boardH.size() >= 2) {
            const double dx = double(kv.second.pivot.x) - px, dz = double(kv.second.pivot.z) - pz;
            if (dx * dx + dz * dz <= kLightM * kLightM) berried.push_back({dx * dx + dz * dz, &kv.second});
        }
    std::sort(berried.begin(), berried.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    for (const auto &bv : berried) {
        if (n >= std::min(kMost, room)) break;
        const CliffVine &v = *bv.second;
        const Vec3 at = v.mid + v.out * 0.2f;   // (half way down it, on the rock as drawn -- placeVine's hinges)
        tracer_.bulbs.push_back(Vec3(float(double(at.x) - clip_.originX), clip_.datumY + at.y, float(double(at.z) - clip_.originZ)));
        tracer_.bulbGain.push_back(kGain + 700.0f);   // (700+: amber with no air glow -- TraceLights' bulbTintOf; the halo was ~2 ms and a ring round every vine by day)
        ++n;
    }
    if (n > 0 && tracer_.bulbMtl == 0xFFFFFFFFu) {   // (the list's own radiance: the ember's, as the caves' berries)
        tracer_.bulbRadiance = Vec3(kSparkEmit[0], kSparkEmit[1], kSparkEmit[2]);
        tracer_.bulbRadius = 0.30f;
        tracer_.bulbPos = tracer_.bulbs.front();
    }
}

// -- THE CAVES' LIFE (see app_cave.inl) ---------------------------------------------------------------------------------
namespace {
// NO BATS FOR NOW (user 2026-10-26: "just remove the bats for now"): none placed -- the hanging and flying code is kept
// (batgen.h, caveBatFlight); 24 brings them back
constexpr int kCaveBats = 0, kCaveMice = 10, kCaveDrips = 24;
constexpr int kCaveFrogs = 8;               // the frogs, deep in (CaveFrog)
constexpr float kCaveFrogDepthM = 12.0f;    // ...on floors this far or more under the mouth
constexpr float kCaveFrogShyM = 2.5f;       // ...hopping away from you inside this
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
    caveBats_.clear(), caveMice_.clear(), caveDrips_.clear(), caveFrogs_.clear();
    if (std::getenv("V2_NO_CAVE_LIFE")) return;
    // (THE MODELS ARE MADE AT LOAD now -- app_load calls this once the sites are known, with no cave in yet -- and in ONE
    //  flyer batch: user 2026-10-30, "do a fly over on lake tahoe and measure whats causing the hitching": the first cave
    //  to come in made its ~15 models out of a batch, a device wait and a material upload each -- 1.25 s of one frame)
    if (caves_.empty() && caveSites_.empty()) return;
    // THE MODELS (once -- every cave streamed in shares them): the bat's two frames, the mouse's walk (mammalgen's, as the
    // woods' mice), the drop and its splat
    if (!caveLifeModels_) {
        caveLifeModels_ = true;
        world_.beginFlyerBatch();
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
        world_.endFlyerBatch();
        world_.assignModelTables();
    }
    if (caves_.empty()) return;   // (at load: the models only)
    if (caveDropModel_ >= 0 && caveSplatModel_ >= 0) caveDrips_.assign(size_t(kCaveDrips), CaveDrip{});
    for (CaveDrip &d : caveDrips_) d.startMs = simMs_ + 300.0 + 5000.0 * caveRand();   // (staggered)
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
        // THE FROGS, on runs kCaveFrogDepthM or more under the mouth (the deep end), each on its own
        {
            std::vector<std::array<int, 3>> deep;
            for (const auto &r : c.runs)
                if (float(c.mouthTopVox - (c.baseVox + r[1])) * VOXEL_M >= kCaveFrogDepthM) deep.push_back(r);
            for (int k = 0; k < kCaveFrogs && !deep.empty() && !critters_.frogHopStrip().empty(); ++k) {
                const auto &r = deep[size_t(caveRand() * float(deep.size())) % deep.size()];
                CaveFrog fr;
                fr.cave = ci;
                fr.wx = (double(c.ci0 + r[0]) + 0.5) * double(VOXEL_M), fr.wz = (double(c.cj0 + r[2]) + 0.5) * double(VOXEL_M);
                fr.yVox = r[1];
                fr.yaw = caveRand() * 6.2831853f;
                fr.wait = 1.0f + 4.0f * caveRand();
                caveFrogs_.push_back(fr);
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
    // (their run of slots, for the blows and the arrows -- lifeAtSlot: "hitting rats in the caves dont work")
    gCaveMiceSlot0 = kCaveLifeSlot0 + int(caveBats_.size()), gCaveMiceN = int(caveMice_.size());
    caveLifeMs_ = -1.0;
    std::printf("  caves    their life: %zu bats hanging from %zu roosts, %zu mice on %zu runs; %zu drops at once from %zu drip "
                "points; %zu frogs %.0f m or more down\n", caveBats_.size(), caves_.front().roosts.size(), caveMice_.size(),
                caves_.front().runs.size(), caveDrips_.size(), caves_.front().drips.size(), caveFrogs_.size(), double(kCaveFrogDepthM));
}

void ForestApp::tickCaveLife() {
    if (caveBats_.empty() && caveMice_.empty() && caveDrips_.empty() && caveFrogs_.empty()) return;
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
        if (m.dead) continue;   // (killed -- killLifeAt; its slot hidden there, its meat the shatter's)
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
    // THE FROGS: sitting a while, then a hop -- forward, sometimes turned, away from you inside kCaveFrogShyM -- the woods
    // frog's own (kFrogHopBake: each frame's rise and leap, at kFrogFps), refused onto a wall or a drop (another way tried)
    const auto &hop = critters_.frogHopStrip();
    const int frogSlot0 = kCaveLifeSlot0 + int(caveBats_.size() + caveMice_.size() + caveDrips_.size());
    const float leapM = -float(kFrogHopBake[kFrogHopFrames - 1].oz) * VOXEL_M;
    for (size_t i = 0; i < caveFrogs_.size() && !hop.empty() && frogSlot0 + int(i) < kCaveLifeSlot0 + kCaveLifeSlots; ++i) {
        CaveFrog &f = caveFrogs_[i];
        const CaveLive &c = caves_[size_t(f.cave)];
        if (f.frame < 0.0f) {
            f.wait -= dt;
            const double fx = f.wx - px, fz = f.wz - pz, fd = std::sqrt(fx * fx + fz * fz);
            if (fd < kCaveFrogShyM && caveInside_ && f.wait > 0.15f) f.wait = 0.15f;   // (you came near: off it goes)
            if (f.wait <= 0.0f) {
                float yaw = fd < kCaveFrogShyM ? float(std::atan2(fx, fz)) : f.yaw + (caveRand() < 0.5f ? (caveRand() - 0.5f) * 2.4f : 0.0f);
                bool ok = false;
                for (int t = 0; t < 6 && !ok; ++t, yaw += 1.05f) {
                    const double nx = f.wx + std::sin(yaw) * leapM, nz = f.wz + std::cos(yaw) * leapM;
                    const int fl = caveFloorVox(c, nx, nz, f.yVox);
                    if (fl == INT_MIN || std::abs(fl - f.yVox) > 6) continue;
                    f.tx = nx, f.tz = nz, f.tyVox = fl, f.yaw = yaw, ok = true;
                }
                if (ok) f.frame = 0.0f;
                else f.wait = 0.4f + caveRand();
            }
        } else {
            f.frame += kFrogFps * dt;
            if (int(f.frame) >= kFrogHopFrames) {
                f.wx = f.tx, f.wz = f.tz, f.yVox = f.tyVox;
                f.frame = -1.0f;
                f.wait = 0.8f + 3.5f * caveRand();
            }
        }
        const int fi = f.frame < 0.0f ? 0 : std::min(int(f.frame), kFrogHopFrames - 1);
        const BunnyBake &bk = kFrogHopBake[fi];
        const auto &fr = hop[size_t(std::clamp(bk.src, 0, int(hop.size()) - 1))];
        const float k = f.frame < 0.0f ? 0.0f : float(fi) / float(kFrogHopFrames - 1);
        const float fwd = f.frame < 0.0f ? 0.0f : -float(bk.oz) * VOXEL_M, rise = f.frame < 0.0f ? 0.0f : float(bk.oy) * VOXEL_M;
        const double x = f.wx + std::sin(f.yaw) * fwd, z = f.wz + std::cos(f.yaw) * fwd;
        const float floorY = (float(f.yVox) + (f.frame < 0.0f ? 0.0f : k * float(f.tyVox - f.yVox))) * VOXEL_M;
        // (its axes as the woods frog's -- Critters::place: turned by its travel and a half turn, its head down -z)
        const float th = f.yaw + 3.14159265f, cth = std::cos(th), sth = std::sin(th);
        const Vec3 fRight(cth, 0.0f, -sth), fInto(sth, 0.0f, cth);
        const Vec3 mid(float(x - ox), clip_.datumY + float(c.baseVox) * VOXEL_M + floorY + rise + 0.5f * float(fr.sy) * VOXEL_M, float(z - oz));
        world_.publishProp(frogSlot0 + int(i), true, fr.model, fr.sx, fr.sy, fr.sz, mid, fRight, up, fInto, /*flush=*/false);
    }
}

// THE CAVE'S LIFE TO THE EAR (lifesound.h): each frog where it is, "cave frog" -- its ribbit, near you, day or night
void ForestApp::caveLifePoints(std::vector<LifeAt> *out) const {
    if (caveFrogs_.empty() || caves_.empty()) return;
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    for (const CaveFrog &f : caveFrogs_) {
        if (f.cave < 0 || f.cave >= int(caves_.size())) continue;
        LifeAt a;
        a.p = Vec3(float(f.wx - ox), clip_.datumY + float(caves_[size_t(f.cave)].baseVox + f.yVox) * VOXEL_M + 0.1f, float(f.wz - oz));
        a.what = "cave frog";
        a.r = 0.1f;
        out->push_back(a);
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
// A PLANT'S LEAN AT TIME t (radians: about x, a lean along z; about z, a lean along x) -- the one sway both the drawing
// (tickCaveFlora) and the tools' ray (caveSwing) read, so a blow lands on the plant where it is DRAWN, not where it rests
// (user 2026-10-27: "sometimes when I hit the spider web it does not register" -- "double check the accuracy")
void ForestApp::caveFloraLean(const CaveLive::Plant &pl, float t, float *ax, float *az) {
    const float ph = pl.phase;
    *ax = pl.swingRad * (0.62f * std::sin(t * 0.83f + ph) + 0.38f * std::sin(t * 1.71f + 2.3f * ph));
    *az = pl.swingRad * (0.62f * std::sin(t * 0.71f + 1.7f * ph) + 0.38f * std::sin(t * 1.53f + 0.6f * ph));
    // A SPIDER WEB BILLOWS, as the pines' do (user 2026-10-27: "the spider webs in caves dont sway in the wind ... make
    // them match the webs in the pine forest" -- TreeStream's web: pushed THROUGH its face, never along itself, a slow
    // draught and a quick 2-3.5 Hz flutter as strong): about the axis in its sheet, from its top
    if (pl.kind == cave::Out::kFloraWeb) {
        const float flutHz = 2.0f + 1.5f * (ph / 6.2831853f);
        const float lean = pl.swingRad * (0.7f * std::sin(t * 0.9f + ph) + 0.3f * std::sin(t * 1.9f + 2.1f * ph)) +
                           0.35f * pl.swingRad * std::sin(6.2831853f * flutHz * t + 1.3f * ph);
        const bool thinX = pl.web >= 0 ? pl.webThinX : pl.bw <= pl.bd;   // (its face's normal: the web's thin side)
        *ax = thinX ? 0.0f : lean, *az = thinX ? -lean : 0.0f;
    }
}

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
            if (pl.gone) {   // (cut to nothing by a tool -- caveDig)
                if (all) world_.publishProp(s, false, pl.model, pl.sx, pl.sy, pl.sz, Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0), Vec3(0, 1, 0),
                                            Vec3(0, 0, 1), false);
                continue;
            }
            const double dx = pl.cx - px, dz = pl.cz - pz;
            const bool nearYou = dx * dx + dz * dz < double(kCaveFloraNearM * kCaveFloraNearM);
            if (!nearYou && !all && world_.flyerAt(s, nullptr, nullptr)) continue;
            // the two small angles: about x (a lean along z) and about z (a lean along x)
            static const bool kStill = std::getenv("V2_CAVE_NO_SWAY") != nullptr;   // (a measuring switch: the sway's part in what the eye sees)
            if (kStill && !all && world_.flyerAt(s, nullptr, nullptr)) continue;
            float ax = 0.0f, az = 0.0f;
            if (nearYou && !kStill) caveFloraLean(pl, t, &ax, &az);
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
    case cave::kCoal: case cave::kCoalShine: case cave::kIronRust: case cave::kIronOrange: case cave::kIronDark:
    case cave::kGold: case cave::kGoldShine: case cave::kGoldDark:
    case cave::kAmethystDark: case cave::kAmethyst: case cave::kAmethystLight: case cave::kAmethystTip:
    case cave::kDiamondDark: case cave::kDiamond: case cave::kDiamondLight: case cave::kDiamondTip:
    case cave::kStalTan: case cave::kStalTanDark: case cave::kStalTanLight: case cave::kStalTanDeep:
        return mat::STONE_0;
    case cave::kMossDark: case cave::kMoss: case cave::kMossBright: return mat::MOSS;
    default: return mat::DIRT;
    }
}
bool caveIsOre(uint8_t v) {   // (coal, iron, gold and the diamond ore: not for the fist)
    return (v >= cave::kCoal && v <= cave::kIronDark) || (v >= cave::kGold && v <= cave::kGoldDark) ||
           (v >= cave::kDiamondDark && v <= cave::kDiamondTip);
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
        // A PLANT in the air before the rock (user 2026-10-27: "let the player take chunks out of the vines or anything
        // else in the caves"): any tool or the hand. WHERE IT IS DRAWN -- the ray taken into the plant's own swayed frame
        // (caveFloraLean, tickCaveFlora's) and marched through its voxels, not its rest pose: a vine's sway is 20 cm at its
        // foot, and a web billows (user 2026-10-27: "sometimes when I hit the spider web it does not register" -- "double
        // check the accuracy of the tools and hand"). A SPIDER WEB is struck anywhere on its sheet, gaps and all, as the
        // pines' web is on its disc (strikeWeb): it is 1 voxel thick and mostly air
        int plantPi = -1, plantX = 0, plantY = 0, plantZ = 0;
        float plantDist = best;
        {
            const float tNow = float(simMs_ * 0.001);
            for (int pi = 0; pi < int(c.plants.size()); ++pi) {
                const CaveLive::Plant &pl = c.plants[size_t(pi)];
                if (pl.gone || pl.model < 0) continue;
                const Vec3 mid(float(pl.cx - ox), clip_.datumY + pl.cy, float(pl.cz - oz));
                const float half = 0.5f * VOXEL_M * std::sqrt(float(pl.bw * pl.bw + pl.bd * pl.bd + pl.bh * pl.bh)) + 0.3f;
                const Vec3 em = mid - eye;
                const float along = dot(em, dir);
                if (along < -half || along > plantDist + half) continue;
                const Vec3 perp = em - dir * along;
                if (dot(perp, perp) > half * half) continue;
                float lx = 0.0f, lz = 0.0f;
                caveFloraLean(pl, tNow, &lx, &lz);
                const float cxr = std::cos(lx), sxr = std::sin(lx), czr = std::cos(lz), szr = std::sin(lz);
                const Vec3 rgt(czr, szr, 0.0f), upv(-szr * cxr, czr * cxr, sxr), inn(szr * sxr, -czr * sxr, cxr);
                const Vec3 piv(float(pl.px - ox), clip_.datumY + pl.py, float(pl.pz - oz));
                const Vec3 e0 = piv + Vec3(dot(rgt, eye - piv), dot(upv, eye - piv), dot(inn, eye - piv));
                const Vec3 d0(dot(rgt, dir), dot(upv, dir), dot(inn, dir));
                // (a rest-frame point -> the cave model's voxel)
                auto cell = [&](const Vec3 &p, int *X, int *Y, int *Z) {
                    *X = int(std::floor((double(p.x) + ox) / double(VOXEL_M) - double(c.ci0)));
                    *Y = int(std::floor(double(p.y - clip_.datumY) / double(VOXEL_M) - double(c.baseVox)));
                    *Z = int(std::floor((double(p.z) + oz) / double(VOXEL_M) - double(c.cj0)));
                };
                if (pl.kind == cave::Out::kFloraWeb) {   // (...and its threads by the march below too: edge-on, a sheet is never crossed)
                    const bool thinX = pl.web >= 0 ? pl.webThinX : pl.bw <= pl.bd;
                    const double plane = thinX ? (double(c.ci0) + pl.bx0 + 0.5 * pl.bw) * double(VOXEL_M) - ox
                                               : (double(c.cj0) + pl.bz0 + 0.5 * pl.bd) * double(VOXEL_M) - oz;
                    const float dn = thinX ? d0.x : d0.z, en = thinX ? e0.x : e0.z;
                    const float tw = std::fabs(dn) < 1e-5f ? -1.0f : float((plane - double(en)) / double(dn));
                    if (tw >= 0.0f && tw < plantDist) {
                        int X, Y, Z;
                        cell(e0 + d0 * tw, &X, &Y, &Z);
                        // (on its sheet: inside its box's ellipse, with a pad)
                        const float u = thinX ? (float(Z - pl.bz0) + 0.5f) / float(pl.bd) - 0.5f : (float(X - pl.bx0) + 0.5f) / float(pl.bw) - 0.5f;
                        const float w = (float(Y - pl.by0) + 0.5f) / float(pl.bh) - 0.5f;
                        if (u * u + w * w <= 0.3f) {
                            plantPi = pi, plantDist = tw;
                            plantX = std::clamp(X, pl.bx0, pl.bx0 + pl.bw - 1), plantY = std::clamp(Y, pl.by0, pl.by0 + pl.bh - 1);
                            plantZ = std::clamp(Z, pl.bz0, pl.bz0 + pl.bd - 1);
                        }
                    }
                }
                // (its voxels: 2.5 cm steps, a quarter voxel -- the march finds a 1-voxel strand at any angle)
                for (float st = std::max(0.0f, along - half); st < std::min(plantDist, along + half); st += 0.025f) {
                    int X, Y, Z;
                    cell(e0 + d0 * st, &X, &Y, &Z);
                    const auto it = c.plantAt.find(CaveLive::plantKey(X, Y, Z));
                    if (it == c.plantAt.end() || it->second != pi) continue;
                    plantPi = pi, plantDist = st, plantX = X, plantY = Y, plantZ = Z;
                    break;
                }
            }
        }
        auto hitPlant = [&]() {
            *s = Swing{};
            s->hit = true;
            s->kind = Swing::Ground;
            s->dist = plantDist;
            s->point = eye + dir * plantDist;
            // (the amethyst is stone, to the ear as to the chunk; a MUSHROOM is the woods' mushroom -- its bounce's boing,
            //  as app_capture's mushHit plays for any bouncy solid (user 2026-10-27: "mushroom are not playing the right
            //  sound either when being hit"); every other plant leaves)
            const uint8_t pk = c.plants[size_t(plantPi)].kind;
            const bool crystal = pk == cave::Out::kFloraCrystal, shroom = pk == cave::Out::kFloraShroom;
            s->material = crystal ? mat::STONE_0 : mat::GRASS_0;
            s->anyTool = true, s->soft = !crystal, s->foliage = !crystal && !shroom;
            s->solid.bouncy = shroom;
            s->eye = eye, s->dir = dir, s->reach = swingReachM(dir);
            caveHit_.on = true, caveHit_.cave = int(ci), caveHit_.x = plantX, caveHit_.y = plantY, caveHit_.z = plantZ;
            caveHit_.plant = plantPi;
            caveHit_.point = s->point;
        };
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
                    if (plantPi >= 0 && plantDist <= dist) break;   // (a plant before the rock: below)
                    if (s->hit && dist >= s->dist) break;
                    *s = Swing{};
                    s->hit = true;
                    s->kind = Swing::Ground;
                    s->dist = dist;
                    s->point = eye + dir * dist;
                    s->material = caveMatOf(v);
                    s->anyTool = true;   // (every tool works the cave: "let me use all the stone tools")
                    s->ore = caveIsOre(v);   // ...but not the bare hand its ore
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
        if (plantPi >= 0 && (!s->hit || plantDist < s->dist)) {
            hitPlant();
            return;
        }
    }
}

bool ForestApp::caveDig(int r, std::vector<uint8_t> *spoil, int *n, Vec3 *at, bool ore, uint32_t *spoilBase) {
    if (!caveHit_.on || caveHit_.cave < 0 || caveHit_.cave >= int(caves_.size()) || r < 0) return false;
    CaveLive &c = caves_[size_t(caveHit_.cave)];
    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    const int cx = caveHit_.x, cy = caveHit_.y, cz = caveHit_.z;
    // THE CHUNK IN THE ROCK'S OWN COLOURS (user 2026-10-27: "when mining the ores with the pick, the chunks are grey
    // instead of the ore color"): the hit tile's table and its entry -> id map, as a chip keeps its body's (debrisMatBase).
    // An entry that tile does not hold (a bite across into the next) falls back to its stuff's material, the old grey
    const std::vector<uint8_t> *ids = nullptr;
    {
        const int ti = (cx / kCaveTile) + (cz / kCaveTile) * c.tilesX;
        if (ti >= 0 && ti < int(c.tiles.size()) && c.tiles[size_t(ti)].model >= 0 && !c.tiles[size_t(ti)].ids.empty()) {
            ids = &c.tiles[size_t(ti)].ids;
            if (spoilBase) *spoilBase = world_.flyerMatBase(c.tiles[size_t(ti)].model);
        }
    }
    auto spoilOf = [&](uint8_t v) { return ids && v < ids->size() && (*ids)[v] ? (*ids)[v] : caveMatOf(v); };
    caveDigOre_ = 0;
    const int side = 2 * r + 1;
    spoil->assign(size_t(side) * size_t(side) * size_t(side), mat::AIR);
    *n = side;
    *at = Vec3(float((double(c.ci0 + cx) + 0.5) * double(VOXEL_M) - ox), clip_.datumY + (float(c.baseVox + cy) + 0.5f) * VOXEL_M,
               float((double(c.cj0 + cz) + 0.5) * double(VOXEL_M) - oz));
    // A PLANT'S BITE (user 2026-10-27: "let the player take chunks out of the vines or anything else in the caves"): its
    // voxels within the bite out of it -- the chunk in its own colours (its model's table and ids, kept: only the mesh is
    // made again, as a tile's) -- and the plant meshed again at once (a few hundred voxels), or hidden once nothing is left
    if (caveHit_.plant >= 0 && caveHit_.plant < int(c.plants.size())) {
        const int pi = caveHit_.plant;
        CaveLive::Plant &pl = c.plants[size_t(pi)];
        if (pl.gone || pl.model < 0) return false;
        // A PLANT'S VOXELS AS A BODY where they hang (model cells; its own colours, its own table) -- the cut-loose rock
        // piece's way below, for a plant: the web whole, a vine's foot, a crystal's tip
        const uint32_t plantBase = world_.flyerMatBase(pl.model);
        auto plantBody = [&](const std::vector<std::array<int, 3>> &cells, uint8_t takesAs, float absorbR) -> int {
            if (cells.empty() || !physics_.available()) return -1;
            int lo[3] = {INT_MAX, INT_MAX, INT_MAX}, hi[3] = {INT_MIN, INT_MIN, INT_MIN};
            for (const auto &q : cells)
                for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], q[a]), hi[a] = std::max(hi[a], q[a]);
            const int nn = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) + 1;
            std::vector<uint8_t> vol(size_t(nn) * size_t(nn) * size_t(nn), mat::AIR);
            for (const auto &q : cells) {
                const size_t li = size_t(q[0] - pl.bx0) + size_t(q[2] - pl.bz0) * size_t(pl.bw) + size_t(q[1] - pl.by0) * size_t(pl.bw) * size_t(pl.bd);
                const uint8_t v = li < pl.m.size() ? pl.m[li] : 0;
                vol[size_t(q[0] - lo[0]) + size_t(q[2] - lo[2]) * size_t(nn) + size_t(q[1] - lo[1]) * size_t(nn) * size_t(nn)] =
                    v < pl.ids.size() && pl.ids[v] ? pl.ids[v] : mat::GRASS_0;
            }
            const Vec3 mid(float((double(c.ci0 + lo[0]) + 0.5 * double(nn)) * double(VOXEL_M) - ox),
                           clip_.datumY + (float(c.baseVox + lo[1]) + 0.5f * float(nn)) * VOXEL_M,
                           float((double(c.cj0 + lo[2]) + 0.5 * double(nn)) * double(VOXEL_M) - oz));
            const Vec3 still(0.0f, 0.0f, 0.0f);
            return world_.spawnDebris(physics_, vol, nn, mid, still, still, simMs_, 0.0f, nullptr, takesAs, absorbR, plantBase,
                                      /*severed=*/false);
        };
        // A SPIDER WEB GOES WHOLE AT ONE BLOW, as the trees' do, and its silk is STRING. IN PIECES AT ONCE (user
        // 2026-10-27: "they dont drop anything, just dissapear" -> "when I hit it with my hand, it fell down in tact, then
        // clipped through the floor"): a cut REED's way (app_room's cutReed) -- one soft body, marked string, shattered
        // on the blow itself (shatterFelled now, not a felled body's queued break that can wait and fall whole: a sheet
        // one voxel thick went through the floor), each piece falling and string when the hand takes it
        if (pl.kind == cave::Out::kFloraWeb) {
            // (EVERY PATCH OF IT -- the web is in pieces since 2026-10-27, Plant::web -- one body: the struck patch's
            //  model and table carry it, the cells the patches' together)
            std::vector<std::array<int, 3>> cells;
            std::vector<int> patches;
            for (int qi = 0; qi < int(c.plants.size()); ++qi) {
                CaveLive::Plant &pq = c.plants[size_t(qi)];
                if (qi != pi && (pl.web < 0 || pq.web != pl.web || pq.gone)) continue;
                patches.push_back(qi);
            }
            std::vector<uint8_t> merged;   // (each cell's entry, through the patch it came from -- plantBody reads pl.m)
            for (int qi : patches) {
                const CaveLive::Plant &pq = c.plants[size_t(qi)];
                for (int y = 0; y < pq.bh; ++y)
                    for (int z = 0; z < pq.bd; ++z)
                        for (int x = 0; x < pq.bw; ++x)
                            if (pq.m[size_t(x) + size_t(z) * size_t(pq.bw) + size_t(y) * size_t(pq.bw) * size_t(pq.bd)])
                                cells.push_back({pq.bx0 + x, pq.by0 + y, pq.bz0 + z});
            }
            // (plantBody reads the voxels through the struck patch's box: the whole web's box and voxels in it for this)
            {
                int lo[3] = {INT_MAX, INT_MAX, INT_MAX}, hi[3] = {INT_MIN, INT_MIN, INT_MIN};
                for (const auto &q : cells)
                    for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], q[a]), hi[a] = std::max(hi[a], q[a]);
                if (!cells.empty()) {
                    const int bw = hi[0] - lo[0] + 1, bh = hi[1] - lo[1] + 1, bd = hi[2] - lo[2] + 1;
                    merged.assign(size_t(bw) * size_t(bh) * size_t(bd), 0);
                    for (int qi : patches) {
                        const CaveLive::Plant &pq = c.plants[size_t(qi)];
                        for (int y = 0; y < pq.bh; ++y)
                            for (int z = 0; z < pq.bd; ++z)
                                for (int x = 0; x < pq.bw; ++x)
                                    if (const uint8_t v = pq.m[size_t(x) + size_t(z) * size_t(pq.bw) + size_t(y) * size_t(pq.bw) * size_t(pq.bd)])
                                        merged[size_t(pq.bx0 + x - lo[0]) + size_t(pq.bz0 + z - lo[2]) * size_t(bw) +
                                               size_t(pq.by0 + y - lo[1]) * size_t(bw) * size_t(bd)] = v;
                    }
                    pl.bx0 = lo[0], pl.by0 = lo[1], pl.bz0 = lo[2], pl.bw = bw, pl.bh = bh, pl.bd = bd;
                    pl.m = merged;
                }
            }
            const int body = plantBody(cells, uint8_t(kDebrisSoft), kAbsorbNever);
            int made = 0;
            if (body >= 0) {
                world_.markString(body);   // (before the shatter: the pieces inherit it)
                world_.setFellWhy("a cave web broken");
                made = world_.shatterFelled(physics_, body, simMs_, 24);
            }
            for (const auto &q : cells) c.plantAt.erase(CaveLive::plantKey(q[0], q[1], q[2]));
            for (int qi : patches) {
                CaveLive::Plant &pq = c.plants[size_t(qi)];
                std::fill(pq.m.begin(), pq.m.end(), uint8_t(0));
                pq.gone = true;
            }
            for (const CaveLive::WebAt &wa : c.webAt) {   // ...AND ITS SPIDER DROPS DEAD, as the pines' (breakWebAt): a cave
                if (wa.plant < 0 || wa.plant >= int(c.plants.size())) continue;   // web's key is (-1 - cave, its first patch)
                if (wa.plant != pi && (pl.web < 0 || c.plants[size_t(wa.plant)].web != pl.web)) continue;
                const auto sp = spiders_.find({int64_t(-1 - caveHit_.cave), int32_t(wa.plant)});
                if (sp != spiders_.end()) sp->second.falling = true, sp->second.vy = 0.0f;
            }
            if (body < 0) world_.giveVox(kVkString, uint64_t(cells.size()));   // (no debris slot free: the silk straight to the memory)
            caveFloraOX_ = 1e30;   // (hidden next tick)
            std::printf("  caves    a spider web broken: %zu silk voxels, %d piece(s)%s\n", cells.size(), made,
                        body < 0 ? " -- no slot, credited" : made ? "" : " -- whole (the shatter refused)");
            return true;   // (the spoil all air: no chunk of its own -- the pieces are the web's)
        }
        if (spoilBase) *spoilBase = plantBase;
        int taken = 0;
        for (int dy = -r; dy <= r; ++dy)
            for (int dz = -r; dz <= r; ++dz)
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx * dx + dy * dy + dz * dz > r * r) continue;
                    const int X = cx + dx, Y = cy + dy, Z = cz + dz;
                    const auto it = c.plantAt.find(CaveLive::plantKey(X, Y, Z));
                    if (it == c.plantAt.end() || it->second != pi) continue;
                    const size_t li = size_t(X - pl.bx0) + size_t(Z - pl.bz0) * size_t(pl.bw) + size_t(Y - pl.by0) * size_t(pl.bw) * size_t(pl.bd);
                    const uint8_t v = li < pl.m.size() ? pl.m[li] : 0;
                    c.plantAt.erase(it);
                    if (!v) continue;
                    (*spoil)[size_t(dx + r) + size_t(dz + r) * size_t(side) + size_t(dy + r) * size_t(side) * size_t(side)] =
                        v < pl.ids.size() && pl.ids[v] ? pl.ids[v] : mat::GRASS_0;
                    pl.m[li] = 0;
                    caveUnwalk(c, X, Y, Z);   // (a crystal's voxel was solid to the walk: its hitbox goes with it)
                    ++taken;
                }
        if (!taken) return false;
        // ...AND WHAT THE BITE CUT OFF FALLS (user 2026-10-27: "NOW WHEN i HIT VINES, THEY DONT FALL" -- "also the crystals
        // are not subject to gravity when cut off"; the stalactite's rule, below: what leaves the static world is a body).
        // Flooded from what holds it -- the row it grows from (a hanger's top, a plant's foot), and for a CRYSTAL any voxel
        // against the rock it grew out of -- each piece that reaches none leaves the plant as a body where it hung
        {
            const bool hangs = pl.kind == cave::Out::kFloraVine || pl.kind == cave::Out::kFloraBlossom;
            const bool crystal = pl.kind == cave::Out::kFloraCrystal;
            const int rootY = int(std::lround(double(pl.py) / double(VOXEL_M))) - c.baseVox - (hangs ? 1 : 0);
            const size_t W = size_t(pl.bw), D = size_t(pl.bd);
            auto li = [&](int x, int y, int z) { return size_t(x) + size_t(z) * W + size_t(y) * W * D; };
            auto rock = [&](int X, int Y, int Z) {
                if (X < 0 || Y < 0 || Z < 0 || X >= c.sx || Y >= c.sy || Z >= c.sz) return false;
                return c.vox[size_t(X) + size_t(Z) * size_t(c.sx) + size_t(Y) * size_t(c.sx) * size_t(c.sz)] != 0;
            };
            std::vector<uint8_t> mark(pl.m.size(), 0);   // 1 held
            std::vector<std::array<int, 3>> q;
            for (int y = 0; y < pl.bh; ++y)
                for (int z = 0; z < pl.bd; ++z)
                    for (int x = 0; x < pl.bw; ++x) {
                        if (!pl.m[li(x, y, z)]) continue;
                        const int X = pl.bx0 + x, Y = pl.by0 + y, Z = pl.bz0 + z;
                        bool root = Y == rootY;
                        if (!root && crystal)
                            root = rock(X + 1, Y, Z) || rock(X - 1, Y, Z) || rock(X, Y + 1, Z) || rock(X, Y - 1, Z) || rock(X, Y, Z + 1) ||
                                   rock(X, Y, Z - 1);
                        if (root) mark[li(x, y, z)] = 1, q.push_back({x, y, z});
                    }
            auto flood = [&](std::vector<std::array<int, 3>> &list, uint8_t tag) {
                for (size_t k = 0; k < list.size(); ++k)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dz = -1; dz <= 1; ++dz)
                            for (int dx = -1; dx <= 1; ++dx) {
                                const int x = list[k][0] + dx, y = list[k][1] + dy, z = list[k][2] + dz;
                                if (x < 0 || y < 0 || z < 0 || x >= pl.bw || y >= pl.bh || z >= pl.bd) continue;
                                const size_t j2 = li(x, y, z);
                                if (!pl.m[j2] || mark[j2]) continue;
                                mark[j2] = tag, list.push_back({x, y, z});
                            }
            };
            if (!q.empty()) flood(q, 1);
            int pieces = 0;
            uint8_t tag = 2;
            for (int y = 0; y < pl.bh; ++y)
                for (int z = 0; z < pl.bd; ++z)
                    for (int x = 0; x < pl.bw; ++x) {
                        if (!pl.m[li(x, y, z)] || mark[li(x, y, z)]) continue;
                        std::vector<std::array<int, 3>> piece{{x, y, z}};
                        mark[li(x, y, z)] = tag;
                        flood(piece, tag);
                        tag = uint8_t(tag == 255 ? 2 : tag + 1);
                        std::vector<std::array<int, 3>> cells;
                        for (const auto &pc : piece) cells.push_back({pl.bx0 + pc[0], pl.by0 + pc[1], pl.bz0 + pc[2]});
                        const int body = plantBody(cells, crystal ? uint8_t(kDebrisStone) : uint8_t(kDebrisSoft), kAbsorbAnywhere);
                        if (body >= 0) {
                            if (!crystal && pl.kind != cave::Out::kFloraShroom) world_.markFoliage(body);   // (a leaf's, to the memory)
                            physics_.markGroundChip(world_.debrisBody(body));   // (its floor the cave's -- bodyCaveTopVox)
                        }
                        for (const auto &pc : piece) {
                            c.plantAt.erase(CaveLive::plantKey(pl.bx0 + pc[0], pl.by0 + pc[1], pl.bz0 + pc[2]));
                            pl.m[li(pc[0], pc[1], pc[2])] = 0;
                            caveUnwalk(c, pl.bx0 + pc[0], pl.by0 + pc[1], pl.bz0 + pc[2]);   // (the fallen piece's hitbox off the wall)
                        }
                        ++pieces;
                    }
            if (pieces) std::printf("  caves    a plant cut: %d piece(s) of it cut loose and falling\n", pieces);
        }
        bool any = false;
        for (uint8_t v : pl.m) any = any || v != 0;
        if (!any) {
            pl.gone = true;   // (tickCaveFlora hides its slot)
        } else if (!pl.ids.empty()) {
            VoxModel pm;
            pm.sx = pl.bw, pm.sy = pl.bd, pm.sz = pl.bh;
            pm.m = pl.m;
            const VoxMesh mesh = meshAsset(toWorldWhole(pm), pl.ids, VOXEL_M);
            if (mesh.triCount() > 0) world_.replaceFlyerMesh(pl.model, mesh), world_.requestTlasRebuild();
            else pl.gone = true;
        }
        caveFloraOX_ = 1e30;   // (every plant published again next tick -- the cut one with its new mesh, or hidden)
        return true;
    }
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
    bool gemTaken = false;   // (a diamond's gem in the bite: its light asked again at the end -- caveDiamondLightsOut)
    for (int dy = -r; dy <= r; ++dy)
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy + dz * dz > r * r) continue;
                const int x = cx + dx, y = cy + dy, z = cz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= c.sx || y >= c.sy || z >= c.sz) continue;
                const size_t i = size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * size_t(c.sx) * size_t(c.sz);
                const uint8_t v = c.vox[i];
                if (!v || !diggable(x, y, z) || (!ore && caveIsOre(v))) continue;   // (the fist's bite leaves the ore in)
                (*spoil)[size_t(dx + r) + size_t(dz + r) * size_t(side) + size_t(dy + r) * size_t(side) * size_t(side)] = spoilOf(v);
                // (COAL TO THE MEMORY when its chunk is taken: its id on this tile's table noted -- the torch's recipe)
                if ((v == cave::kCoal || v == cave::kCoalShine) && spoilBase && *spoilBase) world_.noteCoalId(*spoilBase, spoilOf(v));
                caveDigOre_ += (v >= cave::kCoal && v <= cave::kAmethystTip) || (v >= cave::kGold && v <= cave::kGoldDark) ||
                               (v >= cave::kDiamondDark && v <= cave::kDiamondTip);
                gemTaken = gemTaken || (v >= cave::kDiamond && v <= cave::kDiamondTip);
                c.vox[i] = 0;
                if (i < c.walk.size()) c.walk[i] = 0;
                tiles.insert((x / kCaveTile) + (z / kCaveTile) * c.tilesX);
                cols.insert({x, z});
                ++taken;
            }
    if (!taken) return false;
    // ...AND WHAT THE BITE LEFT HANGING FALLS (user 2026-10-27: "when the stalagtites break away from the cieling caused
    // by the player it should be subjected to gravity but instead it floats in the air" -- the rule: what leaves the
    // static world is a body). From the rock round the bite, a flood through the cave's voxels: a piece of under
    // kLooseMax voxels that never reaches the cave's rock beyond (its column's first or last voxel: past them is the hill)
    // is cut loose -- out of the cave, a body where it hung, in the rock's own colours
    {
        constexpr size_t kLooseMax = 4000;
        const size_t plane = size_t(c.sx) * size_t(c.sz);
        auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(z) * size_t(c.sx) + size_t(y) * plane; };
        std::unordered_set<size_t> anchored;
        const int rr = r + 2;
        for (int dy = -rr; dy <= rr; ++dy)
            for (int dz = -rr; dz <= rr; ++dz)
                for (int dx = -rr; dx <= rr; ++dx) {
                    const int sx0 = cx + dx, sy0 = cy + dy, sz0 = cz + dz;
                    if (sx0 < 0 || sy0 < 0 || sz0 < 0 || sx0 >= c.sx || sy0 >= c.sy || sz0 >= c.sz || !c.vox[idx(sx0, sy0, sz0)]) continue;
                    if (anchored.count(idx(sx0, sy0, sz0))) continue;
                    std::vector<std::array<int, 3>> piece{{sx0, sy0, sz0}};
                    std::unordered_set<size_t> seen{idx(sx0, sy0, sz0)};
                    bool held = false;
                    for (size_t q = 0; q < piece.size() && !held; ++q) {
                        const auto p = piece[q];
                        const size_t col = size_t(p[0]) + size_t(p[2]) * size_t(c.sx);
                        // (its column's end: the hill's rock past it -- or the ground under a dug one)
                        if (c.colKind[col] != 0 && (p[1] <= c.colLo[col] || (c.colKind[col] == 1 && p[1] >= c.colHi[col]))) held = true;
                        if (piece.size() > kLooseMax) held = true;
                        static const int kN[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
                        for (const auto &d : kN) {
                            const int X = p[0] + d[0], Y = p[1] + d[1], Z = p[2] + d[2];
                            if (X < 0 || Y < 0 || Z < 0 || X >= c.sx || Y >= c.sy || Z >= c.sz) { held = true; continue; }
                            const size_t j = idx(X, Y, Z);
                            if (!c.vox[j] || seen.count(j)) continue;
                            if (anchored.count(j)) { held = true; continue; }
                            seen.insert(j), piece.push_back({X, Y, Z});
                        }
                    }
                    if (held) {
                        static const bool kLooseLog = std::getenv("V2_CAVE_LOOSE_LOG") != nullptr;   // (a test's switch)
                        if (kLooseLog && piece.size() < kLooseMax)
                            std::printf("  caves    loose check: a piece of %zu voxels held (its column's end, or the box's)\n", piece.size());
                        anchored.insert(seen.begin(), seen.end());
                        continue;
                    }
                    // CUT LOOSE: its box, a cube of its ids (the chunk's own layout -- x + z*n + y*n*n), a body there
                    int lo[3] = {INT_MAX, INT_MAX, INT_MAX}, hi[3] = {INT_MIN, INT_MIN, INT_MIN};
                    for (const auto &p : piece)
                        for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
                    const int nn = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) + 1;
                    std::vector<uint8_t> vol(size_t(nn) * size_t(nn) * size_t(nn), mat::AIR);
                    for (const auto &p : piece) {
                        const size_t j = idx(p[0], p[1], p[2]);
                        vol[size_t(p[0] - lo[0]) + size_t(p[2] - lo[2]) * size_t(nn) + size_t(p[1] - lo[1]) * size_t(nn) * size_t(nn)] =
                            spoilOf(c.vox[j]);
                        c.vox[j] = 0;
                        if (j < c.walk.size()) c.walk[j] = 0;
                        tiles.insert((p[0] / kCaveTile) + (p[2] / kCaveTile) * c.tilesX);
                        cols.insert({p[0], p[2]});
                    }
                    // (the cube's middle: the piece's corner + half the cube, in LOCAL metres)
                    const Vec3 mid(float((double(c.ci0 + lo[0]) + 0.5 * double(nn)) * double(VOXEL_M) - ox),
                                   clip_.datumY + (float(c.baseVox + lo[1]) + 0.5f * float(nn)) * VOXEL_M,
                                   float((double(c.cj0 + lo[2]) + 0.5 * double(nn)) * double(VOXEL_M) - oz));
                    const int slot = world_.spawnDebris(physics_, vol, nn, mid, Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 0.0f), simMs_,
                                                        0.0f, nullptr, kDebrisStone, kAbsorbAnywhere,
                                                        spoilBase ? *spoilBase : 0u);
                    if (slot >= 0) physics_.markGroundChip(world_.debrisBody(slot));   // (its floor the cave's -- bodyCaveTopVox)
                    std::printf("  caves    a piece of %zu voxels cut loose and falling\n", piece.size());
                }
    }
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
        if (ti >= 0 && ti < int(c.tiles.size())) caveTileRemesh(c, ti);
    // ...AND A DIAMOND MINED OUT GOES DARK (user 2026-10-28: "when mining the diamond, the leds should go out when the
    // diamond is mined"): every cyan light (tint 2) within 4 m of the bite asks the rock within kGemReachVox of it for a
    // gem still there -- none, and it is taken out of the cave's lights (publishCaveLights reads them every frame)
    if (gemTaken) {
        for (size_t li = 0; li < c.lights.size();) {
            if (li >= c.lightTint.size() || c.lightTint[li] != 2) { ++li; continue; }
            const int lx = int(std::floor(c.lights[li][0] / VOXEL_M)) - int(c.ci0), lz = int(std::floor(c.lights[li][2] / VOXEL_M)) - int(c.cj0);
            const int ly = int(std::floor(c.lights[li][1])) - c.baseVox;
            if ((lx - cx) * (lx - cx) + (ly - cy) * (ly - cy) + (lz - cz) * (lz - cz) > 40 * 40) { ++li; continue; }
            // (MINED: under half of the gems it saw when grown -- THOSE voxels, what you see as the diamond -- still there.
            //  Counting what is in sight now did not work: a dig into the vein opens buried gems, and the count rose)
            const std::vector<uint32_t> *was = li < c.lightGems.size() ? &c.lightGems[li] : nullptr;
            int still = 0;
            if (was)
                for (uint32_t q : *was)
                    if (q < c.vox.size() && c.vox[q] >= cave::kDiamond && c.vox[q] <= cave::kDiamondTip) ++still;
            const int grown = was ? int(was->size()) : 0;
            if (grown > 0 && 2 * still >= grown) {
                std::printf("  caves    a diamond's light stays on: %d of its %d gem voxels left\n", still, grown);
                ++li;
                continue;
            }
            std::printf("  caves    a diamond mined out: its light goes dark\n");
            c.lights.erase(c.lights.begin() + std::ptrdiff_t(li));
            c.lightTint.erase(c.lightTint.begin() + std::ptrdiff_t(li));
            if (li < c.lightGems.size()) c.lightGems.erase(c.lightGems.begin() + std::ptrdiff_t(li));
        }
    }
    return true;
}

// A CAVE WEB BREAKS AT ANY BLOW (user 2026-10-27: "iM HITTING THE spider web with my torch and its doing nothing. make sure
// the spider web brakes no matter what is hitting it"): a web is a plant every TOOL takes (Swing::anyTool), but a held
// thing that takes nothing -- the torch, the flint and steel, the compass -- was refused before the dig. As the trees'
// webs (strikeWeb, called beside it): the swing on a web breaks it whole, whatever is in the hand
bool ForestApp::caveStrikeWeb() {
    if (!caveHit_.on || caveHit_.plant < 0 || caveHit_.cave < 0 || caveHit_.cave >= int(caves_.size())) return false;
    const CaveLive &c = caves_[size_t(caveHit_.cave)];
    if (caveHit_.plant >= int(c.plants.size())) return false;
    const CaveLive::Plant &pl = c.plants[size_t(caveHit_.plant)];
    if (pl.kind != cave::Out::kFloraWeb || pl.gone) return false;
    std::vector<uint8_t> spoil;
    int n = 0;
    Vec3 at(0.0f, 0.0f, 0.0f);
    if (!caveDig(1, &spoil, &n, &at)) return false;   // (caveDig's web branch: whole, in pieces, its silk string)
    toolSfx_.loosed();
    caveHit_ = CaveHit{};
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
    // (its seen faces only, as caveTileBuild -- the input copied here, the mesh made on the worker)
    t.meshF = std::async(std::launch::async, [in = caveTileInput(c, t.x0, t.y0, t.z0, t.w, t.h, t.d), ids = t.ids]() {
        return meshCaveTile(in, ids);
    });
}

void ForestApp::pumpCaveMeshes() {
    for (CaveLive &c : caves_)
        for (int ti = 0; ti < int(c.tiles.size()); ++ti) {
            CaveLive::Tile &t = c.tiles[size_t(ti)];
            if (!t.meshF.valid() || t.meshF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
            const VoxMesh mesh = t.meshF.get();
            if (mesh.triCount() > 0) {
                if (t.shared) {   // (a kit tile's first blow: its own model now -- the kit's is every other cave's too)
                    const int own = caveTileBase_ >= 0 ? world_.cloneFlyerMesh(caveTileBase_, mesh, t.w, t.h, t.d) : -1;
                    if (own >= 0) {
                        t.model = own, t.shared = false, t.rot = 0, t.msx = t.w, t.msy = t.h, t.msz = t.d;
                        world_.assignModelTables();
                    }
                } else {
                    world_.replaceFlyerMesh(t.model, mesh);
                }
                world_.requestTlasRebuild();
                caveTilePublish(c, ti);   // (the slot's instance takes the new structure)
            } else {   // dug to nothing
                if (t.slot >= 0) world_.publishProp(kCaveSlot0 + t.slot, false, t.model, t.msx, t.msy, t.msz, Vec3(0.0f, -1.0e4f, 0.0f), Vec3(1, 0, 0),
                                   Vec3(0, 1, 0), Vec3(0, 0, 1), false);
            }
            if (t.again) caveTileRemesh(c, ti);
        }
}

}   // namespace v2
