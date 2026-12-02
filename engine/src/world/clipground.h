// ---------------------------------------------------------------------------
// clipground.h -- THE GROUND AS A CLIPMAP OF COLUMN GRIDS, STREAMED (the
// streaming test, user 2026-10-09: "could we do a small test run of streaming
// vs doing the entire us at once?" -> "yes", then "really do all of this").
//
// The column prototype (BROKEN commit b2aeb410, world/ground.*) was ONE 1 km
// tile of 10 cm columns, built at load. This is the same ground -- a height per
// column, traced directly by TraceGround.slang, nothing meshed, no structure
// built -- as NINE nested square grids round the eye, each 2048 columns a side
// and each column twice the last level's: 10 cm, 20 cm, 40 cm ... 25.6 m, out
// to 52 km. Every level is one slice of a texture array (a fixed ~200 MB, how
// far you go does not matter), with its own max-mip pyramid for the walk.
//
// TOROIDAL: a level's slice holds world column w at texel (w mod 2048), so a
// level that moves keeps every column it still covers where it is, and only
// the STRIP the move uncovered is built and sent -- kStep columns at a time
// (1/16 of a slice), its max-mips refreshed from a CPU mirror of the slice on
// the worker. The main thread uploads the changed rectangles only (~1.4 MB a
// step, was 22 MB a slice). The walk reads mips in the WORLD's own block grid
// (the corner's offset into an aligned 2048-block, gClipOff), so a max-mip
// block is a real world block wherever the slice has wrapped; a block that
// straddles the level's edge holds the far side's columns too, which only
// over-estimates it -- still a safe place to skip.
//
// RE-BASING: positions are LOCAL (float, near the eye); `originX/Z` (double)
// is the world point local (0, 0) stands on. The app re-bases by whole
// kRebaseM -- the clouds' own 4096 m tile, so the sky does not move, and a
// whole number of every level's columns, so nothing has to be rebuilt.
// ---------------------------------------------------------------------------
#pragma once

#include "core/vecmath.h"
#include "world/demtiles.h"
#include "world/rocktiles.h"
#include "world/bedtiles.h"
#include "world/place.h"

#include <limits>
#include <array>
#include <atomic>
#include <functional>
#include <chrono>
#include <future>
#include <unordered_map>
#include <condition_variable>
#include <memory>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <algorithm>
#include <vector>

#include "Core/API/Texture.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Buffer.h"

namespace v2 {

// a lidar crown, for the far forest (ClipGround::canopyCrowns, TreeStream::canopyIn)
struct CanopyCrown {
    float x = 0, z = 0, h = 0, r = 0;   // world metres: the trunk, its height, the crown's radius
    bool aspen = false;
};

struct ClipGround {
    static constexpr int kLevels = 9;
    static constexpr int kN = 2048;           // columns a side, every level
    static constexpr int kMips = 12;          // 2048 .. 1
    static constexpr int kStep = 128;         // a level moves this many of its columns at a time
    static constexpr float kCell0 = 0.1f;     // level 0's column: the 10 cm rule
    static constexpr float kFloorM = 20.0f;   // the datum sits this far under the lowest ground
    static constexpr double kRebaseM = 4096.0;   // see the note above
    static constexpr int kRockLevels = 4;     // the lidar rocks stand on levels 0..3 (10..80 cm columns)
    static float cellM(int k) { return kCell0 * float(1 << k); }

    // a texel: bits 0..15 the ground's top (10 cm voxels above the datum) --
    // under a lake its BED -- 16..18 a grass strand's length (level 0), 19..21
    // the family, 22..31 a lake's depth over the bed. Mips: the tallest
    // ground+strand+water in the block, in bits 0..15.
    // bits 22..23 a blade's GREEN (texelGreen: its patch's shade, 0 the wood's own -- 2026-10-11),
    // 29..31 the PHOTOGRAPH'S colour
    // (the cover's 8-colour palette, geobake) -- see texelAt
    // A WATER COLUMN (Lake Tahoe, 2026-10-10: 501 m deep) is marked by family 7 and
    // carries a 13-bit depth instead -- bits 22..31 its low ten, 16..18 its high
    // three: 8191 voxels, 819 m. It has no strand and no photograph.
    static constexpr uint32_t kWaterFam = 7u;
    static bool texelWet(uint32_t v) { return ((v >> 19) & 7u) == kWaterFam; }
    static uint32_t texelWater(uint32_t v) { return texelWet(v) ? (((v >> 22) & 1023u) | (((v >> 16) & 7u) << 10)) : 0u; }
    // A FAR-FOREST COLUMN (2026-10-11, user: "go ahead and pursue this" -- the lidar canopy in
    // the coarse levels, past where the tree models are drawn): family 6, the ground's own
    // family moved to bits 16..18 (it has no strand), the CANOPY's height over the ground in
    // whole metres in 22..27, an aspen stand's in 28, the photograph kept in 29..31. Levels
    // kCanopyLevel and out only; the shader stands it up only where the trees are not drawn.
    static constexpr uint32_t kCanopyFam = 6u;
    static bool texelCanopyCol(uint32_t v) { return ((v >> 19) & 7u) == kCanopyFam; }
    static uint32_t texelCanopy(uint32_t v) { return texelCanopyCol(v) ? ((v >> 22) & 63u) * 10u : 0u; }   // voxels
    static uint32_t texelStrand(uint32_t v) { return texelWet(v) || texelCanopyCol(v) ? 0u : ((v >> 16) & 7u); }
    static uint32_t texelGreen(uint32_t v) { return texelWet(v) || texelCanopyCol(v) ? 0u : ((v >> 22) & 3u); }
    // THE PEAKS' SNOW (2026-10-11, v1.6's peakSnowDepth -- clipground.cpp peakSnowM): bit 24 of a dry
    // ground column, its family rock, its height already raised by the snow's depth
    static bool texelSnow(uint32_t v) { return !texelWet(v) && !texelCanopyCol(v) && ((v >> 24) & 1u) != 0u; }
    // DUG (2026-10-18): bit 28 of a dry ground column cut below its own ground by a dig -- drawn as subsoil (TraceGround.slang)
    static bool texelDug(uint32_t v) { return !texelWet(v) && !texelCanopyCol(v) && ((v >> 28) & 1u) != 0u; }
    // ...and what each green does to the blade's colour (LINEAR rgb, a multiply): the wood's
    // own, lush, deep blue-green, olive. TraceGround.slang's kBladeGreen is the same table.
    static constexpr float kBladeGreen[4][3] = {{1.0f, 1.0f, 1.0f}, {0.62f, 1.20f, 0.58f}, {0.42f, 0.82f, 0.66f}, {1.22f, 1.06f, 0.52f}};
    static uint32_t texelTop(uint32_t v) { return (v & 0xFFFFu) + texelStrand(v) + texelWater(v) + texelCanopy(v); }
    static constexpr uint32_t kMaxWaterVox = 8191u;
    static constexpr int kFarLakeVox = 20;   // a lake's depth past the near window, 10 cm voxels (see nearColumn)
    // a mip block: (tallest solid top << 16) | tallest top -- see clipground.cpp
    static uint32_t mipOfTexel(uint32_t t);
    static uint32_t mipMax(uint32_t a, uint32_t b);
    enum Family : uint32_t { Grass = 0, Litter = 1, Soil = 2, Rock = 3, Sand = 4, Moss = 5 };
    // THE FAR FOREST'S SOURCE: the lidar crowns in a WORLD rectangle (TreeStream::canopyIn),
    // asked from the worker -- set before start(). V2_CANOPY=0 leaves it out (the A/B).
    std::function<void(double, double, double, double, std::vector<CanopyCrown> *)> canopyCrowns;
    // THE CROWNS' COVER FOR THE FLOOR (the ecological floor, 2026-11-17 -- the first renders: the photograph's "forest"
    // class takes in whole treeless slopes, and a duff floor there was brown blotches on a meadow): how much of each
    // kCrownCellM square the lidar crowns shade, built once from canopyCrowns over the whole map (call after it is set,
    // before the first build). texelAt lays the woods' litter under it and a meadow's floor in the open. Empty (no
    // trees, or a map streamed in sections): the cover class decides, as before
    void buildCrownCover();
    static constexpr double kCrownCellM = 8.0;
    float crownCoverAt(double x, double z) const;   // 0..1, bilinear (0 with no cover)
    bool hasCrownCover() const { return !crownCover_.empty(); }
    // THE FLOOR'S WETNESS at a WORLD point (texelAt's, the same rule: under or over the ground 12 m round, the slope's
    // facing, a ~9 m and ~2.5 m wander) -- about -1.5 a dry crest .. +1.5 a wet hollow. The understory reads it (TreeStream)
    float floorWetAt(const DemTiles::View &v, double x, double z) const;
    // THE BOULDERS' BODIES (TreeStream::rockTopVox, 2026-10-11): the tallest body's top over a WORLD
    // point, 10 cm voxels above the datum (INT_MIN: none) -- every height the walk asks takes it.
    // Any thread. With <name>.vbboulders beside the DEM, the terrain raises only the OUTCROPS
    // (<name>.vboutcrops, tools/rock2boulders); V2_BOULDERS=0 keeps the old .vbrocks bumps.
    std::function<int(double, double)> bodyTopVox;
    // ...AND UNDER IT, FOR A LOOSE BODY (bareTopVox): the boulder's ground line (TreeStream::rockBaseVox; INT_MAX
    // none). The bare-earth DEM keeps a lump where a big rock stands, and the boulder is sunk past it to the real
    // ground -- so "the ground without the boulder" was a hill INSIDE the stone, and it threw a rock's cut-off top
    // up and over (user 2026-10-13: "when cutting a rock in half, it tilts over")
    std::function<int(double, double)> bodyBaseVox;
    // ...the same for the WALK: the column's middle only (bodyBaseVox asks every corner, which round a rock's outline
    // is a 10 cm crevice -- right for a body's floor, a stumble for the feet)
    std::function<int(double, double)> walkBaseVox;
    // WHAT THE GROUND PAINTS ([L]'s WORLD box, 2026-10-11): the grass blades at 10 cm, and the lakes --
    // a lake off is its BED, dry (the surveyed / shore-rule depth below the flat), walked on, no water.
    // Read by the worker as it builds; repaintAll() after a change rebuilds every level where it stands.
    bool showStrands = true, showWater = true;
    int strandRings = 3;   // how many levels stand blades (texelAt; [L]'s SHADOWS box -- a change repaints every level)
    void repaintAll() { refreshMask_ = (1u << kLevels) - 1u; }
    uint32_t refreshMask_ = 0;
    // A CAVE'S DUG MOUTH, as WORLD columns [x0, x1) x [z0, z1) (carveColumns): read at the coarse levels too (texelAt)
    int64_t caveDugRect_[4] = {0, 0, 0, 0};
    bool refreshInit_ = false;
    static bool bouldersOn() { return !(std::getenv("V2_BOULDERS") && std::atoi(std::getenv("V2_BOULDERS")) == 0); }
    static constexpr int kCanopyLevel = 3;   // 80 cm columns and out (the trees are drawn to ~1.6 km)

