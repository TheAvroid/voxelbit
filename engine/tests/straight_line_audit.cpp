// ---------------------------------------------------------------------------
// straight_line_audit.cpp -- find straight-line artifacts in the measured world.
//
//   g++ -std=c++20 -O2 -I src tests/straight_line_audit.cpp -o build/probe/straight_line_audit.exe
//   ./build/probe/straight_line_audit.exe [dem.vbdem] [cover.vbcov]
//
// (user 2026-09-27: "at the coords -5500 603 -1681, the terrain is a straight
//  line. investigate and fix. audit the entire world for straight line terrain".)
//
// THREE SWEEPS:
//   1. SEAMS INSIDE THE DATA. A tile edge, a join or a bad posting row shows as
//      a column (or row) boundary whose step is far above its neighbours' all
//      the way along it. Per boundary: mean |dh| over every 4th sample of the
//      crossing axis, against the median of the 16 boundaries around it.
//   2. THE EXTERIOR. Past the window the old clamp made the height a function
//      of the row alone -- straight ridges running out from the edge. Measured
//      as the along-edge roughness at 0, 20, 80 and 300 m out: a ridge that runs
//      straight keeps the border's roughness; a blurred exterior loses it.
//   3. THE COVER. The class along the border ring against 60 m out: the
//      fraction of along-edge class CHANGES, which is zero for a cut to one
//      class and stays near the border's for a mirrored band.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "world/voxelworld.h"

using namespace v2;

int main(int argc, char **argv) {
    const char *demPath = argc > 1 ? argv[1] : "assets/dem/forest.vbdem";
    const char *covPath = argc > 2 ? argv[2] : "assets/dem/forest.vbcov";
    VoxelTerrain t;
    if (!t.loadDem(demPath, 20.0f, 1.0f, 1.0f)) { std::printf("no dem\n"); return 1; }
    const bool cov = t.loadCover(covPath);
    const DemField &d = t.dem();
    const float X0 = -d.spanX() * 0.5f, Z0 = -d.spanZ() * 0.5f;
    const int W = int(d.spanX()), H = int(d.spanZ());   // 1 m steps at 1 m postings
    std::printf("window x %.0f..%.0f  z %.0f..%.0f\n", X0, X0 + W, Z0, Z0 + H);

    auto sweep = [&](bool alongX) {
        const int nB = (alongX ? W : H) - 1, nA = alongX ? H : W;
        std::vector<float> S(size_t(nB), 0.0f);
        for (int b = 0; b < nB; ++b) {
            double acc = 0; int n = 0;
            for (int a = 0; a < nA; a += 4) {
                const float x = alongX ? X0 + b + 0.5f : X0 + a + 0.5f;
                const float z = alongX ? Z0 + a + 0.5f : Z0 + b + 0.5f;
                const float h0 = d.heightM(x, z);
                const float h1 = alongX ? d.heightM(x + 1.0f, z) : d.heightM(x, z + 1.0f);
                acc += std::fabs(h1 - h0); ++n;
            }
            S[size_t(b)] = float(acc / n);
        }
        int flagged = 0;
        for (int b = 8; b < nB - 8; ++b) {
            std::vector<float> nb;
            for (int k = -8; k <= 8; ++k) if (k != 0) nb.push_back(S[size_t(b + k)]);
            std::nth_element(nb.begin(), nb.begin() + nb.size() / 2, nb.end());
            const float med = nb[nb.size() / 2];
            if (S[size_t(b)] > 3.0f * med && S[size_t(b)] - med > 0.15f) {
                if (flagged < 12)
                    std::printf("  SEAM %s = %.1f  mean step %.2f m vs %.2f around it\n",
                                alongX ? "x" : "z", (alongX ? X0 : Z0) + b + 1.0f, S[size_t(b)], med);
                ++flagged;
            }
        }
        std::printf("%s boundaries: %d flagged of %d\n", alongX ? "column" : "row", flagged, nB);
    };
    sweep(true);
    sweep(false);

    // 2. THE EXTERIOR: along-edge roughness at increasing distance out.
    auto rough = [&](int side, float outM) {
        double acc = 0; int n = 0;
        const int len = (side < 2) ? H : W;
        for (int a = 50; a < len - 50; a += 2) {
            float x, z, x1, z1;
            if (side == 0)      { x = X0 - outM; z = Z0 + a; x1 = x; z1 = z + 1; }
            else if (side == 1) { x = X0 + W + outM; z = Z0 + a; x1 = x; z1 = z + 1; }
            else if (side == 2) { z = Z0 - outM; x = X0 + a; x1 = x + 1; z1 = z; }
            else                { z = Z0 + H + outM; x = X0 + a; x1 = x + 1; z1 = z; }
            acc += std::fabs(t.heightM(x1, z1) - t.heightM(x, z)); ++n;
        }
        return acc / n;
    };
    const char *nm[4] = {"west", "east", "north", "south"};
    for (int s = 0; s < 4; ++s)
        std::printf("exterior %-5s along-edge |dh| per m:  0 m %.3f   20 m %.3f   80 m %.3f   300 m %.3f\n",
                    nm[s], rough(s, 0.5f), rough(s, 20), rough(s, 80), rough(s, 300));

    // 3. THE COVER along the border and 60 m out.
    if (cov) {
        for (int s = 0; s < 4; ++s) {
            auto changes = [&](float outM) {
                int ch = 0, n = 0;
                const int len = (s < 2) ? H : W;
                uint8_t prev = 255;
                for (int a = 0; a < len; a += 3) {
                    float x, z;
                    if (s == 0)      { x = X0 - outM; z = Z0 + a; }
                    else if (s == 1) { x = X0 + W + outM; z = Z0 + a; }
                    else if (s == 2) { z = Z0 - outM; x = X0 + a; }
                    else             { z = Z0 + H + outM; x = X0 + a; }
                    const uint8_t c = t.cover().at(x, z);
                    if (prev != 255 && c != prev) ++ch;
                    prev = c; ++n;
                }
                return double(ch) / n;
            };
            std::printf("cover %-5s class changes per sample:  inside %.3f   60 m out %.3f   600 m out %.3f\n",
                        nm[s], changes(-2.0f), changes(60.0f), changes(600.0f));
        }
    }
    // The reported spot.
    std::printf("at (-5500, -1681): heightM %.2f; cross-edge profile:", t.heightM(-5500, -1681));
    for (float x = -5530; x <= -5470; x += 10) std::printf(" %.1f", t.heightM(x, -1681));
    std::printf("\n");
    return 0;
}
