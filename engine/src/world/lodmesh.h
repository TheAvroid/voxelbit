#pragma once
// ---------------------------------------------------------------------------
// THE FAR RING -- terrain past the full-detail disc, meshed at a coarser cell.
//
// (user 2026-09-27: "double the render distance ... make sure it still looks
//  good at a distance while still performing at a high level".)
//
// WHY NOT MORE FULL-DETAIL CHUNKS. Measured 2026-09-18 (--view ladder): a
// full-detail chunk costs ~9 MB of GPU memory all-in, and --view 18 already
// fills a 4070. Doubling the radius is four times the chunks -- ~30 GB.
//
// WHY THIS IS NOT A LOSS OF DETAIL ANYONE CAN SEE. The camera is 90 degrees
// vertical over ~1154 internal rows (DLSS balanced at 1990 out), so a pixel is
// 0.4-0.7 m across at 384 m and 0.8-1.3 m at 768 m. A 10 cm voxel out there is
// a tenth of a pixel: the full-detail mesh would spend its triangles on
// shimmer. A 0.4 m cell is about one pixel at the inner edge of the ring and
// under one at the outer, which is the Distant Horizons rule -- detail falls
// with distance at the rate the screen does.
//
// WHAT IS KEPT, AND WHERE IT COMES FROM. The same VoxelTerrain the near mesher
// asks, sampled once per cell at the cell's middle column: the height, the
// surface material (photograph, snow, soil, litter), the grass (a cell whose
// sample column carries a blade wears the blade's colour -- so the share of
// green over a hillside is the share the blades cover, statistically), the
// lakes, and the soil/rock/bedrock banding on the walls. The device still
// shades by hashing the 10 cm voxel the hit lands in (Trace groundShade), so a
// 0.4 m face carries the same per-voxel grain as the near ground does.
//
// WHAT IS DROPPED. Blades as geometry, foam, waves, and the edit layer -- a
// hole dug and walked away from fills back in past 384 m. All four are
// sub-pixel or nearly so at the distances this is drawn at.
//
// CELLS ARE CUBES. Heights are quantised to the cell, so a slope steps in
// 0.4 m terraces rather than being a 0.4 m column with 10 cm heights -- that
// keeps the voxel look and merges far better (a run of equal heights is one
// quad). The two exceptions are lake beds, pushed under the water line, and dry
// shore cells, never pushed under it -- otherwise the rounding digs a dry pit
// beside every lake.
//
// SEAMS. Heights are padded by two cells, exactly as meshChunk pads its
// voxels, so two far chunks side by side agree on their shared wall. Where a
// far chunk meets the full-detail disc, the far chunk under the disc is simply
// not drawn (World::rebuildTlas skips a far key whose near chunk is resident),
// and the mismatch at the join is at most half a cell of height -- a fraction
// of a pixel at 384 m.
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "world/voxelworld.h"