    // The .vbdem (1 m, centred on world 0) and its .vbcov.
    bool load(const std::string &demPath, const std::string &covPath, std::string *err);
    // The texture array, and every level built round `eye` before the first frame.
    void start(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx, const Vec3 &eye);
    // ...IN TWO HALVES (the boot pass, 2026-10-14): beginStart makes the GPU's texture and staging and builds every level
    // on a task of its own; finishStart (on the device's thread) uploads them and starts the streaming worker. Between
    // the two the load does other work (the trees' models) -- nothing may read the levels until finishStart.
    void beginStart(const Falcor::ref<Falcor::Device> &device, const Vec3 &eye);
    void finishStart(Falcor::RenderContext *ctx);
    // Once a frame: a level that has fallen behind is asked for, a finished strip uploaded.
    void update(Falcor::RenderContext *ctx, const Vec3 &eye);
    // The world moved under the local frame by (dx, dz) metres (whole kRebaseM).
    void rebase(double dx, double dz);
    // The ground's top under a LOCAL point (a spawn), metres; very low off the data.
    float topAt(float x, float z) const;
    // ...as the walk asks it: LOCAL voxel column (i, j) -> its top voxel
    int topVox(int i, int j) const;   // (under a lake: its BED)
    // ...and as a loose BODY lies on it: the same, without the boulders' tops (bodyTopVox) -- see
    // VoxelTerrain::bodyGroundTopVox
    int bareTopVox(int i, int j) const;
    // ...and a lake's surface over it: the top WATER voxel, kNoLake where it is dry
    static constexpr int kNoLake = -1000000000;
    int lakeTopVox(int i, int j) const;
    // THE GROUND AS CUT BY THE BANK CURVE, for what stands on it (water.bat's V2_BANK_CONE -- beachRampM): a bank cut down to
    // the water's curve under a tree planted on the lidar left it floating. The walk's column top there, metres over the
    // datum (the DEM's frame, x and z as DemTiles); 1e30 where nothing is cut (the switch off, no water near on the 16 m
    // bodies, outside the walk's window). Any thread
    static float easedGroundM(double x, double z);
    // WHEN THE WATER RULES LAST CHANGED IN THE RUNNING GAME (a blink swap, the live watcher): a stamp set once the walk's
    // window built on the new rules is in, 0 before any -- the frame then places the trees, shrubs and boulders again and
    // gathers the ground mesh again (app_frame tickClip)
    static long long waterRulesStamp();
    // THE ORGANIC LAYERED BEDS ON EVERY UNSURVEYED LAKE (the new water, [L] -> water -- Options::newWater; V2_POND_TERRACES=1
    // holds them on): repaint = the running game's levels and the walk's window rebuilt with them (false before a load)
    static void setPondTerraces(bool on, bool repaint);
    // -- WHAT THE PLAYER DUG (the Kebler prototype's step 6, 2026-10-10: edits in
    //    memory only, "do not need to be saved, at least not right now") --------
    // A dug column keeps its new height in a map keyed by its WORLD 10 cm index,
    // so it survives the clipmap streaming past and back; every reader -- the
    // worker's strips, the walk, the ground mesh -- sees one snapshot, swapped
    // whole on each dig (copy on write: no lock on the hot paths). A column is
    // only ever LOWERED from its top: a column cannot hold a hole in its middle.
    using EditMap = std::unordered_map<uint64_t, int32_t>;   // world column -> its height, voxels above the datum
    static uint64_t editKey(int64_t ci, int64_t cj) { return uint64_t(uint32_t(int32_t(ci))) << 32 | uint64_t(uint32_t(int32_t(cj))); }
    // AN EDIT'S VALUE: the column's new top in bits 0..23, and two marks over it (user 2026-10-15: "the hoe is not
    // working now, it should be tilling dirt like it was in the past ... make sure Im able to place seeds where the
    // tilled dirt is") -- bit 24 TILLED (the hoe turned it: one voxel down, turned earth, no grass), bits 25..26 a
    // SEED lying on it (1..3, the held seeds' three greens). Every reader of the height masks kEditTop.
    static constexpr int32_t kEditTop = 0x00FFFFFF, kEditTilled = 1 << 24;
    static constexpr int kEditSeedShift = 25;
    static int32_t editTop(int32_t v) { return v & kEditTop; }
    // A sphere of radiusVox round the LOCAL point p, out of the ground; the voxels taken
    size_t dig(const Vec3 &p, int radiusVox);
    // THE CAVES (user 2026-10-26, world/cavegen.h -- a cave is a voxel model that IS the ground over its columns):
    // a WORLD column's own top as the walk has it -- no boulders, no digs -- 10 cm voxels above the datum (INT_MIN:
    // water); its level-0 texel off a viewWorld view (the family, the photograph's colour); and the model's columns
    // taken down to `topVox` at once, one snapshot, its rectangle [i0,i1) x [j0,j1) rebuilt
    int groundTopVox(int64_t ci, int64_t cj) const;
    // ...WITH ITS ROCK WHEREVER IT IS (user 2026-10-27, "theres still a chunk missing out of the cave"): groundTopVox adds
    // the outcrops' raise only inside the near window, and a cave grown at the launch (no window yet) or streamed in from
    // 900 m was laid on the bare ground -- its dug mouth filled to under the rock the hill is drawn with, a box-shaped
    // notch. `rv` the rocks over those columns (rockViewFor(0, ...))
    int groundTopVoxRock(int64_t ci, int64_t cj, const RockTiles::View &rv) const;
    RockTiles::View rocksOverColumns(int64_t i0, int64_t j0, int64_t i1, int64_t j1) { return rockViewFor(0, i0, j0, i1, j1); }
    uint32_t groundTexel(int64_t ci, int64_t cj, const DemTiles::View &v) const { return texelAt(0, ci, cj, v, nullptr, nullptr, false); }
    void carveColumns(const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox, int64_t i0, int64_t j0, int64_t i1,
                      int64_t j1, std::vector<std::pair<uint64_t, int64_t>> *undo = nullptr);
    // ...AND PUT BACK (a cave streamed out -- ForestApp::caveUnload): each column what it held before the carve (undo:
    // editKey -> its old edit, kNoEdit none), the rectangle no longer read at the coarse levels
    static constexpr int64_t kNoEdit = INT64_MIN;
    void uncarveColumns(const std::vector<std::pair<uint64_t, int64_t>> &undo, int64_t i0, int64_t j0, int64_t i1, int64_t j1);
    // ...THE WALK'S ONLY (the ground drawn as it is -- its hollow below): every height the walk, the rounds and a body
    // ask over these columns is `topVox` at most (nearColumn), where the cave's own voxels take over (ForestApp::caveSolids)
    void setWalkCut(const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox);
    void clearWalkCut() {   // (the one cave streamed out -- its ~760k-entry map FREED ON A WORKER: 20-23 ms here, 2026-11-12)
        if (walkCut_) std::thread([m = std::move(walkCut_)]() mutable { m.reset(); }).detach();
        walkCut_.reset(), walkCutOn = false;
    }
    // ...BUILT OFF THE MAIN THREAD (2026-11-12, earth.bat's hitches: setWalkCut was 74-92 ms a cave going live -- ~680k
    // columns hashed on this thread). buildWalkCut is setWalkCut's own merge, on any thread, from a snapshot; the caller
    // swaps it in with setWalkCutMap only if walkCutBase() is still that snapshot (else setWalkCut, as before)
    static std::shared_ptr<const EditMap> buildWalkCut(std::shared_ptr<const EditMap> base,
                                                       const std::vector<std::pair<int64_t, int64_t>> &cols, int topVox);
    std::shared_ptr<const EditMap> walkCutBase() const { return walkCut_; }
    // THE ROADS, optional: <name>.vbroads beside the .vbtile (tools/osm_roads.py, 2026-11-12, user: "use actual roads....
    // darker grey concrete, with yellow doted street lines") -- drawn by the ground tracer (TraceGround's roadPaint;
    // the tracer uploads these when roadVer moves). WORLD metres. flags: 1 the yellow middle line, 2 white edge lines
    struct RoadSeg { float x0, z0, x1, z1, half, flags, dash0, road; };   // (flags 4 / 8: the start / end meets more of the same road; road: its id)
    std::vector<RoadSeg> roads;
    std::vector<uint32_t> roadCell;   // (first, count) into roadIdx a cell, roadGW x roadGH, north... rows by z
    std::vector<uint32_t> roadIdx;
    float roadX0 = 0.0f, roadZ0 = 0.0f, roadCellM = 32.0f;
    int roadGW = 0, roadGH = 0;
    uint32_t roadVer = 0;
    bool loadRoads(const std::string &path);
    // THE RIVERS' FLOW, optional: <name>.vbrivers beside the .vbtile (tools/osm_rivers.py, user 2026-11-15: "bring
    // rivers") -- OSM's waterways, each segment drawn DOWNSTREAM, WORLD metres: half its width, its speed (m/s, 0 still: a
    // reservoir), flags 1 still / 2 rapids, its distance along the line. A grid as the roads'; the tracer uploads it when
    // riverVer moves (TraceGround riverFlow), the physics asks riverFlowAt for the current
    struct RiverSeg { float x0, z0, x1, z1, half, speed, flags, along; };
    std::vector<RiverSeg> rivers;
    std::vector<uint32_t> riverCell, riverIdx;
    float riverX0 = 0.0f, riverZ0 = 0.0f, riverCellM = 32.0f;
    int riverGW = 0, riverGH = 0;
    uint32_t riverVer = 0;
    bool loadRivers(const std::string &path);
    bool riverFlowAt(double wx, double wz, float *vx, float *vz) const;   // WORLD m -> m/s; false: no current
    // THE TUNNELS, optional: <name>.vbtunnels beside the .vbtile (tools/osm_tunnels.py, user 2026-11-14: "create an actual
    // tunnel through the mountains where the roads are supposed to go") -- each road tunnel's centreline, WORLD metres
    // (x, z pairs), its bore's width and crown height (m). ForestApp's world/app_tunnel.cpp digs the near one out
    struct TunnelLine { std::vector<float> xz; float width = 9.0f, height = 6.5f; };
    std::vector<TunnelLine> tunnels;
    bool loadTunnels(const std::string &path);
    bool onRoad(double wx, double wz, double pad = 0.0) const;   // within a road's half width (+ pad, at most kRoadNearM), WORLD m
    // THE NEAREST ROAD to (wx, wz) within maxM, WORLD m (/car puts you on it -- user 2026-11-20: "when I type /car. make sure
    // to auto put me on a road"): the closest point on its centreline, the segment's direction (unit, as drawn) and its half
    // width. false: none that near
    bool nearestRoad(double wx, double wz, double maxM, double *px, double *pz, float *dirX, float *dirZ, float *half) const;
    static constexpr float kRoadNearM = 14.0f;   // (the road grid lists a segment this far past its edge -- onRoad's pad; 6 m until roadRockKeep's wider fade, 2026-11-18)
    // HOW MUCH OF THE LIDAR'S ROCK AND THE CLIFFS' RELIEF STANDS HERE, 0..1 (user 2026-11-17, a row of stone pillars along
    // a highway's edge: "theres spikes off the cliff edges STILL ... it should blend it much better with the terrain. this
    // has been a problem repeadetly"): none on a road's shoulder -- within its half width + kRoadRockClearM -- easing to
    // all of it kRoadRockFadeM further out. The roadside's "rocks" are its concrete barriers, guard rails and the blasted
    // faces of its cuts, raised as boulders out of a road that was graded flat. texelAt, nearRockVox and
    // groundTopVoxRock all take it, so the walk and the eye agree
    static constexpr float kRoadRockClearM = 3.0f, kRoadRockFadeM = 10.0f;   // (2 + 3 m until 2026-11-18: a road cut's face runs 10 m and more from the asphalt, and stood as needles past the 5 m -- "again... clean up these spikes")
    float roadRockKeep(double wx, double wz) const;
    void setWalkCutMap(std::shared_ptr<const EditMap> m) { walkCut_ = std::move(m); }
    bool walkCutOn = false;   // ...in force (ForestApp::tickCaves: only while the player is inside a cave)
    // ...AND THE HOLLOW the ground tracer leaves as air (TraceGround.slang, gCaveVoid): over WORLD columns
    // [i0, i0 + w) x [j0, j0 + d), each lo | hi << 16 voxels above the datum (0: none). One at a time (the prototype);
    // hollowVer counts the changes, so the tracer uploads it once
    // ...UP TO `runs` OF THEM A COLUMN (caves 2 step 3, V2_CAVE_SPANS -- runs consecutive values a column, 0 the end): the
    // cave's own air, exactly, so the ground draws its rock (TraceGround's gClip19)
    void setHollow(int64_t i0, int64_t j0, int w, int d, std::vector<uint32_t> &&grid, int runs = 1) {
        hollowI0 = i0, hollowJ0 = j0, hollowW = w, hollowD = d, hollow = std::move(grid), hollowRuns = std::max(1, runs);
        ++hollowVer;
    }
    std::vector<uint32_t> hollow;
    int hollowRuns = 1;
    // ...and its COARSE AIR MAP (the spans' only -- TraceGround's gCaveAir8 / gCaveAir64): each 8 x 8 / 64 x 64 block of
    // the hollow's columns, the height band air in all of them (lo | hi << 16, 0 none); set with the hollow
    std::vector<uint32_t> hollowAir8, hollowAir64;
    int hollowAir8W = 0, hollowAir8D = 0, hollowAir64W = 0, hollowAir64D = 0;
    int64_t hollowI0 = 0, hollowJ0 = 0;
    int hollowW = 0, hollowD = 0;
    uint32_t hollowVer = 0;
    // its corner in level 0's walk frame (TraceGround's column `c`: world column - the level's corner + its offset)
    float hollowC0() const { return float(hollowI0 - int64_t(cornerI[0]) + int64_t(offI(0))); }
    float hollowC1() const { return float(hollowJ0 - int64_t(cornerJ[0]) + int64_t(offJ(0))); }
    // ...THE HOE: a disc of radiusVox round p, each dry column's top voxel taken and the one under it turned earth --
    // once (a turned column is not turned again). The columns turned.
    size_t till(const Vec3 &p, int radiusVox);
    // ...AND THE SEEDS: on the turned columns in a disc round p, three seeds (v1's three voxels, apart) -- refused
    // whole when one there already holds a seed. The bed's columns, 0 for none / refused.
    size_t plant(const Vec3 &p, int radiusVox, bool keep = false);
    // ...AND TURNED EARTH GROWS BACK OVER after kTillSec (user 2026-10-15: "I want this back" -- v1.6's tillRevert):
    // a column turned that long ago and not sown with water in reach (plant's `keep`) gets its old top back; a seed in
    // it comes out (seedsBack: LOCAL points, one a bed) and its columns are named (keysBack: editKey) so the grass can
    // stand there again. One compare while nothing is turned.
    static constexpr double kTillSec = 45.0;
    void tillRevert(std::vector<Vec3> *seedsBack, std::vector<uint64_t> *keysBack);
    // ...AND A SEED IN THE GROUND GROWS INTO WHEAT (user 2026-10-17: "have the seeds grow into wheat after 60 seconds"):
    // each of a bed's three seeds kGrowSec after it was sown -- if its bed is still turned and the seed still in it (a
    // dry bed grows back over at kTillSec and its seed comes out first) -- leaves the column (the bed stays turned, and
    // can be sown again) and is named in `grown` (LOCAL x, z of the column's middle) for the app to stand a plant on.
    // all: every seed now (the console's /grow). One compare while nothing is sown.
    static constexpr double kGrowSec = 60.0;
    void growSeeds(std::vector<Vec3> *grown, bool all = false);
    // is the LOCAL point's column turned earth?
    bool tilledAt(float x, float z) const;
    // the lowest dug top in a WORLD rectangle (metres above the datum), +inf for none
    float editLowM(double x0, double z0, double x1, double z1) const;
    // THE SHORE'S LOW (water.bat's eased sand -- clipground.cpp beachRampM): the lowest water level within reach of the
    // rectangle, metres over the datum, 1e30 none -- the ground mesh's vertices there no higher (GroundMesh::shoreLow)
    float shoreLowM(double x0, double z0, double x1, double z1) const;
    float drawnLowM(double x0, double z0, double x1, double z1) const;
    float shoreCapM(double x0, double z0, double x1, double z1) const;   // (shoreLowM's water rules, before the drawn ground's cap)   // (shoreLowM's: the drawn ground's lowest top, less a step)
    std::function<void(double, double, double, double)> onEdit;   // a dug WORLD rectangle (m): the ground mesh redoes its tiles
    size_t editColumns() const { return editsMain_ ? editsMain_->size() : 0; }
    // -- ...KEPT BETWEEN LAUNCHES (user 2026-10-13: "have the world remember the world we left behind") ---------------
    // every dug column (its WORLD 10 cm index, its new top) -- ForestApp::saveWorld; and put back, the levels and the
    // ground mesh redone over them (in 25.6 m tiles, not one rect a column)
    EditMap editsCopy() const { return editsMain_ ? *editsMain_ : EditMap{}; }
    void restoreEdits(EditMap &&m);
    // ...AND ALL FORGOTTEN ([\]'s fresh start, developer runs): every dug, turned and sown column back as the data has it,
    // the levels and the ground mesh redone over them (in 25.6 m tiles, as restoreEdits)
    void clearEdits();
    ~ClipGround();

