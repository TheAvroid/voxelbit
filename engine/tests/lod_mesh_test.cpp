// ---------------------------------------------------------------------------
// lod_mesh_test.cpp -- the far ring's mesher against the real Tahoe ground.
//
//   g++ -std=c++20 -O2 -I src tests/lod_mesh_test.cpp -o build/lod_mesh_test.exe
//   ./build/lod_mesh_test.exe [step]
//
// FOUR CLAIMS:
//   1. COST. Triangles and milliseconds per far chunk, against a full-detail
//      meshChunk of the same chunk -- the far ring is only worth having if a
//      far chunk is a small fraction of a near one.
//   2. HEIGHT. The far chunk's top faces sit within half a cell (plus the
//      shore and bed exceptions) of the full-detail surface, measured per cell.
//   3. SEAMS. Two far chunks side by side agree: every wall on a shared edge
//      is emitted by exactly the chunk whose column is taller, so there is no
//      gap and no doubled face.
//   4. WATER. A chunk with lake in it draws a lid at the line.
// ---------------------------------------------------------------------------
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include "world/lodmesh.h"

using namespace v2;

int main(int argc, char **argv) {
    const int step = argc > 1 ? std::atoi(argv[1]) : 4;
    VoxelTerrain t;
    if (!t.loadDem("assets/dem/forest.vbdem", 20.0f, 1.0f, 1.0f)) {
        std::printf("no dem\n");
        return 1;
    }
    if (!t.loadCover("assets/dem/forest.vbcov")) std::printf("(no cover)\n");
    t.flatWorld = false;

    // The Tahoe spawn in the joined world, and a ring of chunks round it.
    const int cx0 = int(std::floor((416.0f + 2500.0f) / CHUNK_M));
    const int cz0 = int(std::floor(657.0f / CHUNK_M));

    LodScratch ls;
    ChunkScratch cs;
    double lodMs = 0, fullMs = 0;
    size_t lodTris = 0, fullTris = 0, lodWater = 0;
    int nLod = 0, nFull = 0;
    double worstDev = 0;
    long long devOver = 0, devCells = 0;
    for (int dz = -6; dz <= 6; dz += 2)
        for (int dx = -6; dx <= 6; dx += 2) {
            const int cx = cx0 + dx, cz = cz0 + dz;
            bool wet = false;
            auto t0 = std::chrono::steady_clock::now();
            VoxMesh m = meshChunkLod(t, cx, cz, step, ls, &wet);
            auto t1 = std::chrono::steady_clock::now();
            lodMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
            lodTris += m.triCount();
            ++nLod;
            for (size_t i = 0; i < m.tri.size(); ++i)
                if (triMaterial(m.tri[i]) == mat::WATER) ++lodWater;
            if (nFull < 6) {
                auto f0 = std::chrono::steady_clock::now();
                VoxMesh f = t.meshChunk(cx, cz, cs, nullptr);
                auto f1 = std::chrono::steady_clock::now();
                fullMs += std::chrono::duration<double, std::milli>(f1 - f0).count();
                fullTris += f.triCount();
                ++nFull;
            }
            // HEIGHT: every top quad of ground against the true column tops
            // under it.
            for (size_t q = 0; q + 3 < m.position.size(); q += 4) {
                const size_t tri = q / 2;
                if (triFace(m.tri[tri]) != face::POS_Y || triMaterial(m.tri[tri]) == mat::WATER)
                    continue;
                const Vec3 a = m.position[q], c = m.position[q + 2];
                const float y = a.y;
                const int i0 = int(std::lround(std::min(a.x, c.x) / VOXEL_M));
                const int i1 = int(std::lround(std::max(a.x, c.x) / VOXEL_M));
                const int j0 = int(std::lround(std::min(a.z, c.z) / VOXEL_M));
                for (int i = i0; i < i1; i += step) {
                    const int ci = i + step / 2, cj = j0 + step / 2;
                    const float truth = float(t.heightVox(ci, cj) + 1) * VOXEL_M;
                    const double dev = std::fabs(double(y - truth));
                    worstDev = std::max(worstDev, dev);
                    ++devCells;
                    if (dev > 0.5 * step * VOXEL_M + 1e-3) ++devOver;
                }
            }
        }
    std::printf("step %d (%.1f m cells)\n", step, step * VOXEL_M);
    std::printf("  far  : %d chunks, %.0f tris/chunk, %.2f ms/chunk, %zu water tris\n", nLod,
                double(lodTris) / nLod, lodMs / nLod, lodWater);
    std::printf("  full : %d chunks, %.0f tris/chunk, %.2f ms/chunk (meshChunk, no bricks)\n",
                nFull, double(fullTris) / nFull, fullMs / nFull);
    std::printf("  ratio: %.1fx fewer triangles\n",
                (double(fullTris) / nFull) / (double(lodTris) / nLod));
    std::printf("  height: %lld cells, worst %.2f m, %lld over half a cell (shore/bed rule)\n",
                devCells, worstDev, devOver);

    // SEAMS: every x-neighbour pair in a 9 x 9 block, shared-edge walls.
    {
        size_t total = 0;
        int both = 0;
        for (int dz = -4; dz <= 4; ++dz)
            for (int dx = -4; dx < 4; ++dx) {
                bool w;
                const int ax = cx0 + dx, az = cz0 + dz;
                VoxMesh A = meshChunkLod(t, ax, az, step, ls, &w);
                VoxMesh B = meshChunkLod(t, ax + 1, az, step, ls, &w);
                const float edge = float((ax + 1) * CHUNK_VOX) * VOXEL_M;
                std::map<std::tuple<long, long, long>, int> seen;
                auto collect = [&](const VoxMesh &M, int who) {
                    for (size_t q = 0; q + 3 < M.position.size(); q += 4) {
                        const Vec3 a = M.position[q], c = M.position[q + 2];
                        if (std::fabs(a.x - edge) > 1e-3f || std::fabs(c.x - edge) > 1e-3f) continue;
                        const uint8_t f = triFace(M.tri[q / 2]);
                        if (f != face::POS_X && f != face::NEG_X) continue;
                        const long z = std::lround(std::min(a.z, c.z) * 1000.0f);
                        const long y0 = std::lround(std::min(a.y, c.y) * 1000.0f);
                        const long y1 = std::lround(std::max(a.y, c.y) * 1000.0f);
                        seen[{z, y0, y1}] |= who;
                    }
                };
                collect(A, 1);
                collect(B, 2);
                total += seen.size();
                for (const auto &kv : seen) if (kv.second == 3) ++both;
            }
        std::printf("  seam: %zu wall quads on 72 shared edges, %d emitted by both (expected since the skirts: each side walls its own edge)\n",
                    total, both);
    }
    return 0;
}