namespace v2 {

// ONE PER WORKER, like ChunkScratch and for the same reasons: every element is
// written before it is read, and the memo validates itself.
// How much more of the ground a far cell counts as grass than the blade
// density says: the near blades are seen edge-on and stack. See the grass note
// in meshChunkLod.
constexpr float kFarGrassSeen = 3.5f;
constexpr float kFarGrassSeenTropics = 1.6f;   // see the tropics' far grass, below

struct LodScratch {
    TerrainMemo memo;
    std::vector<int32_t> raw;   // sampled height, padded by two
    std::vector<int32_t> q;     // quantised height, padded by two
    std::vector<int32_t> line;  // the lake line, padded by two
    std::vector<uint8_t> wet;   // padded by one
    std::vector<uint8_t> top;   // what the top face wears, padded by one
    std::vector<uint8_t> wall;  // what the wall's top band wears, padded by one
    std::vector<uint8_t> blade; // the turf on the cell, in voxels, 0 = bare
    std::vector<uint8_t> mid;   // its top shaded as mid-blade (the tropics' far turf), padded by one
};

// `step` is the cell in voxels: 2, 4, 8 or 16 (CHUNK_VOX must divide by it).
inline VoxMesh meshChunkLod(const VoxelTerrain &t, int cx, int cz, int step, LodScratch &sc,
                            bool *hasWater) {
    VoxMesh m;
    const int S = step;
    const int n = CHUNK_VOX / S;
    const int P2 = n + 4, P1 = n + 2;
    const int I0 = cx * CHUNK_VOX, J0 = cz * CHUNK_VOX;
    const float s = VOXEL_M;
    TerrainMemo &memo = sc.memo;

    m.position.reserve(size_t(n) * n * 6);
    m.index.reserve(size_t(n) * n * 9);
    m.tri.reserve(size_t(n) * n * 3);

    sc.raw.resize(size_t(P2) * P2);
    sc.q.resize(size_t(P2) * P2);
    sc.line.resize(size_t(P2) * P2);
    sc.wet.resize(size_t(P1) * P1);
    sc.top.resize(size_t(P1) * P1);
    sc.wall.resize(size_t(P1) * P1);
    sc.blade.resize(size_t(P1) * P1);
    sc.mid.resize(size_t(P1) * P1);
    auto I2 = [&](int a, int b) { return size_t(b + 2) * P2 + size_t(a + 2); };
    auto I1 = [&](int a, int b) { return size_t(b + 1) * P1 + size_t(a + 1); };
    // The world voxel column a cell is sampled at: its middle.
    auto CI = [&](int a) { return I0 + a * S + S / 2; };
    auto CJ = [&](int b) { return J0 + b * S + S / 2; };

    // -- THE GATHER ---------------------------------------------------------
    // One height and one lake line per cell, over the padded span. Inner loop
    // on x, as meshChunk's is, so the memo's lattice cells stay warm.
    for (int b = -2; b <= n + 1; ++b)
        for (int a = -2; a <= n + 1; ++a) {
            const int ci = CI(a), cj = CJ(b);
            sc.raw[I2(a, b)] = t.heightVox(ci, cj, memo);
            sc.line[I2(a, b)] = t.lakeLineAt(t.wx(ci), t.wx(cj), memo);
        }

    // WET: the same depth rule ColumnStack::gather applies, per cell.
    bool anyWet = false;
    for (int b = -1; b <= n; ++b)
        for (int a = -1; a <= n; ++a) {
            const int hc = sc.raw[I2(a, b)], ln = sc.line[I2(a, b)];
            bool w = t.deepWet(hc, ln);
            if (!w && t.fringeWet(hc, ln))
                w = t.deepWet(sc.raw[I2(a - 1, b)], sc.line[I2(a - 1, b)]) ||
                    t.deepWet(sc.raw[I2(a + 1, b)], sc.line[I2(a + 1, b)]) ||
                    t.deepWet(sc.raw[I2(a, b - 1)], sc.line[I2(a, b - 1)]) ||
                    t.deepWet(sc.raw[I2(a, b + 1)], sc.line[I2(a, b + 1)]);
            sc.wet[I1(a, b)] = w ? 1u : 0u;
            if (w && a >= 0 && a < n && b >= 0 && b < n) anyWet = true;
        }
    *hasWater = anyWet;

    // -- QUANTISE ------------------------------------------------------------
    // The top of a column is at (h + 1) voxels, so a cube's top lands on a
    // multiple of S when h + 1 does. The outer pad ring has no wet flag; it
    // uses deepWet alone, which differs from the full rule only on a fringe
    // cell two cells outside the chunk -- a wall nobody can see.
    for (int b = -2; b <= n + 1; ++b)
        for (int a = -2; a <= n + 1; ++a) {
            const int hc = sc.raw[I2(a, b)], ln = sc.line[I2(a, b)];
            int qv = floorDiv(hc + 1 + S / 2, S) * S - 1;
            const bool inner = a >= -1 && a <= n && b >= -1 && b <= n;
            const bool w = inner ? sc.wet[I1(a, b)] != 0u : t.deepWet(hc, ln);
            if (w) {
                // A LAKE BED IS NEVER ROUNDED UP (2026-09-28, the swamp). The
                // rounding above can lift it half a cell -- 0.2 or 0.4 m -- and
                // the swamp's water is only 0.8 m deep, so far water came out a
                // hand's depth over its bed: blackwater that thin shows the bed
                // and the sky and reads pale, a stair of pale chunks at the ring.
                qv = mini(qv, hc);
                // The bed must stay under the water's top at (line + 1).
                if (qv > ln - 1) qv = ln - 1;
            } else if (ln != VoxelTerrain::kNoWaterVox && qv < hc) {
                // A dry shore cell must not be rounded down into a pit.
                qv = hc;
            }
            sc.q[I2(a, b)] = qv;
        }

    // -- MATERIALS, AND THE GRASS ---------------------------------------------
    // The slope topMaterial reads is a difference across two VOXELS; across
    // two cells it is S times larger, so it is divided back down.
    //
    // THE GRASS IS A LAYER NOW, NOT A COLOUR (user 2026-09-27, twice: "the
    // grass is still not loading in at a distance. it needs to load in at all
    // ranges"). The near ring's blades are sparse -- the density field sits at
    // 0.1-0.3 over most of the Sierra (tests: 56% of ground under 0.1, most of
    // the rest 0.1-0.3), mean 3.4 voxels tall -- and read as a carpet only
    // because from standing height you see them edge-on, stacked. The last cut
    // asked four columns and needed two of them grassy, which at those densities
    // left most far cells bare soil: brown hills that turned green as you
    // walked up to them.
    //
    // So a far cell asks the density itself -- VoxelTerrain::grassDensityAt,
    // the SAME rule the blades are rolled by -- and is grass with a chance of
    // 3.5x it (the edge-on stacking), capped at one. A grass cell carries a
    // layer as tall as its blades, with blade material on its top and sides and
    // a strand code whose base is the soil: the device shades the sides as the
    // blade ramp, dark at the root, light at the tip, exactly as it shades a
    // near blade. It is a turf you can see the height of against the sky, not
    // paint.
    for (int b = -1; b <= n; ++b)
        for (int a = -1; a <= n; ++a) {
            const int ci = CI(a), cj = CJ(b);
            const int hc = sc.raw[I2(a, b)];
            const int slope =
                std::max(std::abs(sc.raw[I2(a + 1, b)] - sc.raw[I2(a - 1, b)]),
                         std::abs(sc.raw[I2(a, b + 1)] - sc.raw[I2(a, b - 1)])) /
                S;
            const uint8_t tm = t.topMaterial(ci, cj, hc, slope, memo);
            uint8_t surf = tm;
            uint8_t rows = 0;
            bool midBlade = false;
            if (!sc.wet[I1(a, b)]) {
                float lo = 0.0f, hi = 0.0f;
                const float p = t.grassDensityAt(ci, cj, tm, memo, &lo, &hi);
                // THE TROPICS' FAR GRASS (user 2026-10-02: "the grass is not loading at a
                // distance properly in the tropics"): its blades are pale to the tip, so a
                // turf over 84% of the pasture's far cells, its top shaded as the tip,
                // drew the far pasture nearly white and striped. Near, the same field
                // from above is tips AMONG green ground -- so the far turf is rolled at
                // 1.6x the density (not 3.5x) and its top shaded as the middle of the blade.
                const bool trop = t.hasTropicsMap() && t.tropicsMapAt(t.wx(ci), t.wx(cj)) >= 0.5f;
                if (p > 0.0f &&
                    hashUnit(0x6A7Fu, hashU32(uint32_t(ci), uint32_t(cj))) < std::min(1.0f, p * (trop ? kFarGrassSeenTropics : kFarGrassSeen))) {
                    rows = uint8_t(std::max(1, std::min(24, int(0.5f * (lo + hi) + 0.5f))));
                    surf = t.bladeMaterial(ci, cj, rows, tm, memo);
                    if (trop) midBlade = true;
                }
            }
            sc.top[I1(a, b)] = surf;
            sc.wall[I1(a, b)] = tm;
            sc.blade[I1(a, b)] = rows;
            sc.mid[I1(a, b)] = midBlade ? 1u : 0u;
        }

    auto Q = [&](int a, int b) { return sc.q[I2(a, b)]; };
    auto TOP = [&](int a, int b) { return sc.top[I1(a, b)]; };
    auto WALL = [&](int a, int b) { return sc.wall[I1(a, b)]; };
    auto G = [&](int a, int b) { return int(sc.blade[I1(a, b)]); };
    // THE TOP OF EVERYTHING IN THE COLUMN: the ground, then the turf on it.
    auto TT = [&](int a, int b) { return sc.q[I2(a, b)] + int(sc.blade[I1(a, b)]); };
    auto WET = [&](int a, int b) { return sc.wet[I1(a, b)] != 0u; };
    auto LINE = [&](int a, int b) { return sc.line[I2(a, b)]; };

    // -- TOP FACES, MERGED ALONG X -------------------------------------------
    for (int b = 0; b < n; ++b) {
        int a = 0;
        while (a < n) {
            const int top = TT(a, b);
            const uint8_t tm = TOP(a, b);
            const int g = G(a, b);
            int k = a + 1;
            while (k < n && TT(k, b) == top && TOP(k, b) == tm && G(k, b) == g) ++k;
            // corners from integers, one rounding each -- see expandBrick
            const float x0 = float(I0 + a * S) * s, x1 = float(I0 + k * S) * s;
            const float z0 = float(J0 + b * S) * s, z1 = float(J0 + (b + 1) * S) * s;
            const float y = float(top + 1) * s;
            // The blade's base is the first row above the soil; the top face is
            // shaded by the voxel under it, row `top`, so it reads as the tip.
            // (the tropics' far turf reads as the middle of its blade -- see above)
            const uint8_t code = g ? strandCodeFor(top - (sc.mid[I1(a, b)] ? std::max(0, g / 2 - 1) : g - 1)) : uint8_t(0);
            m.addQuad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}, tm, face::POS_Y, code);
            a = k;
        }
    }

    // -- THE WATER'S LID, MERGED ALONG X -------------------------------------
    // Flat at the line: no crest, no shore lift. The bed above is drawn under
    // it and seen through it, as it is near.
    if (anyWet) {
        for (int b = 0; b < n; ++b) {
            int a = 0;
            while (a < n) {
                if (!WET(a, b)) { ++a; continue; }
                const int ln = LINE(a, b);
                int k = a + 1;
                while (k < n && WET(k, b) && LINE(k, b) == ln) ++k;
                const float x0 = float(I0 + a * S) * s, x1 = float(I0 + k * S) * s;
                const float z0 = float(J0 + b * S) * s, z1 = float(J0 + (b + 1) * S) * s;
                const float y = float(ln + 1) * s;
                m.addQuad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}, mat::WATER,
                          face::POS_Y);
                a = k;
            }
        }
    }

    // -- WALLS, MERGED ALONG THEIR OWN AXIS ----------------------------------
    // meshChunk's bands at cell scale, under the turf: the blade layer first
    // (blade material, the blade's ramp), then one cell of the surface
    // material, one of soil (none under bare rock), rock to kBedrockVox below
    // the surface, bedrock under that. The soil band is a whole cell rather
    // than the varying crust, so a run is not broken at every crust change.
    auto band = [&](int a, int b, int dir, int lo, int hi, uint8_t mtl, int run, uint8_t code) {
        if (hi <= lo) return;
        const bool alongZ = (dir == 0 || dir == 1);
        // corners from integers, one rounding each -- see expandBrick
        const float x0 = float(I0 + a * S) * s;
        const float x1 = float(I0 + (a + (alongZ ? 1 : run)) * S) * s;
        const float z0 = float(J0 + b * S) * s;
        const float z1 = float(J0 + (b + (alongZ ? run : 1)) * S) * s;
        const float y0 = float(lo) * s, y1 = float(hi) * s;
        switch (dir) {
            case 0: m.addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, mtl, face::POS_X, code); break;
            case 1: m.addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, mtl, face::NEG_X, code); break;
            case 2: m.addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, mtl, face::POS_Z, code); break;
            default: m.addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, mtl, face::NEG_Z, code); break;
        }
    };
    static const int kDa[4] = {1, -1, 0, 0};
    static const int kDb[4] = {0, 0, 1, -1};
    // -- A SKIRT ON EVERY OUTER EDGE (user 2026-09-27: "theres skinny seems in
    //    the terrain at a distance") --------------------------------------------
    //
    // A wall is emitted only where this cell stands above the neighbour it
    // SAMPLED -- which, over the chunk edge, is this chunk's guess at the
    // ground next door. The guess is wrong exactly where the neighbour is a
    // different kind of chunk: the detail disc (true 10 cm heights, no turf),
    // or the other far band (0.8 m rounding against 0.4). Where the guess was
    // higher than the truth, no wall was drawn and a slot opened along the
    // join with the sky behind it -- a bright hairline tracing the ring over the
    // hills. So every cell on the chunk's own border walls down past anything
    // the neighbour can be: one turf (up to 6 voxels) and two rounding steps.
    // It hides inside the neighbour's ground wherever the guess was right.
    const int skirt = 2 * S + 8;
    auto NB = [&](int a, int b, int da, int db) {
        const int an = a + da, bn = b + db;
        const int v = TT(an, bn);
        if (an >= 0 && an < n && bn >= 0 && bn < n) return v;
        return std::min(v, TT(a, b)) - skirt;
    };
    for (int d = 0; d < 4; ++d) {
        const int da = kDa[d], db = kDb[d];
        const bool alongZ = (d == 0 || d == 1);
        for (int outer = 0; outer < n; ++outer) {
            int inner = 0;
            while (inner < n) {
                const int a = alongZ ? outer : inner;
                const int b = alongZ ? inner : outer;
                const int top = TT(a, b);
                const int nb = NB(a, b, da, db);
                if (top <= nb) { ++inner; continue; }
                const int hc = Q(a, b);
                const int g = G(a, b);
                const uint8_t tm = WALL(a, b);
                const uint8_t bm = TOP(a, b);
                int k = inner + 1;
                while (k < n) {
                    const int a2 = alongZ ? outer : k;
                    const int b2 = alongZ ? k : outer;
                    if (TT(a2, b2) != top || NB(a2, b2, da, db) != nb || WALL(a2, b2) != tm ||
                        G(a2, b2) != g || TOP(a2, b2) != bm)
                        break;
                    ++k;
                }
                const int run = k - inner;
                int cursor = top + 1;
                if (g > 0) {   // the turf's own side, as a blade
                    const int turfLo = std::max(nb + 1, hc + 1);
                    band(a, b, d, turfLo, cursor, bm, run, strandCodeFor(hc + 1));
                    cursor = turfLo;
                }
                if (cursor > nb + 1) {
                    const int surfLo = std::max(nb + 1, cursor - S);
                    band(a, b, d, surfLo, cursor, tm, run, 0);
                    cursor = surfLo;
                }
                if (cursor > nb + 1) {
                    if (tm != mat::ROCK) {
                        const int soilLo = std::max(nb + 1, cursor - S);
                        band(a, b, d, soilLo, cursor, mat::SOIL_0, run, 0);
                        cursor = soilLo;
                    }
                    const int rockLo = std::max(nb + 1, hc - t.kBedrockVox + 1);
                    if (cursor > rockLo) {
                        band(a, b, d, rockLo, cursor, mat::ROCK, run, 0);
                        cursor = rockLo;
                    }
                    if (cursor > nb + 1) band(a, b, d, nb + 1, cursor, mat::BEDROCK, run, 0);
                }
                inner = k;
            }
        }
    }
    return m;
}

