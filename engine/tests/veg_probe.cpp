// ---------------------------------------------------------------------------
// veg_probe.cpp -- is forest.vbveg (LANDFIRE EVT, tools/evt2veg.py) the right
// vegetation, in the right place, for the --tahoe world?
//
//   g++ -std=c++20 -O2 -I src tests/veg_probe.cpp -o build/veg_probe.exe
//   ./build/veg_probe.exe            (run from the engine root)
//
// GPU-FREE: world/voxelworld.h has no Falcor in it, so this is also the g++
// compile check of VoxelTerrain::loadVeg / vegAt / vegForestNear.
//
// It reports, per side of the seam (world x -500):
//   * the group histogram over the world's cells;
//   * the species mix the weights imply over the FOREST cells;
//   * the lidar crowns (forest.vbtrees) by group, and how many have a forest
//     group to take a species from (their own, or vegForestNear);
//   * THE GEOREFERENCE: LANDFIRE's Open Water against the .vbcov's Water
//     (the lidar's hydro-flattened lakes -- an independent source) at shifts
//     of up to +-90 m. The best shift must be (0, 0) within a cell; a wrong
//     projection, a swapped axis or a block put on the wrong side of the seam
//     all show up here as a lake that only agrees somewhere else;
//   * a few named points: the fallback spawn lake, its shore, the highest
//     ground on the Tahoe side and granite near 2,700 m.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "world/voxelworld.h"

using namespace v2;

static const char *gname(const VegGroup *g) { return g ? g->name : "(none)"; }