    bool ok = false;
    Falcor::ref<Falcor::Texture> tex;   // kLevels slices, kMips mips, R32Uint
    double originX = 0.0, originZ = 0.0;   // the WORLD point local (0, 0) stands on
    // the eye's move a frame, eased -- the levels are built ahead of it (update)
    double lastEyeX_ = 0.0, lastEyeZ_ = 0.0, leadX_ = 0.0, leadZ_ = 0.0;
    bool haveEye_ = false;
    float datumY = 0.0f;                   // world y of height 0
    uint32_t maxH = 0;                     // the tallest ground+strand anywhere, voxels
    uint8_t ramp[30] = {};                 // the cover's bare-ground colours (Palette::fillBareGround)
    int rampCount = 0;
    // each level's corner in its OWN columns, in the WORLD's grid (not local)
    int64_t cornerI[kLevels] = {}, cornerJ[kLevels] = {};
  private:
    std::shared_ptr<const EditMap> editsMain_;   // the main thread's snapshot (dig, the walk, editLowM)
    std::shared_ptr<const EditMap> walkCut_;     // the caves' walk-only cut (setWalkCut) -- never the worker's
    mutable std::mutex editMu_;                  // ...guards the hand-over to the worker (editsShared_)
    std::shared_ptr<const EditMap> editsShared_;
    std::vector<std::array<int64_t, 4>> editRects_;   // world level-0 column rects to rebuild, [x0, y0, x1, y1)
    // a new snapshot handed over (dig, till, plant): the walk's, the worker's, the rect rebuilt, the mesh told
    void publishEdits(std::shared_ptr<EditMap> m, int64_t i0, int64_t j0, int64_t i1, int64_t j1);
    // EACH TURNED COLUMN'S RECORD, oldest first (tillRevert): what its edit was before (none: the ground's own), when
    // it was turned (tillClockS), whether a watered sowing keeps it, whether it owes the bed's one seed back
    struct TillRec {
        uint64_t key = 0;
        int32_t prev = 0;
        bool hadPrev = false, keep = false, owed = false;
        double t = 0.0;
    };
    std::vector<TillRec> tills_;
    // EACH SEED SOWN, oldest first (growSeeds): its column and when it went in (tillClockS)
    struct SownRec {
        uint64_t key = 0;
        double t = 0.0;
    };
    std::vector<SownRec> sown_;
    static double tillClockS();
    const EditMap *buildEdits_ = nullptr;        // the worker's, for the job it is building (texelAt)
  public:
    bool built[kLevels] = {};
    // the level's corner in LOCAL metres, for the shader
    float cornerLocalX(int k) const { return float(double(cornerI[k]) * cellM(k) - originX); }
    float cornerLocalZ(int k) const { return float(double(cornerJ[k]) * cellM(k) - originZ); }
    // ...and its offset into an aligned 2048-block of the world grid (gClipOff)
    static int wrapN(int64_t w) { return int(((w % kN) + kN) % kN); }
    int offI(int k) const { return wrapN(cornerI[k]); }
    int offJ(int k) const { return wrapN(cornerJ[k]); }