// ---------------------------------------------------------------------------
// THE HORIZON -- the land past the far ring, out to kilometres.
//
// (user 2026-10-01, at Kualoa: "I want to see mountains and cliffs".) The far
// ring ends at 768 m, and past it the world was haze over a sea-level line:
// the Ko'olau's 600 m ridges 1-3 km behind the beach were simply not drawn. So
// big TILES (205 m and 819 m), meshed once at 6.4-25.6 m cells and kept, fill
// everything from the far ring's edge out (World::updateHorizon picks them).
//
// IT LIES UNDER THE TRUE GROUND, so nowhere it overlaps a nearer ring can it
// show: a cell's top is the LOWEST of its four corners and its middle, sunk
// kHorizonSinkVox and floored to the quantum. The water's lid sits
// kHorizonLidVox under the line, beneath the far ring's own lid. Past the far
// ring a metre is nothing; inside it, everything here is buried.
//
// FOREST IS A CANOPY (user 2026-10-01, at Tahoe, of the first cut: "the LODS
// broke" -- every wooded ridge past 768 m was bare painted ground, a lime and
// dark checkerboard where the far ring's trees stopped). The measured crowns
// (the lidar's .vbtrees) are laid over the tile as DOMES -- each tree its height
// at its centre, falling off across its crown radius -- and a cell's top is the
// highest crown over it, in ONE dark foliage tone (the blade ramp's darkest,
// which is the pines' own foliage; the tropics' forest greens there). Where the
// tile overlaps the far ring (at most ~290 m of it) the canopy stands among the
// ring's real trees, at their own height -- a forest seen from that far is that.
// Cells with no crown keep the ground, never a bright blade tip.
//
// ONE MESH PER MATERIAL TABLE (slotOf: 0 the wood's, 1 desert, 2 arctic, 3
// tropics): a tile can cross a seam, and a table is per instance.
// ---------------------------------------------------------------------------
constexpr int kHorizonSinkVox = 10;   // 1 m under the lowest corner
constexpr int kHorizonLidVox = 3;     // the water's lid 0.3 m under its line