int main() {
    VoxelTerrain T;
    if (!T.loadDem("assets/dem/forest.vbdem", 20.0f, 1.0f, 1.0f)) {
        printf("FAIL  could not load assets/dem/forest.vbdem (run from the engine root)\n");
        return 1;
    }
    const bool haveTrees = T.loadLidarTrees("assets/dem/forest.vbtrees");
    if (!T.loadCover("assets/dem/forest.vbcov")) {
        printf("FAIL  could not load assets/dem/forest.vbcov\n");
        return 1;
    }
    if (!T.loadVeg("assets/dem/forest.vbveg")) {
        printf("FAIL  could not load assets/dem/forest.vbveg\n");
        return 1;
    }
    const VegMap &V = *T.vegMap();
    const DemField &D = T.dem();
    const CoverField &C = T.cover();
    printf("veg   %d x %d cells at %.1f m, origin (%.0f, %.0f), %d groups, nearM %.0f\n  source: %s\n",
           V.width(), V.height(), V.cellM(), V.originX(), V.originZ(), V.groupCount(), V.nearM(),
           V.source().c_str());
    printf("dem   world %.0f x %.0f m, %s lidar crowns\n", D.spanX(), D.spanZ(),
           haveTrees ? std::to_string(T.lidarTreeCount()).c_str() : "no");

    const float seam = -500.0f;
    const char *sideName[2] = {"BWCA (west)", "TAHOE (east)"};
    const int G = V.groupCount();

    // -- histogram + implied species mix ------------------------------------
    for (int s = 0; s < 2; ++s) {
        std::vector<long> hist(size_t(G) + 1, 0);
        long tot = 0, forestCells = 0;
        double spp[7] = {0}, broad = 0, aspen = 0;
        for (int j = 0; j < V.height(); ++j)
            for (int i = 0; i < V.width(); ++i) {
                const float x = V.originX() + (float(i) + 0.5f) * V.cellM();
                const float z = V.originZ() + (float(j) + 0.5f) * V.cellM();
                if ((x >= seam) != (s == 1)) continue;
                const int id = V.idAt(x, z);
                ++hist[size_t(id)];
                ++tot;
                const VegGroup *g = V.group(id);
                if (g && g->forest()) {
                    ++forestCells;
                    for (int k = 0; k < 7; ++k) spp[k] += g->conifer[k] * (1.0 - g->broadleaf);
                    broad += g->broadleaf;
                    aspen += g->broadleaf * g->aspen;
                }
            }
        printf("\n== %s: %ld cells, %.1f%% forest groups\n", sideName[s], tot, 100.0 * forestCells / double(tot));
        std::vector<int> order;
        for (int id = 0; id <= G; ++id)
            if (hist[size_t(id)]) order.push_back(id);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return hist[size_t(a)] > hist[size_t(b)]; });
        for (int id : order)
            printf("  %5.1f%%  %2d  %s\n", 100.0 * hist[size_t(id)] / double(tot), id, gname(V.group(id)));
        const char *sp[7] = {"Jeffrey", "lodgepole", "white pine", "red fir", "sugar pine", "whitebark", "hemlock"};
        printf("  implied tree mix over forest cells%s:\n", s == 0 ? " (conifers are STAND-INS here)" : "");
        for (int k = 0; k < 7; ++k)
            if (spp[k] > 0) printf("    %-10s %5.1f%%\n", sp[k], 100.0 * spp[k] / forestCells);
        if (broad > 0)
            printf("    aspen      %5.1f%%\n    paper birch%5.1f%%\n", 100.0 * aspen / forestCells,
                   100.0 * (broad - aspen) / forestCells);
    }

    // -- the lidar crowns ----------------------------------------------------
    if (haveTrees) {
        for (int s = 0; s < 2; ++s) {
            std::vector<long> byG(size_t(G) + 1, 0);
            long n = 0, onForest = 0, viaNear = 0, none = 0, outside = 0;
            for (uint32_t k = 0; k < uint32_t(T.lidarTreeCount()); ++k) {
                const auto &t = T.lidarTree(k);
                if (t.h < 4.0f || (t.x >= seam) != (s == 1)) continue;
                ++n;
                const VegGroup *g = T.vegAt(t.x, t.z);
                if (!g) { ++outside; continue; }
                ++byG[size_t(V.idAt(t.x, t.z))];
                if (g->forest()) ++onForest;
                else if (T.vegForestNear(t.x, t.z)) ++viaNear;
                else ++none;
            }
            printf("\n== %s lidar crowns >= 4 m: %ld\n", sideName[s], n);
            if (!n) continue;
            printf("  on a FOREST group %5.1f%%   non-forest but a forest group within %.0f m %5.1f%%   neither %5.1f%%   off-map %ld\n",
                   100.0 * onForest / n, V.nearM(), 100.0 * viaNear / n, 100.0 * none / n, outside);
            std::vector<int> order;
            for (int id = 1; id <= G; ++id)
                if (byG[size_t(id)]) order.push_back(id);
            std::sort(order.begin(), order.end(), [&](int a, int b) { return byG[size_t(a)] > byG[size_t(b)]; });
            for (size_t q = 0; q < order.size() && q < 10; ++q)
                printf("    %5.1f%%  %s\n", 100.0 * byG[size_t(order[q])] / n, gname(V.group(order[q])));
        }
    }

    // -- georeference: LANDFIRE water vs the lidar/cover water --------------
    // Three windows: each side whole, and Tahoe's INLAND lakes alone (x < 4000:
    // west of Emerald Bay, whose steep shaded shore Landsat mixes into water).
    for (int s = 0; s < 3; ++s) {
        const float xa = s ? seam + 300.0f : -5500.0f + 300.0f;
        const float xb = s == 2 ? 4000.0f : s ? 5500.0f - 300.0f : seam - 1300.0f;
        int bdx = 0, bdz = 0;
        double best = -1, at0 = 0;
        for (int dz = -90; dz <= 90; dz += 5)
            for (int dx = -90; dx <= 90; dx += 5) {
                long both = 0, either = 0;
                for (float z = -2700.0f; z < 2700.0f; z += 10.0f)
                    for (float x = xa; x < xb; x += 10.0f) {
                        const bool cw = C.at(x, z) == CoverField::Water;
                        const VegGroup *g = V.at(x + float(dx), z + float(dz));
                        const bool vw = g && g->has(VegGroup::kWater);
                        both += (cw && vw);
                        either += (cw || vw);
                    }
                const double iou = either ? double(both) / double(either) : 0.0;
                if (dx == 0 && dz == 0) at0 = iou;
                if (iou > best) best = iou, bdx = dx, bdz = dz;
            }
        printf("\n== %s georeference: water IoU (LANDFIRE vs .vbcov) %.3f at (0,0); best %.3f at (%+d, %+d) m\n",
               s == 2 ? "TAHOE inland lakes (x < 4000)" : sideName[s], at0, best, bdx, bdz);
    }

    // -- Tahoe by altitude, and on the photo's rock ----------------------------
    {
        const int kBands = 5;
        const float lo[kBands] = {1850, 2100, 2300, 2500, 2650};
        const float hi[kBands] = {2100, 2300, 2500, 2650, 2900};
        printf("\n== TAHOE by altitude (top groups; 'rock' = cells the .vbcov calls Rock)\n");
        for (int b = 0; b < kBands + 1; ++b) {
            std::vector<long> hist(size_t(G) + 1, 0);
            long tot = 0;
            for (float z = -2995.0f; z < 3000.0f; z += 10.0f)
                for (float x = seam + 5.0f; x < 5500.0f; x += 10.0f) {
                    if (b == kBands) {
                        if (C.at(x, z) != CoverField::Rock || D.aslAt(x, z) < 2500.0f) continue;
                    } else {
                        const float a = D.aslAt(x, z);
                        if (a < lo[b] || a >= hi[b]) continue;
                    }
                    ++hist[size_t(V.idAt(x, z))];
                    ++tot;
                }
            if (b == kBands) printf("  rock >= 2500 m  %6ld:", tot);
            else printf("  %4.0f-%4.0f m     %6ld:", lo[b], hi[b], tot);
            std::vector<int> order;
            for (int id = 0; id <= G; ++id)
                if (hist[size_t(id)]) order.push_back(id);
            std::sort(order.begin(), order.end(), [&](int a, int c) { return hist[size_t(a)] > hist[size_t(c)]; });
            for (size_t q = 0; q < order.size() && q < 4; ++q)
                printf("  %s %.0f%%", gname(V.group(order[q])), 100.0 * hist[size_t(order[q])] / double(tot ? tot : 1));
            printf("\n");
        }
    }

    // -- named points --------------------------------------------------------
    auto show = [&](const char *what, float x, float z) {
        const VegGroup *g = T.vegAt(x, z), *nf = T.vegForestNear(x, z);
        const int c = C.at(x, z);
        static const char *cn[] = {"unknown", "forest", "meadow", "rock", "snow", "water"};
        printf("  %-34s (%7.1f, %7.1f)  %6.1f m asl  cover %-6s  veg: %-32s  near forest: %s\n", what, x, z,
               D.aslAt(x, z), (c >= 0 && c <= 5) ? cn[c] : "?", gname(g), gname(nf));
    };
    printf("\n== points\n");
    show("fallback spawn (7 ha lake)", 2916.0f, 657.0f);
    {   // the spawn lake's shore: walk east from the spawn until the cover leaves water
        float x = 2916.0f, z = 657.0f;
        for (int k = 0; k < 400 && C.at(x, z) == CoverField::Water; ++k) x += 2.0f;
        show("  ...its east shore", x + 15.0f, z);
    }
    {   // highest and ~2,700 m granite on the Tahoe side
        float hx = 0, hz = 0, hA = -1e9f, rx = 0, rz = 0, rd = 1e9f;
        for (float z = -2950.0f; z < 2950.0f; z += 20.0f)
            for (float x = -400.0f; x < 5450.0f; x += 20.0f) {
                const float a = D.aslAt(x, z);
                if (a > hA) hA = a, hx = x, hz = z;
                if (C.at(x, z) == CoverField::Rock && std::fabs(a - 2700.0f) < rd) rd = std::fabs(a - 2700.0f), rx = x, rz = z;
            }
        show("highest ground (Tahoe side)", hx, hz);
        show("granite near 2,700 m", rx, rz);
        // and the lowest (Emerald Bay's shore, Lake Tahoe itself)
        float lx = 0, lz = 0, lA = 1e9f;
        for (float z = -2950.0f; z < 2950.0f; z += 20.0f)
            for (float x = -400.0f; x < 5450.0f; x += 20.0f) {
                const float a = D.aslAt(x, z);
                if (C.at(x, z) != CoverField::Water && a < lA) lA = a, lx = x, lz = z;
            }
        show("lowest dry ground (Tahoe side)", lx, lz);
    }
    show("Minnesota block middle", -3000.0f, 0.0f);
    show("Minnesota, 1 km west of seam", -1500.0f, 500.0f);
    show("off the map", 9000.0f, 0.0f);
    return 0;
}