    // -- what the test measures (printed by the app once a second) --
    int regens = 0;                         // strips built
    double genMs = 0.0, genWorstMs = 0.0;   // ...worker time spent on them
    double uploadMs = 0.0, uploadWorstMs = 0.0;   // main-thread time uploading
    size_t uploadBytes = 0;
    int uploads = 0;
    int lagLevels = 0;                      // levels the eye has run past their edge (ground missing)
    // nothing left to build round the eye: no job out, no level to re-centre or repaint, no dug columns waiting, the
    // player's window in (a respawn waits on it -- ForestApp::drainVitals)
    bool settled = false;

  private:
    // THE DATA, FROM DISK IN TILES (world/demtiles.h): baked once beside the
    // .vbdem, read as the levels ask, kept in an LRU cache
    DemTiles tiles_;
    // THE LIDAR ROCKS (world/rocktiles.h): the .vbrocks beside the .vbdem, if any
    RockTiles rocks_;
    // A LAKE'S SURVEYED BED (world/bedtiles.h): the .vbbed beside the .vbdem, if any
    BedTiles bed_;
    // THE STANDS (LANDFIRE EVT, the .vbevt beside the .vbdem, if any): where the floor is
    // moss -- see firAt
    std::vector<int16_t> evt_;
    int evtW_ = 0, evtH_ = 0;
    float evtX0_ = 0.0f, evtZ0_ = 0.0f, evtCell_ = 30.0f;
    bool loadStands(const std::string &path);
    // THE FLOOR'S MOSS, SCANNED (user 2026-10-28: "try to scan for moss on the ground and create moss on the ground" --
    // "it should be all scanned from the data"): <name>.vbmoss (tools/moss_scan.py) -- the lidar's near-infrared
    // brightness of the floor under the crowns, ranked shade by shade, 0..255 a 2 m cell, in sparse tiles. With it the
    // floor's moss is the scan's (texelAt), not LANDFIRE's fir stands; none loaded: the stands' rule as before.
    std::vector<std::vector<uint8_t>> moss_;   // a tile each (empty: no moss in it)
    int mossW_ = 0, mossH_ = 0, mossTile_ = 256, mossTX_ = 0, mossTY_ = 0;
    double mossX0_ = 0.0, mossZ0_ = 0.0;
    float mossCell_ = 2.0f;
    // (the crowns' cover -- buildCrownCover: 0..255 a kCrownCellM square, from crownX0_ / crownZ0_ WORLD)
    std::vector<uint8_t> crownCover_;
    int crownW_ = 0, crownH_ = 0;
    double crownX0_ = 0.0, crownZ0_ = 0.0;
    bool loadMoss(const std::string &path);
    float mossAt(double x, double z) const;   // 0..1, bilinear over the cells
    // how much of the stand at world (x, z) is RED FIR and HEMLOCK -- the shaded woods
    // v1.6 grew its floor moss in -- bilinear over the 30 m cells (0 with no map)
    float firAt(double x, double z) const;
    // THE BUILT LAND (user 2026-10-12: "theres places on the map where it looks to be like housing neighborhoods.
    // can you clean that up. remove it and make it look natural"): LANDFIRE's developed classes -- the houses
    // (Developed low/medium/high), the roads, the lawns and gardens, the "urban" and "developed" woods, the pits --
    // as a share 0..1, bilinear over its 30 m cells (no square edge). texelAt draws that ground as the wood's floor.
    float devAt(double x, double z) const;
    static bool isDevelopedEvt(int code) { return (code >= 7295 && code <= 7300) || (code >= 7900 && code <= 7939); }
    // ...MOSTLY BUILT (devAt over a half, read straight -- texelAt and the walk's nearColumn agree): the lidar's rocks
    // there are buildings (no raise), and water there that is not the big lake's level is a pool or an ornamental pond
    // (ground). hM: the column's ground/surface, metres above the datum.
    bool builtAt(double x, double z) const { return devAt(x, z) > 0.5f; }
   public:
    // THE DESERT (user 2026-10-24: "remove everything in the east side, and recreate the cactus biome from v1.5. no
    // gRASS" -> real Sonoran lidar east of the Carson Range crest): LANDFIRE's Sonoran types, which the map's species
    // grid carries only where tools/tahoe_desert_east.py laid Organ Pipe's ground and plants -- v1.5's cactus biome
    // there (world/desertgen.h: saguaro, cholla, organ pipe, palo verde, creosote), no grass (texelAt), no snow, no
    // forest life. (It was the sagebrush and desert scrub, then everything east of world x 10 km, the same day.)
    // ...TAHOE'S ONLY (world/place.h: a place says whether it has the desert)
    static bool isDesertEvt(int code, double wx) {
        (void)wx;
        if (!place().desert) return false;
        // THE SUPERSTITIONS ARE DESERT ALL THROUGH (user 2026-11-23: "give me Sonoran Desert again... lots of different
        // kinds of foliage"): LANDFIRE has the square 56% paloverde-cacti (7109) but its summits pinyon-juniper (7025),
        // its upper slopes chaparral (7104), Gold Canyon's edge developed (72xx/79xx) -- every one of them the desert's
        // plants on a 'life sonoran' place; only open water is not
        if (place().sonoranLife) return code != 7292;
        return code == 7109 || code == 7090 || code == 7091 ||   // Paloverde-Mixed Cacti, Granite Outcrop, Mid-Elevation Scrub
               code == kOasisEvt;
    }
    // THE OASIS (user 2026-10-25: "add a custom oasis to the desert ... a small lush tropical island spot"): not a
    // LANDFIRE type -- tools/tahoe_oasis.py writes this code over its 30 m squares. It IS desert (the desert's life,
    // no snow, the desert's groups) whose plants are Kualoa's (TreeStream::oasisAt)
    static constexpr int kOasisEvt = 9901;
    bool desertAt(double x, double z) const;   // ...at world x, z (its 30 m square)
    bool beachAt(double wx, double wz) const;  // cover class 9 there (world m) -- the life's sand
    bool snowAt(double wx, double wz) const;   // the peaks' snow lies there (world m, >= 5 cm: as drawn, 2026-11-21) -- the life's snow
   private:
    bool builtWaterGone(double x, double z, float hM) const {
        return builtAt(x, z) && !(bed_.nLevels > 0 ? bed_.levelNear(hM, 2.0f)
                                                   : bed_.levelM > -1.0e8f && std::fabs(hM - bed_.levelM) < 2.0f);
    }
    uint8_t natPhoto_[8] = {};   // the photograph's NATURAL colours (no roof grey, no road white, no water)
    int natPhotoN_ = 0;
    // THE 1 m SAMPLES ROUND THE PLAYER, pinned (main thread): the walk, the
    // physics' ground patch (~25k columns a rebuild) and the spawn read this with
    // no lock; re-pinned when the eye is kNearEdgeM from its edge
    static constexpr double kNearHalfM = 384.0, kNearEdgeM = 128.0;
    // THE SHORE DISTANCE over a view's cover grid (metres, capped): the lakes' depth
    struct Shore {
        std::vector<float> m;
        bool any = false;
        float at(const DemTiles::View &v, double wx, double wz) const;
        // ...SMOOTHED (water.bat's terraced pond bed, V2_POND_TERRACES): bilinear and averaged over a cell and a half round
        // the point, so a depth contour follows the shore as a curve, not the cover's 1 m staircase
        // radiusM > 0: averaged over two rings of that radius and half of it instead (the organic pond bed)
        float atSmooth(const DemTiles::View &v, double wx, double wz, double radiusM = 0.0) const;
        // ONE LEVEL PER POND (user 2026-10-11: "the water in areas where there is small coverage
        // it is glitched", "square artifacts in the water"): the DEM is hydro-flattened only for
        // the big lakes, so a small pond's "surface" followed the bumpy ground in 10 cm steps --
        // shelves with straight cover-cell edges, foam drawn along every step. A water patch wholly
        // inside the view takes the LOWEST DEM sample over itself and its land rim as its surface
        // (metres above the datum; < 0: none -- a patch that reaches the view's edge, a big lake,
        // keeps the DEM's own flat). shoreOf fills it; texelAt and nearColumn both read it.
        std::vector<float> level;
        float levelAt(const DemTiles::View &v, double wx, double wz) const;
        BedTiles::View bed;   // ...and the surveyed bed over the same ground, where there is one
        // A PUDDLE IS GROUND (user 2026-10-12: "I fell in a little puddle of water and got stuck"): a
        // patch wholly inside the view smaller than kPuddleM2 -- the cover's speckle of single wet pixels
        // -- holds no water: its cells carry level kDryLevel, and texelAt / nearColumn draw and walk it as
        // ground. (A patch on a slope took its rim's lowest sample as its surface and was dug under that:
        // a pit walled by the uphill bank, too shallow to swim out of.)
        bool dryAt(const DemTiles::View &v, double wx, double wz) const { return levelAt(v, wx, wz) == kDryLevel; }
        // THE WATER CELLS' SUMMED-AREA TABLE ((w+1) x (h+1), shoreOf -- 2026-12-02, "the fps drops hard when near water": the
        // animals by a lake asked beachRampM's ~380-cell search for every step, most of them with no water in reach). Any
        // water among the view's samples [a0, a1] x [b0, b1] (inclusive, the view's own indices, clamped as cover() clamps)
        std::vector<uint32_t> wsat;
        bool waterIn(const DemTiles::View &v, int a0, int a1, int b0, int b1) const {
            if (wsat.empty() || v.w <= 0 || v.h <= 0) return true;   // (no table: say yes -- the full search decides)
            a0 = std::clamp(a0, 0, v.w - 1), a1 = std::clamp(a1, 0, v.w - 1), b0 = std::clamp(b0, 0, v.h - 1), b1 = std::clamp(b1, 0, v.h - 1);
            const size_t W1 = size_t(v.w) + 1;
            const uint32_t n = wsat[size_t(b1 + 1) * W1 + size_t(a1 + 1)] - wsat[size_t(b0) * W1 + size_t(a1 + 1)] -
                               wsat[size_t(b1 + 1) * W1 + size_t(a0)] + wsat[size_t(b0) * W1 + size_t(a0)];
            return n != 0u;
        }
    };
    static constexpr float kDryLevel = -2.0f;
    static constexpr float kPuddleM2 = 16.0f;      // a water patch smaller than this is a puddle: ground
    BedTiles::View bedViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1);
    // a lake's depth at a world point: the survey's, else the shore rule (metres)
    static float waterDepthM(const Shore &sh, const DemTiles::View &v, double wx, double wz);
    // ...OR AN ISLAND'S SEA (place.h `sea`, user 2026-10-31: "the water is artifacting around the island"): water at the
    // sea's level is the open sea -- shallow at the sand, 40 m a hundred metres out, 40 m everywhere past the data's
    // edge (the lake rule's reach and shelf know nothing out there: a 10 cm film over a sand floor in strips)
    float waterDepthHere(const Shore &sh, const DemTiles::View &v, double wx, double wz) const;
    // THE NEW WATER'S SMOOTH WATERLINE (texelAt and nearColumn alike -- clipground.cpp): wet or dry at world (x, z) off the
    // cover's water smoothed into a curve, where the cover says coverWet. *levelM: a point made wet -- the water's level
    // there (m over the datum); a water cell made dry -- the level it must stand over
    static bool smoothShoreAt(const Shore &sh, const DemTiles::View &v, double x, double z, bool coverWet, float *levelM);
    // SWAPPED WHOLE, ATOMICALLY: the physics' patch samples it on a thread pool
    // while the frame re-pins it (2026-10-09: a re-pin freed it under a reader)
    struct NearWin {
        DemTiles::View v;
        RockTiles::View r;           // the rocks over the same square
        Shore s;                     // ...and its shore distance (the lakes' depth)
        double x = 1e30, z = 1e30;   // the window's middle, world metres
    };
    // READ THROUGH A PLAIN ATOMIC POINTER: std::atomic_load on a shared_ptr is a
    // global spinlock in MSVC, and the patch's 25,600 samples on every core fought
    // over it -- 210 ms a rebuild. A replaced window is kept kNearRetireFrames
    // frames before it is freed, so no reader can see it go.
    std::atomic<const NearWin *> nearRaw_{nullptr};
    std::shared_ptr<const NearWin> nearOwn_;
    std::vector<std::pair<std::shared_ptr<const NearWin>, uint64_t>> nearRetired_;
    static constexpr uint64_t kNearRetireFrames = 120;
    void pinNear(double ex, double ez);   // at start: built here, at once
    // ...AND WHILE PLAYING, ON A WORKER (2026-10-10, the Kebler gate: building the
    // 768 m window -- its tiles off the disk, its shore transform -- on the main
    // thread was an 87 ms frame each time the player neared its edge). The old
    // window stays in force until the new one is installed.
    std::shared_ptr<NearWin> buildNear(double ex, double ez);
    void installNear(std::shared_ptr<NearWin> w);
    std::future<std::shared_ptr<NearWin>> nearPending_;
    float nearHeightM(double wx, double wz) const;
    int nearRockVox(double wx, double wz) const;   // a lidar rock's height there, 10 cm voxels (0: none)
    void nearColumn(int i, int j, int *top, int *water, bool bodies = true) const;
    double viewMs_ = 0.0, texMs_ = 0.0, mipMs_ = 0.0;   // V2_CLIP_UPPROF: a build's parts
    // the DEM level a clipmap level reads: the coarsest whose sample is no wider than its column
    static int demLevel(int k);
    DemTiles::View viewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1);   // the tiles under level-k columns [i0,i1) x [j0,j1)
    static Shore shoreOf(const DemTiles::View &v);
    void buildLakeReach();   // each water body's reach, once at load (clipground.cpp: shelfDepthM)
    uint32_t texelAt(int k, int64_t ci, int64_t cj, const DemTiles::View &v, const RockTiles::View *r,
                     const Shore *sh, bool edits = true) const;   // one column of level k, packed (edits: the worker's dug map)
    RockTiles::View rockViewFor(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1);   // the rocks under them (levels < kRockLevels)
    // the far forest over level-k columns [i0,i1) x [j0,j1), one byte a column (row-major):
    // the canopy's metres over the ground (0: none), 64 for an aspen stand -- see canopyOf
    void canopyOf(int k, int64_t i0, int64_t j0, int64_t i1, int64_t j1, std::vector<uint8_t> *out) const;
    static uint32_t withCanopy(uint32_t v, uint8_t c);
  public:
    // LEVEL 0's TEXEL ANYWHERE, THE LAKES IN IT (TreeStream's lakebed stones, shells, pebbles and seaweed -- user 2026-12-01:
    // "the rocks and seashells ARE STILL popping in instantly"): groundTexel's texel is made with NO SHORE, so every lake
    // past level 0 read as dry ground and nothing was placed there until level 0 came near. A probe is the DEM's view over
    // a world rectangle, its shore (the lakes' levels and depths) and the surveyed bed -- made once (a shore pass: any
    // thread, the views are copies) and read for many columns. texelAt reads only
    struct BedProbe {
        DemTiles::View v;
        Shore s;
        bool ok = false;
    };
    BedProbe bedProbe(double x0, double z0, double x1, double z1) {
        BedProbe p;
        p.v = viewWorld(x0, z0, x1, z1);
        if (p.v.w <= 0) return p;
        p.s = shoreOf(p.v);
        if (p.s.any && bed_.ok()) {
            constexpr double m = 4.0 + 2.0 * BedTiles::View::kFillCells;
            p.s.bed = bed_.view(x0 - m, z0 - m, x1 + m, z1 + m);
        }
        p.ok = true;
        return p;
    }
    uint32_t bedTexel(int64_t ci, int64_t cj, const BedProbe &p) const { return texelAt(0, ci, cj, p.v, nullptr, &p.s, false); }
    // A DRAINED LAKE'S DEPTH over a DEM view (world rectangle x0..x1, z0..z1 inside it): the very depth the
    // levels dig it to with the water off (waterDepthM: the surveyed bed where there is one, the shore rule
    // elsewhere), as a function of a world point -- for the ground mesh (GroundMesh::drainedDepth), any thread
    std::function<float(double, double)> drainedDepthOver(const DemTiles::View &v, double x0, double z0, double x1,
                                                          double z1);
    const DemTiles &demTiles() const { return tiles_; }
    size_t tilesWarmQueued() { return tiles_.warmQueued(); }   // (the trees' waiting line -- TreeStream::update)
    DemTiles *demTilesForMesh() { return &tiles_; }   // world/groundmesh.h reads the same tiles
    const RockTiles &rockTiles() const { return rocks_; }
    // the 1 m samples under a WORLD rectangle, pinned (the trees' heights)
    DemTiles::View viewWorld(double x0, double z0, double x1, double z1) { return tiles_.view(0, x0, z0, x1, z1); }
    // ...at a coarser level d (2^d m samples): a far thinned tree region's (TreeStream::fill -- 1/4^d the samples)
    DemTiles::View viewWorldAt(int d, double x0, double z0, double x1, double z1) { return tiles_.view(d, x0, z0, x1, z1); }
    // ...its tiles all here (a streamed map: asked for at once if not -- DemTiles::ready)
    bool viewReady(double x0, double z0, double x1, double z1) { return tiles_.ready(0, x0, z0, x1, z1); }
    bool viewReadyAt(int d, double x0, double z0, double x1, double z1) { return tiles_.ready(d, x0, z0, x1, z1); }
    // THE MAP'S HEIGHT 0 ABOVE SEA LEVEL (the tiles store heights above it -- DemTiles::datum, 20 m under the lowest
    // ground): a .vbdem's own metres are sea level's (tools/osm_bridges.py's deck heights) -- subtract this
    float demDatumAsl() const { return tiles_.datum; }
    // THE MAP'S SIZE, m (level 0's samples), and a view of its tiles (2026-12-02: /tp n .. nw -- the map's parts, their dry ground)
    double mapWidthM() const { return double(tiles_.w0); }
    double mapDepthM() const { return double(tiles_.h0); }
    DemTiles::View mapView(int d, double x0, double z0, double x1, double z1) { return tiles_.view(d, x0, z0, x1, z1); }
    // THE MAP'S HIGHEST GROUND, m ASL (2026-11-14: the Smokies built a peak-snow copy of every tree -- 44 M triangles -- with
    // no ground within 1,400 m of its snow line): the coarsest level's samples (32 m), so a needle peak reads a little low
    float mapMaxAsl() {
        // (once: the clouds ask it every frame) -- A FLAG, NOT `x == x` (user 2026-11-17: "the yosemite clouds seem to be way
        //  too low"): built with fast float maths, the compiler takes `NaN == NaN` as true, so the unasked NaN came back
        //  forever -- every map's cloud deck lost its lift over the peaks and sat 1,460 m over its LOWEST ground: under
        //  Yosemite's high country, which is 1,000 m higher than the North Cascades'
        if (mapTopKnown_) return mapTopAsl_;
        const int d = DemTiles::kLevels - 1;
        const double hw = 0.5 * double(tiles_.w0), hh = 0.5 * double(tiles_.h0);
        const DemTiles::View v = tiles_.view(d, -hw, -hh, hw, hh);
        uint16_t top = 0;
        for (uint16_t h : v.hs) top = std::max(top, h);
        mapTopAsl_ = tiles_.datum + float(top) * 0.1f;
        mapTopKnown_ = top > 0;   // (an empty view -- the tiles not open yet -- is asked again)
        return mapTopAsl_;
    }
    float mapTopAsl_ = 0.0f;
    bool mapTopKnown_ = false;
    // ...AND ITS MIDDLE GROUND: the median of the whole map's coarse heights, ASL (the cloud deck's anchor -- tracer.cpp)
    float mapMidAsl() {
        if (mapMidKnown_) return mapMidAsl_;
        const int d = DemTiles::kLevels - 1;
        const double hw = 0.5 * double(tiles_.w0), hh = 0.5 * double(tiles_.h0);
        const DemTiles::View v = tiles_.view(d, -hw, -hh, hw, hh);
        std::vector<uint16_t> hs;
        hs.reserve(v.hs.size());
        for (uint16_t h : v.hs)
            if (h > 0) hs.push_back(h);
        if (hs.empty()) return tiles_.datum;
        std::nth_element(hs.begin(), hs.begin() + ptrdiff_t(hs.size() / 2), hs.end());
        mapMidAsl_ = tiles_.datum + float(hs[hs.size() / 2]) * 0.1f;
        mapMidKnown_ = true;
        return mapMidAsl_;
    }
    float mapMidAsl_ = 0.0f;
    bool mapMidKnown_ = false;
    // the DEM's own height at a WORLD point (ASL m) -- ForestApp::publishCliffMossLights finds the cliffs with it
    float demHeightM(double wx, double wz) const { return nearHeightM(wx, wz); }
    // THE PEAKS' SNOW there, metres deep (0: bare) -- off a viewWorld view with ~20 m of margin round
    // the point (any thread). The flowers and mushrooms do not grow in it.
    float peakSnowAt(const DemTiles::View &v, double wx, double wz) const;
    // a 10 cm column's grass strand there, voxels (0: none) -- the level-0 texel off a
    // viewWorld view, without the worker's edits (any thread). The flowers stand on it.
    uint32_t strandAt(int64_t ci, int64_t cj, const DemTiles::View &v) const {
        return texelStrand(texelAt(0, ci, cj, v, nullptr, nullptr, false));
    }
    // LEVEL 0's TEXEL at WORLD column (ci, cj) as the GPU has it (the CPU mirror), false
    // outside the level -- the swaying grass's blades are read off it (TreeStream). Main
    // thread; a strip being built may be read half old, half new, which only moves a blade.
    // ...AND AT ANY DISTANCE: the finest level that holds the WORLD point (wx, wz) -- its texel and that level's column (m);
    // false past the coarsest (the far reeds, TreeStream::weedUpdate)
    bool texelAny(double wx, double wz, uint32_t *v, float *cellOut = nullptr) const {
        for (int k = 0; k < kLevels; ++k) {
            if (!built[k] || mirror_[k].empty()) continue;
            const double s = double(cellM(k));
            const int64_t ci = int64_t(std::floor(wx / s)), cj = int64_t(std::floor(wz / s));
            // (not a level's outer kStep columns: a strip there may be mid-build -- the torus still holding the far
            // side's columns -- and read as this side it stood reed beds out in the lakes, 2026-10-14; the next level
            // out answers there)
            if (ci < cornerI[k] + kStep || cj < cornerJ[k] + kStep || ci >= cornerI[k] + kN - kStep || cj >= cornerJ[k] + kN - kStep)
                continue;
            *v = mirror_[k][size_t(wrapN(cj)) * kN + size_t(wrapN(ci))];
            if (cellOut) *cellOut = float(s);
            return true;
        }
        return false;
    }
    // HOW MANY TIMES LEVEL 0 HAS TAKEN NEW COLUMNS (its uploads; the main thread's) -- the swaying grass is picked from
    // level 0 and picked again when this moves (user 2026-10-30: "the grass strands are not loading in properly over the
    // grass terrain": it was picked again only every 1.5 m walked, so a strip that came in after a pick stayed bare)
    uint32_t level0Gen = 0;
    // UNDER WATER ON EVERY LEVEL (TreeStream's lakebed stones, shells and pebbles -- user 2026-12-01, debug video
    // v2_edit_011: "look at how the pebbles glitch through the water"): true when each level that holds the WORLD point
    // (wx, wz) has water there whose surface stands at least at topY. A stone sits on level 0's own bed, but the camera
    // sees a far lake through a coarser level's columns, which can hold a shoal's column dry or its water lower -- a
    // stone there stood out of that water, bright and dry, until the finer level came near and drowned it
    bool wetOverAllLevels(double wx, double wz, float topY) const {
        for (int k = 0; k < kLevels; ++k) {
            if (!built[k] || mirror_[k].empty()) continue;
            const double s = double(cellM(k));
            const int64_t ci = int64_t(std::floor(wx / s)), cj = int64_t(std::floor(wz / s));
            if (ci < cornerI[k] || cj < cornerJ[k] || ci >= cornerI[k] + kN || cj >= cornerJ[k] + kN) continue;
            const uint32_t v = mirror_[k][size_t(wrapN(cj)) * kN + size_t(wrapN(ci))];
            if (!texelWet(v)) return false;
            if (datumY + float((v & 0xFFFFu) + texelWater(v)) * float(kCell0) < topY) return false;
        }
        return true;
    }
    bool texel0(int64_t ci, int64_t cj, uint32_t *v) const {
        if (!built[0] || mirror_[0].empty() || ci < cornerI[0] || cj < cornerJ[0] || ci >= cornerI[0] + kN ||
            cj >= cornerJ[0] + kN)
            return false;
        *v = mirror_[0][size_t(wrapN(cj)) * kN + size_t(wrapN(ci))];
        return true;
    }
  private:

    // the CPU mirror of every slice, all mips (the worker's alone after start)
    std::vector<uint32_t> mirror_[kLevels];
    static size_t mipOff(int m);

    struct Rect {
        int mip = 0, x = 0, y = 0, w = 0, h = 0;   // texel rectangle in the slice
        size_t at = 0;                              // its texels: a BYTE offset in the job's staging slot, else an index in Job::data
        uint32_t pitch = 0;                         // ...and its row pitch there, bytes (D3D12's 256 alignment)
    };
    struct Job {
        int level = -1;
        bool hadOld = false;
        int64_t oi = 0, oj = 0;            // the corner it had
        int64_t ci = 0, cj = 0;            // the corner asked for
        std::vector<Rect> rects;           // what changed, mip by mip
        std::vector<std::array<int64_t, 4>> force;   // an EDIT's columns to rebuild where the level stands (else: the move's strips)
        std::shared_ptr<const EditMap> edits;        // the dug columns as of the ask
        std::vector<uint32_t> data;
        uint8_t *stage = nullptr;          // the job's staging slot, mapped -- the worker writes the strip here
        uint64_t stageOff = 0;             // ...its offset in the staging buffer
        uint32_t maxH = 0;
        double ms = 0.0;
    };
    void build(Job &j);                   // on the worker: the strip, its mips, the rectangles
    // A WHOLE LEVEL'S INPUTS, read ahead (start: every level's at once -- the boot pass 2026-10-14): the tiles, the
    // rocks, the shore, the bed and the far forest over its square; build(j, &p) takes them instead of reading its own
    struct Prep {
        DemTiles::View view;
        RockTiles::View rv;
        Shore shore;
        std::vector<uint8_t> canopy;
        bool ok = false;
    };
    Prep prepLevel(int k, int64_t ci, int64_t cj);
    std::future<std::vector<Job>> startJobs_;          // beginStart's levels, built
    std::chrono::steady_clock::time_point startT0_;
    Vec3 startEye_;
    void build(Job &j, Prep *pre);
    void upload(Falcor::RenderContext *ctx, const Job &j);
    bool wantCorner(int k, const Vec3 &eye, int64_t *ci, int64_t *cj) const;
    void workerLoop();
    // THE STAGING RING: one persistently mapped upload buffer in kSlot slots; a
    // strip's job gets a slot, the WORKER writes the strip into it, and the main
    // thread only records the copies (Falcor's updateSubresourceData copied every
    // byte on the main thread -- ~2 ms a 1.4 MB strip). A slot is used again only
    // kSlotLagFrames frames after its copies were recorded.
    static constexpr uint64_t kSlot = 4ull << 20;
    static constexpr int kSlots = 16;
    static constexpr uint64_t kSlotLagFrames = 8;
    Falcor::ref<Falcor::Buffer> stageBuf_;
    uint8_t *stagePtr_ = nullptr;
    // VULKAN: the rectangles go up through a compute copy instead (shaders/ClipUpload.cs.slang) -- D3D12's
    // CopyTextureRegion from the staging slot has no Vulkan twin here, and Falcor's sub-rectangle upload
    // crashed inside gfx (2026-10-17). tex and stageBuf_ are then shader-visible too.
    bool vk_ = false;
    Falcor::ref<Falcor::Device> device_;
    Falcor::ref<Falcor::ComputePass> vkCopy_;
    void uploadVk(Falcor::RenderContext *ctx, const Job &j);
    uint64_t slotFrame_[kSlots] = {};
    int nextSlot_ = 0;
    int askSlot_ = -1, doneSlot_ = -1;   // the slot of the job asked for / just finished
    uint64_t frame_ = 0;
    std::thread worker_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool quit_ = false;
    Job ask_;            // the job asked for (level -1: none)
    Job done_;           // a finished job (level -1: none)
    bool busy_ = false;
};

}  // namespace v2