struct HorizonMesh {
    VoxMesh m[4];
    bool any() const { return m[0].triCount() + m[1].triCount() + m[2].triCount() + m[3].triCount() > 0; }
};

template <typename SlotOf>
inline void meshHorizonTile(const VoxelTerrain &t, int I0, int J0, int n, int S, LodScratch &sc, HorizonMesh &out,
                            const SlotOf &slotOf) {
    const float s = VOXEL_M;
    const int Q = std::max(2, S / 4);        // the height quantum: a quarter cell
    const int PC = n + 3;                    // corners -1..n+1
    const int P1 = n + 2;                    // cells -1..n
    TerrainMemo &memo = sc.memo;
    sc.raw.resize(size_t(PC) * PC);          // corner heights
    sc.q.resize(size_t(P1) * P1);            // the cell's top
    sc.line.resize(size_t(P1) * P1);         // the cell's lake line
    sc.wet.resize(size_t(P1) * P1);
    sc.top.resize(size_t(P1) * P1);          // top face material
    sc.wall.resize(size_t(P1) * P1);         // wall material
    sc.blade.resize(size_t(P1) * P1);        // the strand code of the top, 0 = none
    std::vector<uint8_t> slot(size_t(P1) * P1);
    // THE CANOPY: the highest measured crown over each cell, metres above its ground
    std::vector<float> crown(size_t(P1) * P1, 0.0f);
    std::vector<uint8_t> leafy(size_t(P1) * P1, 0);   // the cell is a block of canopy: its walls are foliage too
    {
        const float cellM = float(S) * VOXEL_M;
        const float X0 = float(I0 - S) * VOXEL_M, Z0 = float(J0 - S) * VOXEL_M;   // cell -1's corner
        const float X1 = X0 + float(P1) * cellM, Z1 = Z0 + float(P1) * cellM;
        const float pad = 8.0f;
        const int c0x = int(std::floor((X0 - pad) / CHUNK_M)), c1x = int(std::floor((X1 + pad) / CHUNK_M));
        const int c0z = int(std::floor((Z0 - pad) / CHUNK_M)), c1z = int(std::floor((Z1 + pad) / CHUNK_M));
        for (int cz = c0z; cz <= c1z; ++cz)
            for (int cx = c0x; cx <= c1x; ++cx) {
                const std::vector<uint32_t> *in = t.lidarTreesIn(cx, cz);
                if (!in) continue;
                for (uint32_t ti : *in) {
                    const auto &tr = t.lidarTree(ti);
                    if (tr.h < 4.0f) continue;   // shrubs are ground at this range
                    const float reach = std::max(tr.r, 0.5f * cellM);
                    const int a0 = std::max(0, int(std::floor((tr.x - reach - X0) / cellM)));
                    const int a1 = std::min(P1 - 1, int(std::floor((tr.x + reach - X0) / cellM)));
                    const int b0 = std::max(0, int(std::floor((tr.z - reach - Z0) / cellM)));
                    const int b1 = std::min(P1 - 1, int(std::floor((tr.z + reach - Z0) / cellM)));
                    for (int b = b0; b <= b1; ++b)
                        for (int a = a0; a <= a1; ++a) {
                            const float dx = X0 + (float(a) + 0.5f) * cellM - tr.x, dz = Z0 + (float(b) + 0.5f) * cellM - tr.z;
                            const float d = std::sqrt(dx * dx + dz * dz) / (reach + 0.35f * cellM);
                            if (d > 1.0f) continue;
                            float &c = crown[size_t(b) * P1 + size_t(a)];
                            c = std::max(c, tr.h * (1.0f - 0.35f * d * d));
                        }
                }
            }
    }
    auto IC = [&](int a, int b) { return size_t(b + 1) * PC + size_t(a + 1); };
    auto I1 = [&](int a, int b) { return size_t(b + 1) * P1 + size_t(a + 1); };

    for (int b = -1; b <= n + 1; ++b)
        for (int a = -1; a <= n + 1; ++a) sc.raw[IC(a, b)] = t.heightVox(I0 + a * S, J0 + b * S, memo);

    const CoverField &cv = t.cover();
    for (int b = -1; b <= n; ++b)
        for (int a = -1; a <= n; ++a) {
            const int ci = I0 + a * S + S / 2, cj = J0 + b * S + S / 2;
            const float x = t.wx(ci), z = t.wx(cj);
            const int hc = t.heightVox(ci, cj, memo);
            const int ln = t.lakeLineAt(x, z, memo);
            const int c00 = sc.raw[IC(a, b)], c10 = sc.raw[IC(a + 1, b)], c01 = sc.raw[IC(a, b + 1)],
                      c11 = sc.raw[IC(a + 1, b + 1)];
            const int lo = std::min(std::min(std::min(c00, c10), std::min(c01, c11)), hc);
            const bool w = t.deepWet(hc, ln);
            int q;
            if (w) {
                q = std::min(lo, ln - kHorizonLidVox - 1);
            } else {
                q = floorDiv(lo - kHorizonSinkVox + 1, Q) * Q - 1;
                // a dry shore cell never sinks under its water's lid: no dark notch at a beach
                if (ln != VoxelTerrain::kNoWaterVox && q < ln - kHorizonLidVox) q = ln - kHorizonLidVox;
            }
            const int slope = std::max(std::abs(c10 - c00) + std::abs(c11 - c01), std::abs(c01 - c00) + std::abs(c11 - c10)) /
                              (2 * S);
            const uint8_t tm = t.topMaterial(ci, cj, hc, slope, memo);
            uint8_t surf = tm, code = 0;
            const float crownM = w ? 0.0f : crown[I1(a, b)];
            if (crownM > 0.0f) {
                // the canopy's top: the crowns over this cell, on its TRUE ground (not the
                // sunk one), quantised; the cell becomes a block of foliage
                q = std::max(q, floorDiv(lo + int(crownM * 10.0f) + 1, Q) * Q - 1);
                leafy[I1(a, b)] = 1;
            }
            if (!w) {
                const float can = t.lidarCanopy(x, z);
                const bool forest = crownM > 0.0f ||
                    (can < 0.0f && cv.ok() && cv.at(x, z) == CoverField::Forest && slope < 2);
                if (forest && t.tropicsAt(x, z)) {
                    // the tropics' ramp has its own wet-forest greens (entries 4/5)
                    surf = uint8_t(mat::GROUND_0 + 4 + (hashUnit(0xC40Bu, hashU32(uint32_t(ci), uint32_t(cj))) < 0.4f ? 1 : 0));
                } else if (forest) {
                    // THE CODE IS THE ROW THE SHADE IS READ AT (Trace groundShade:
                    // row = face row - base). Base at the face's own row is the
                    // ramp's darkest -- a crown in shade -- one under it the next.
                    surf = t.bladeMaterial(ci, cj);
                    code = strandCodeFor(q - (hashUnit(0xC40Bu, hashU32(uint32_t(ci), uint32_t(cj))) < 0.35f ? 1 : 0));
                } else if (can >= 0.0f && can > 0.25f) {
                    // crowns too small to raise, or the gaps between them: the ground in shade
                    surf = tm;
                } else {
                    float glo = 0.0f, ghi = 0.0f;
                    const float p = t.grassDensityAt(ci, cj, tm, memo, &glo, &ghi);
                    if (p > 0.0f &&
                        hashUnit(0x6A7Fu, hashU32(uint32_t(ci), uint32_t(cj))) < std::min(1.0f, p * kFarGrassSeen)) {
                        const int rows = std::max(1, std::min(24, int(0.5f * (glo + ghi) + 0.5f)));
                        surf = t.bladeMaterial(ci, cj, rows, tm, memo);
                        code = strandCodeFor(q - 1);   // a blade's lower third: a sward from afar, never its lit tip
                    }
                }
            }
            sc.q[I1(a, b)] = q;
            sc.line[I1(a, b)] = ln;
            sc.wet[I1(a, b)] = w ? 1u : 0u;
            sc.top[I1(a, b)] = surf;
            sc.wall[I1(a, b)] = tm;
            sc.blade[I1(a, b)] = code;
            const int sl = slotOf(x, z);   // < 0: outside the measured world, not drawn
            slot[I1(a, b)] = uint8_t(sl < 0 ? 255 : std::min(3, sl));
        }

    auto Q_ = [&](int a, int b) { return sc.q[I1(a, b)]; };
    for (int b = 0; b < n; ++b)
        for (int a = 0; a < n; ++a) {
            if (slot[I1(a, b)] == 255) continue;
            VoxMesh &m = out.m[slot[I1(a, b)]];
            const int top = Q_(a, b);
            const float x0 = float(I0 + a * S) * s, x1 = float(I0 + (a + 1) * S) * s;
            const float z0 = float(J0 + b * S) * s, z1 = float(J0 + (b + 1) * S) * s;
            const float y = float(top + 1) * s;
            m.addQuad({x0, y, z0}, {x0, y, z1}, {x1, y, z1}, {x1, y, z0}, sc.top[I1(a, b)], face::POS_Y, sc.blade[I1(a, b)]);
            if (sc.wet[I1(a, b)]) {
                const float yw = float(sc.line[I1(a, b)] + 1 - kHorizonLidVox) * s;
                m.addQuad({x0, yw, z0}, {x0, yw, z1}, {x1, yw, z1}, {x1, yw, z0}, mat::WATER, face::POS_Y);
            }
            // walls down to each lower neighbour (a tile's border walls down a skirt)
            static const int kDa[4] = {1, -1, 0, 0};
            static const int kDb[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; ++d) {
                const int an = a + kDa[d], bn = b + kDb[d];
                const bool inside = an >= 0 && an < n && bn >= 0 && bn < n && slot[I1(an, bn)] != 255;
                const int nb = inside ? Q_(an, bn) : std::min(Q_(an, bn), top) - 2 * Q - 8;
                if (top <= nb) continue;
                // A WOODED SLOPE IS GREEN FROM THE SIDE TOO: the crown colour
                // runs down the wall (code and all); bare ground shows its own
                // material for two cells, then rock -- only a real cliff is grey.
                const bool foliage = leafy[I1(a, b)] != 0 || (sc.blade[I1(a, b)] != 0 && !sc.wet[I1(a, b)]);
                const uint8_t tm = foliage ? sc.top[I1(a, b)] : sc.wall[I1(a, b)];
                const float y0 = float(nb + 1) * s, y1 = float(top + 1) * s;
                const float ym = foliage ? y0 : std::max(y0, y1 - float(2 * S) * s);
                const uint8_t wc = 0;   // a wall reads the floor's scatter, never a blade row
                auto wall = [&](float lo, float hi, uint8_t mtl, uint8_t code) {
                    if (hi <= lo) return;
                    switch (d) {
                        case 0: m.addQuad({x1, lo, z0}, {x1, hi, z0}, {x1, hi, z1}, {x1, lo, z1}, mtl, face::POS_X, code); break;
                        case 1: m.addQuad({x0, lo, z0}, {x0, lo, z1}, {x0, hi, z1}, {x0, hi, z0}, mtl, face::NEG_X, code); break;
                        case 2: m.addQuad({x0, lo, z1}, {x1, lo, z1}, {x1, hi, z1}, {x0, hi, z1}, mtl, face::POS_Z, code); break;
                        default: m.addQuad({x0, lo, z0}, {x0, hi, z0}, {x1, hi, z0}, {x1, lo, z0}, mtl, face::NEG_Z, code); break;
                    }
                };
                wall(ym, y1, tm, wc);
                wall(y0, ym, mat::ROCK, 0);
            }
        }
}

}  // namespace v2
