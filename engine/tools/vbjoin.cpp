// vbjoin.cpp -- two measured blocks, side by side, as one world.
//
//   g++ -std=c++20 -O2 tools/vbjoin.cpp -o tools/vbjoin.exe
//   tools/vbjoin.exe WEST_PREFIX EAST_PREFIX BLEND_M OUT_PREFIX [--west NAME:ROLE] [--east NAME:ROLE]
//                    [--keep-west-ramp] [--bend-east] [--snap-water] [--append-east]
//                    [--strait WATER_M BANK_M] [--east-level M]
//
// --strait (2026-09-29, the Arctic at Jaegervatnet: "I want the arctic to be
// seperated from the mainland. I want it to be seperated by water"): no bend.
// A channel WATER_M wide (it wanders, 0.55-1.45x, and its line swings) is cut
// along the seam, its banks brought down to it over BANK_M each side. Its
// level L is the lowest ground or water on WEST's side of the cut -- so every
// bank is above it and no water stands against a wall; on Tahoe that is Lake
// Tahoe, which the strait opens into. EAST takes the constant that puts ITS
// lowest point in the cut at L: Jaegervatnet, which the strait opens into on
// the other side. Water in the cut at L joins it; any other water there keeps
// its level behind a lip of land. The shore plane is recomputed for the grid.
//
// --east-level M (2026-10-01, Kualoa, windward Oahu): EAST's level is its water
// at M metres, whatever is in the cut. The Hawaii block meets the strait with the
// Ko'olau's back -- no water in the cut at all -- and its sea (0 m) lies on the
// far side; without this the lowest MOUNTAIN cell would be put at the level and
// the Pacific would sit 60 m under Lake Tahoe's channel.
//
// --append-east (2026-09-29, the Arctic at Lyngen, joined EAST of Tahoe): the
// world grows the other way. WEST is the existing joined world and must not
// change -- so its sidecar's blocks and ramps are carried (moved by the
// re-centring), its heights and colour indices are kept as they are and ITS
// ramp stays the world's; EAST is the new block, and it is EAST that takes the
// constant, the bend (implies --bend-east) and a "ramp <east name>" line of
// its own colours.
//
//   tools/vbjoin.exe assets/dem/bwca assets/dem/tahoe 1000 assets/dem/forest_bt --west bwca:birch --east tahoe:pine
//   tools/vbjoin.exe assets/dem/oak assets/dem/forest_bt 1000 assets/dem/forest --west oak:oak
//
// THE SIDECAR, OUT.vbjoin (2026-09-27, the third block): a text file naming
// every measured block of the joined grid and its world x range at shrink 1
// (the engine centres the world on the grid), west first:
//
//     VBJOIN1 <grid width m> <grid height m>
//     block <name> <role> <x0> <x1>
//
// ROLE is the wood the block is (pine, birch, oak). If EAST has a sidecar of
// its own (it is already a join), its blocks are carried over, moved by the
// re-centring; otherwise EAST is one block named by --east. The engine reads
// it (VoxelTerrain::loadJoin) for the region seams, so a join that grows the
// world does not leave the seams at stale constants.
//
// (user 2026-09-26: "can you use real birch forest terrain from the world?
//  much like the current pine forest is real terrain?" -> "Second real place
//  beside Tahoe" -> "make sure the real birch forest has alot of water pockets
//  as well".)
//
// WEST is placed to the west of EAST, the two grids joined at one column.
// Both must share the posting and the height (north-south extent).
//
// HEIGHTS. The two places are 2,000 m apart in altitude and nothing about
// that is to be kept -- only each one's own relief. So WEST is raised by one
// constant (EAST's west-edge mean minus WEST's east-edge mean), which keeps
// every lake of it flat, and then, within BLEND_M of the seam only, bent
// smoothly onto EAST's edge row by row (the per-row mismatch is smoothed along
// the seam first, so no row draws a ridge). Water inside that strip would be
// tilted by the bend, so it becomes meadow there.
//
// --keep-west-ramp (2026-09-28, the Sonoran desert): WEST keeps its OWN ramp.
// Its colour indices are left as they are and its ten colours are written to
// the sidecar as "ramp <name> #rrggbb x10"; the engine gives that block's
// terrain a material table of its own with those colours in the ground slots
// (the one shared ramp would have turned desert tans into granite greys).
// Ramp lines already in EAST's sidecar are carried like its blocks.
//
// --bend-east (2026-09-28, the cypress swamp): the bend is EAST's to take, not
// WEST's. A swamp is water to its edges, and water cannot tilt: bending the
// Atchafalaya's flooded cypress basin 222 m onto the Smokies' edge turned 2.9
// million of its water cells to meadow. Bent into the mountains instead it is
// invisible -- they have 222 m of relief in any kilometre -- and WEST is only
// raised by the constant, every lake of it level. EAST's water inside the
// strip becomes meadow, as WEST's would.
//
// --snap-water (the same day): WEST's water heights are put in the MIDDLE of
// a 10 cm voxel. The swamp's flood stage came out at 2202.40 m -- exactly on
// a voxel boundary -- and the engine's water surface is the DEM, bilinear, so
// float noise in the fourth decimal flipped cell after cell between two
// voxel levels: a flat swamp drawn as a field of one-voxel steps. A lake
// that happens to sit mid-voxel never shows it, which is why none had.
//
// COVER. One ten-colour ground ramp for the world: EAST's (it is the larger
// share of bare ground, granite), with WEST's colour indices remapped to the
// nearest entry of it. The shore plane is carried over as-is.
//
// Writes OUT.vbdem and OUT.vbcov, and prints the seam's world x (the engine's
// world is centred on the joined grid) for the birch-region option.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#pragma pack(push, 1)
struct DemHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; };
struct CovHd { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[30]; int32_t pad[28]; };
#pragma pack(pop)

struct Block {
    DemHd dh{};
    CovHd ch{};
    std::vector<float> h;
    std::vector<uint8_t> cov, shore;
};

static bool load(const std::string &p, Block *b) {
    FILE *f = std::fopen((p + ".vbdem").c_str(), "rb");
    if (!f) return false;
    if (std::fread(&b->dh, sizeof b->dh, 1, f) != 1) { std::fclose(f); return false; }
    const size_t n = size_t(b->dh.w) * size_t(b->dh.h);
    b->h.resize(n);
    const size_t got = std::fread(b->h.data(), 4, n, f);
    std::fclose(f);
    if (got != n) return false;
    f = std::fopen((p + ".vbcov").c_str(), "rb");
    if (!f) return false;
    if (std::fread(&b->ch, sizeof b->ch, 1, f) != 1) { std::fclose(f); return false; }
    b->cov.resize(n);
    b->shore.resize(n);
    const size_t g1 = std::fread(b->cov.data(), 1, n, f), g2 = std::fread(b->shore.data(), 1, n, f);
    std::fclose(f);
    return g1 == n && g2 == n && b->ch.w == b->dh.w && b->ch.h == b->dh.h;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: vbjoin WEST_PREFIX EAST_PREFIX BLEND_M OUT_PREFIX [--west NAME:ROLE] [--east NAME:ROLE]\n");
        return 2;
    }
    std::string westTag = "west:unknown", eastTag = "east:unknown";
    bool keepWestRamp = false, bendEast = false, snapWater = false, appendEast = false, bendWestForced = false;
    // --keep-origin (2026-10-01, "fixed origin"), with --append-east:
    // the world does NOT re-centre. WEST's blocks keep their x, EAST lands on
    // WEST's east edge, and the sidecar gets "origin X" -- the world x of the
    // joined grid's centre -- which the engine applies to every world<->grid
    // conversion (DemField::setOrigin). Existing places stay where they are.
    bool keepOrigin = false;
    double straitM = 0.0, bankM = 0.0;
    double eastLevel = std::nan("");
    for (int a = 5; a < argc; ++a) {
        if (std::string(argv[a]) == "--keep-west-ramp") keepWestRamp = true;
        else if (std::string(argv[a]) == "--bend-east") bendEast = true;
        else if (std::string(argv[a]) == "--snap-water") snapWater = true;
        else if (std::string(argv[a]) == "--append-east") appendEast = bendEast = true;
        else if (std::string(argv[a]) == "--keep-origin") keepOrigin = true;
        else if (std::string(argv[a]) == "--bend-west") bendWestForced = true;   // after --append-east: bend WEST's edge instead
        else if (a + 2 < argc && std::string(argv[a]) == "--strait") straitM = std::atof(argv[++a]), bankM = std::atof(argv[++a]);
        else if (a + 1 < argc && std::string(argv[a]) == "--east-level") eastLevel = std::atof(argv[++a]);
        else if (a + 1 < argc && std::string(argv[a]) == "--west") westTag = argv[++a];
        else if (a + 1 < argc && std::string(argv[a]) == "--east") eastTag = argv[++a];
    }
    // --bend-west (2026-09-29, Toolik): the new EAST block's lakes lie on its west
    // edge and a bend would dry them; bend WEST's (dry granite) edge instead.
    if (bendWestForced) bendEast = false;
    Block Wb, Eb;
    if (!load(argv[1], &Wb) || !load(argv[2], &Eb)) { std::fprintf(stderr, "vbjoin: cannot read the inputs\n"); return 1; }
    if (Wb.dh.h != Eb.dh.h || std::fabs(Wb.dh.mx - Eb.dh.mx) > 1e-6) {
        std::fprintf(stderr, "vbjoin: blocks differ in height (%d vs %d rows) or posting\n", Wb.dh.h, Eb.dh.h);
        return 1;
    }
    const int H = Eb.dh.h, WW = Wb.dh.w, WE = Eb.dh.w, W = WW + WE;
    const double post = Eb.dh.mx;
    const bool strait = straitM > 0.0;
    const int blend = strait ? 0 : int(std::atof(argv[3]) / post);
    // the strait's half-width at row j (cells), its centre's swing, and the bank
    const int sw = int(straitM * 0.5 / post), bk = int(bankM / post);
    auto halfW = [&](int j) {
        const double t = double(j) * post;
        return double(sw) * (1.0 + 0.30 * std::sin(t * 6.2831853 / 1300.0 + 2.1) + 0.15 * std::sin(t * 6.2831853 / 450.0));
    };
    auto centre = [&](int j) {
        const double t = double(j) * post;
        return double(sw) * (0.35 * std::sin(t * 6.2831853 / 1700.0 + 1.3) + 0.20 * std::sin(t * 6.2831853 / 610.0 + 0.4));
    };
    const int reach = int(double(sw) * 1.9) + bk + 2;   // columns either side of the seam the cut can touch
    enum : uint8_t { Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5 };

    // -- THE CONSTANT: EAST's west-edge mean minus WEST's east-edge mean,
    // over a 30-column strip each side, land only.
    auto edgeMean = [&](const Block &b, int i0, int i1) {
        double s = 0; long n = 0;
        for (int j = 0; j < H; j += 3)
            for (int i = i0; i < i1; ++i) {
                const size_t k = size_t(j) * size_t(b.dh.w) + size_t(i);
                if ((b.cov[k] >> 4) == Water) continue;
                s += b.h[k]; ++n;
            }
        return n ? s / double(n) : 0.0;
    };
    const double eEdge = edgeMean(Eb, 0, 30), wEdge = edgeMean(Wb, WW - 30, WW);
    const float offset = appendEast ? 0.0f : float(eEdge - wEdge);
    float eastOffset = appendEast ? float(wEdge - eEdge) : 0.0f;   // --append-east: EAST moves, WEST stays
    float L = 0.0f;
    if (strait) {
        // THE STRAIT'S LEVEL: WEST's lowest cell in the cut, in the middle of a voxel
        float wMin = 1e30f, eMin = 1e30f;
        bool eMinWet = false;
        // EAST's level is its MAIN water body's in the cut -- the commonest
        // water height there, in 5 cm bins -- not its lowest cell: Jaegervatnet
        // is 2.3 m and a 2.14 m puddle beside it would leave the lake 16 cm (a
        // voxel step) above the strait it opens into.
        std::vector<long> bins(40000, 0);
        for (int j = 0; j < H; ++j) {
            for (int i = std::max(0, WW - reach); i < WW; ++i) wMin = std::min(wMin, Wb.h[size_t(j) * size_t(WW) + size_t(i)] + offset);
            for (int i = 0; i < std::min(WE, reach); ++i) {
                const size_t k = size_t(j) * size_t(WE) + size_t(i);
                const bool wet = (Eb.cov[k] >> 4) == Water;
                if (wet) {
                    const int b = int(std::floor((Eb.h[k] + 100.0f) * 20.0f));
                    if (b >= 0 && b < 40000) ++bins[size_t(b)];
                }
                if (!wet && Eb.h[k] < eMin) eMin = Eb.h[k];
            }
        }
        if (*std::max_element(bins.begin(), bins.end()) > 0) {
            eMin = (float(std::max_element(bins.begin(), bins.end()) - bins.begin()) + 0.5f) / 20.0f - 100.0f;
            eMinWet = true;
        }
        if (!std::isnan(eastLevel)) eMin = float(eastLevel), eMinWet = true;
        L = std::floor(wMin * 10.0f) * 0.1f + 0.05f;
        eastOffset = L - eMin + (eMinWet ? 0.0f : 0.4f);
        std::printf("strait: %.0f m of water, %.0f m banks; level %.2f m (WEST's lowest in the cut %.2f); EAST's lowest "
                    "(%s, %.2f m) put at the level: EAST raised by %.1f m\n",
                    straitM, bankM, L, wMin, eMinWet ? "water" : "land", eMin, eastOffset);
    }
    if (appendEast)
        std::printf("west edge mean %.1f m, east edge mean %.1f m -> EAST raised by %.1f m\n", wEdge, eEdge, eastOffset);
    else
        std::printf("west edge mean %.1f m, east edge mean %.1f m -> west raised by %.1f m\n", wEdge, eEdge, offset);

    // -- THE PER-ROW MISMATCH at the seam, EXACT: the east block's first
    // column minus the (raised) west block's last. It used to be averaged
    // over 8 columns and then smoothed along the seam (~150 m box, twice) to
    // keep it from drawing ridges -- which it could not have done: both edge
    // profiles are continuous real ground, so their difference is continuous
    // too. The smoothing only left each row's local disagreement behind as a
    // cliff ON the seam (user 2026-09-26, at -493 640 367: "the terrain has a
    // wall here" -- 52 m). Exact, the west side meets the east to the
    // centimetre and the bend over BLEND_M does all the work.
    std::vector<float> mis(static_cast<size_t>(H));
    for (int j = 0; j < H; ++j)
        mis[size_t(j)] = (Eb.h[size_t(j) * size_t(WE)] + eastOffset) - (Wb.h[size_t(j) * size_t(WW) + size_t(WW - 1)] + offset);
    float misMax = 0;
    for (float m : mis) misMax = std::max(misMax, std::fabs(m));
    std::printf("seam mismatch after the constant: up to %.0f m, bent away over %d m of %s\n", misMax, int(blend * post),
                bendEast ? "EAST" : "WEST");

    // -- THE RAMP: EAST's, WEST's indices remapped to its nearest entry.
    uint8_t remap[16];
    for (int c = 0; c < 16; ++c) {
        if (c >= 10 || keepWestRamp || appendEast) { remap[c] = uint8_t(c); continue; }
        int best = 0, bd = 1 << 30;
        for (int e = 0; e < 10; ++e) {
            int d = 0;
            for (int q = 0; q < 3; ++q) {
                const int dv = int(Wb.ch.ramp[c * 3 + q]) - int(Eb.ch.ramp[e * 3 + q]);
                d += dv * dv;
            }
            if (d < bd) { bd = d; best = e; }
        }
        remap[c] = uint8_t(best);
    }

    // -- JOIN.
    const size_t N = size_t(W) * size_t(H);
    std::vector<float> h(N);
    std::vector<uint8_t> cov(N), shore(N);
    long dried = 0;
    float lo = 1e30f, hi = -1e30f;
    for (int j = 0; j < H; ++j) {
        for (int i = 0; i < WW; ++i) {
            const size_t s = size_t(j) * size_t(WW) + size_t(i), d = size_t(j) * size_t(W) + size_t(i);
            const int fromSeam = WW - 1 - i;
            float t = (!bendEast && fromSeam < blend) ? 1.0f - float(fromSeam) / float(blend) : 0.0f;
            t = t * t * (3.0f - 2.0f * t);
            h[d] = Wb.h[s] + offset + mis[size_t(j)] * t;
            uint8_t c = Wb.cov[s];
            uint8_t cls = uint8_t(c >> 4), idx = remap[c & 0x0F];
            uint8_t sh = Wb.shore[s];
            if (cls == Water && t > 0.0f) { cls = Meadow; sh = 0; ++dried; }
            if (cls == Water && snapWater) h[d] = std::floor(h[d] * 10.0f) * 0.1f + 0.05f;
            cov[d] = uint8_t((cls << 4) | idx);
            shore[d] = sh;
        }
        for (int i = 0; i < WE; ++i) {
            const size_t s = size_t(j) * size_t(WE) + size_t(i), d = size_t(j) * size_t(W) + size_t(WW + i);
            h[d] = Eb.h[s] + eastOffset;
            cov[d] = Eb.cov[s];
            shore[d] = Eb.shore[s];
            if (bendEast && !strait && i < blend) {   // the bend, EAST's side: -mis at the seam, 0 at BLEND_M
                float t = 1.0f - float(i) / float(blend);
                t = t * t * (3.0f - 2.0f * t);
                h[d] -= mis[size_t(j)] * t;
                if ((cov[d] >> 4) == Water) { cov[d] = uint8_t((Meadow << 4) | (cov[d] & 0x0F)); shore[d] = 0; ++dried; }
            }
        }
    }
    // -- THE STRAIT -----------------------------------------------------------
    if (strait) {
        long cut = 0, joined = 0, lipped = 0;
        // -- PERCHED WATER: A LAKE ABOVE THE STRAIT (2026-09-29) --------------
        //
        // (user: "the terrain is glitched" -- a 73 m sheer wall and a flat
        //  grass plateau.) Tahoe's east edge carries lakes at 1971 m, 73 m over
        //  the strait. The first cut went straight through one: part became
        //  strait water, the band beside it was held up as a flat lip at the
        //  lake's level, and between them stood a vertical wall. (Swinging the
        //  strait away from such a lake was tried and is worse: it uncovers the
        //  seam, where the two places' raw heights meet 100 m apart.)
        //
        // So the strait keeps its line, and the part of a PERCHED lake (more
        // than 2 m off the strait's level) inside the bank is DRAINED -- shaped
        // like any other bank, from the strait up to the lake -- and what is
        // left of the lake keeps a shore: every bank cell is held at least as
        // high as a cone falling at 0.6 (31 degrees) from the lake's surface
        // +0.5 m, so the rim stands half a metre over the water and the bank
        // falls away from it at a natural pitch.
        constexpr float kPerchM = 2.0f, kSlope = 0.6f;
        // -- A BANK AS WIDE AS ITS DROP NEEDS -----------------------------------
        // A fixed 250 m bank took Tahoe's 2,300 m shoulders down to the strait's
        // 1,898 at up to 67 degrees: a smooth featureless face. Each side of
        // each row now gets (the drop within 250 m of the water) / 0.5, 250 to
        // 1400 m, smoothed along the seam -- about 37 degrees at its steepest.
        constexpr int kBkMax = 1400;
        const int reachB = int(double(sw) * 1.9) + kBkMax + 2;
        std::vector<double> bkW(static_cast<size_t>(H), static_cast<double>(bk));
        std::vector<double> bkE(static_cast<size_t>(H), static_cast<double>(bk));
        for (int j = 0; j < H; ++j) {
            const double c = double(WW) + centre(j), hw = halfW(j);
            float dW = 0.0f, dE = 0.0f;
            for (int q = 0; q < bk; ++q) {
                const int iw = int(c - hw) - 1 - q, ie = int(c + hw) + 1 + q;
                if (iw >= 0) dW = std::max(dW, h[size_t(j) * size_t(W) + size_t(iw)] - L);
                if (ie < W) dE = std::max(dE, h[size_t(j) * size_t(W) + size_t(ie)] - L);
            }
            bkW[size_t(j)] = std::clamp(double(dW) / 0.5, double(bk), double(kBkMax));
            bkE[size_t(j)] = std::clamp(double(dE) / 0.5, double(bk), double(kBkMax));
        }
        for (std::vector<double> *v : {&bkW, &bkE}) {
            std::vector<double> m(*v);
            std::vector<double> o(static_cast<size_t>(H), 0.0);
            for (int j = 0; j < H; ++j)
                for (int k = std::max(0, j - 40); k < std::min(H, j + 41); ++k) m[size_t(j)] = std::max(m[size_t(j)], (*v)[size_t(k)]);
            for (int j = 0; j < H; ++j) {
                double sw2 = 0, sv = 0;
                for (int k = std::max(0, j - 180); k < std::min(H, j + 181); ++k) {
                    const double g = std::exp(-0.5 * double((k - j) * (k - j)) / 3600.0);
                    sw2 += g, sv += g * m[size_t(k)];
                }
                o[size_t(j)] = sv / sw2;
            }
            v->swap(o);
        }
        const int a0 = std::max(0, WW - reachB - 2), a1 = std::min(W, WW + reachB + 2), AW = a1 - a0;
        std::vector<float> support(size_t(AW) * size_t(H), -1e30f);
        for (int j = 0; j < H; ++j) {
            const double c = double(WW) + centre(j), hw = halfW(j);
            for (int i = a0; i < a1; ++i) {
                const size_t d = size_t(j) * size_t(W) + size_t(i);
                const double e = std::fabs(double(i) + 0.5 - c) - hw;
                const double bkS = (double(i) + 0.5 < c) ? bkW[size_t(j)] : bkE[size_t(j)];
                if (e > bkS && (cov[d] >> 4) == Water && std::fabs(h[d] - L) > kPerchM)
                    support[size_t(j) * size_t(AW) + size_t(i - a0)] = h[d] + 0.5f;   // the lake that stays
            }
        }
        for (int pass = 0; pass < 2; ++pass)
            for (int jj = 0; jj < H; ++jj)
                for (int ii = 0; ii < AW; ++ii) {
                    const int j = pass ? H - 1 - jj : jj, i = pass ? AW - 1 - ii : ii, sg = pass ? 1 : -1;
                    float &v = support[size_t(j) * size_t(AW) + size_t(i)];
                    const int ia = i + sg, ja = j + sg;
                    if (ia >= 0 && ia < AW) v = std::max(v, support[size_t(j) * size_t(AW) + size_t(ia)] - kSlope);
                    if (ja >= 0 && ja < H) {
                        v = std::max(v, support[size_t(ja) * size_t(AW) + size_t(i)] - kSlope);
                        if (i > 0) v = std::max(v, support[size_t(ja) * size_t(AW) + size_t(i - 1)] - kSlope * 1.4142f);
                        if (i < AW - 1) v = std::max(v, support[size_t(ja) * size_t(AW) + size_t(i + 1)] - kSlope * 1.4142f);
                    }
                }
        long held = 0, drained = 0;
        for (int j = 0; j < H; ++j) {
            const double c = double(WW) + centre(j), hw = halfW(j);
            for (int i = std::max(0, WW - reachB); i < std::min(W, WW + reachB); ++i) {
                const size_t d = size_t(j) * size_t(W) + size_t(i);
                const double e = std::fabs(double(i) + 0.5 - c) - hw;   // cells outside the water's edge
                const double bkS = (double(i) + 0.5 < c) ? bkW[size_t(j)] : bkE[size_t(j)];
                uint8_t cls = uint8_t(cov[d] >> 4);
                const uint8_t idx = uint8_t(cov[d] & 0x0F);
                if (e <= 0.0) {
                    h[d] = L;
                    cov[d] = uint8_t((Water << 4) | idx);
                    ++cut;
                    continue;
                }
                if (e > bkS) continue;
                if (cls == Water) {
                    const float off = std::fabs(h[d] - L);
                    if (off < 0.3f) { h[d] = L; ++joined; continue; }   // its own level: it joins the strait
                    if (off <= kPerchM) {   // a hand's height off: a lip holds it
                        cov[d] = uint8_t((Meadow << 4) | idx); h[d] += 0.5f; ++lipped;
                        continue;
                    }
                    cov[d] = uint8_t((Meadow << 4) | idx);   // perched: drained, and shaped as bank below
                    cls = Meadow;
                    ++drained;
                }
                double t = e / bkS;
                t = t * t * (3.0 - 2.0 * t);
                const float floorH = L + 0.4f;
                const float orig = h[d];
                float nh = std::max(floorH, float(double(floorH) + double(orig - floorH) * t));
                const float sp = support[size_t(j) * size_t(AW) + size_t(i - a0)];
                if (sp > nh) { nh = std::min(orig + 0.6f, sp); ++held; }
                h[d] = nh;
            }
        }
        std::printf("strait: %ld cells of perched water in the banks drained; %ld bank cells held up by a lake's cone\n",
                    drained, held);
        // EVERY WATER CELL JOINED TO THE STRAIT AT ITS LEVEL IS AT IT EXACTLY:
        // the lake beyond the cut too, so the one body has one surface.
        long flooded = 0;
        {
            std::vector<uint8_t> seen(N, 0);
            std::vector<size_t> st;
            for (int j = 0; j < H; ++j)
                for (int i = std::max(0, WW - reach); i < std::min(W, WW + reach); ++i) {
                    const size_t d = size_t(j) * size_t(W) + size_t(i);
                    if ((cov[d] >> 4) == Water && h[d] == L) { seen[d] = 1; st.push_back(d); }
                }
            while (!st.empty()) {
                const size_t d = st.back();
                st.pop_back();
                const int j = int(d / size_t(W)), i = int(d % size_t(W));
                const int nb[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto &o : nb) {
                    const int ii = i + o[0], jj = j + o[1];
                    if (ii < 0 || jj < 0 || ii >= W || jj >= H) continue;
                    const size_t q = size_t(jj) * size_t(W) + size_t(ii);
                    if (seen[q] || (cov[q] >> 4) != Water || std::fabs(h[q] - L) > 0.35f) continue;
                    seen[q] = 1;
                    if (h[q] != L) { h[q] = L; ++flooded; }
                    st.push_back(q);
                }
            }
            // ...and EAST's other water in the middle of a voxel, as WEST's is
            if (snapWater)
                for (int j = 0; j < H; ++j)
                    for (int i = WW; i < W; ++i) {
                        const size_t d = size_t(j) * size_t(W) + size_t(i);
                        if (!seen[d] && (cov[d] >> 4) == Water) h[d] = std::floor(h[d] * 10.0f) * 0.1f + 0.05f;
                    }
        }
        std::printf("strait: %ld cells of water cut, %ld of the level's own water joined, %ld cells of other water "
                    "held up behind a lip; %ld cells of the water it opens into levelled onto it\n", cut, joined, lipped,
                    flooded);
        // THE SHORE PLANE, again: rocky2vb's chamfer (10/14), metres, capped at 255.
        std::vector<uint16_t> dist(N);
        for (size_t k = 0; k < N; ++k) dist[k] = ((cov[k] >> 4) == Water) ? 65535 : 0;
        for (int pass = 0; pass < 2; ++pass)
            for (int jj = 0; jj < H; ++jj)
                for (int ii = 0; ii < W; ++ii) {
                    const int j = pass ? H - 1 - jj : jj, i = pass ? W - 1 - ii : ii, sg = pass ? 1 : -1;
                    const size_t k = size_t(j) * size_t(W) + size_t(i);
                    if (!dist[k]) continue;
                    int best = dist[k];
                    const int ia = i + sg, ja = j + sg;
                    if (ia >= 0 && ia < W) best = std::min(best, int(dist[size_t(j) * size_t(W) + size_t(ia)]) + 10);
                    if (ja >= 0 && ja < H) {
                        best = std::min(best, int(dist[size_t(ja) * size_t(W) + size_t(i)]) + 10);
                        if (i > 0) best = std::min(best, int(dist[size_t(ja) * size_t(W) + size_t(i - 1)]) + 14);
                        if (i < W - 1) best = std::min(best, int(dist[size_t(ja) * size_t(W) + size_t(i + 1)]) + 14);
                    }
                    dist[k] = uint16_t(std::min(best, 65535));
                }
        for (size_t k = 0; k < N; ++k)
            shore[k] = uint8_t(std::min(255, int((dist[k] >= 65535 ? 2550 : dist[k]) * post / 10.0)));
    }
    for (float v : h) { lo = std::min(lo, v); hi = std::max(hi, v); }
    std::printf("joined %d x %d at %.2f m: %.0f .. %.0f m; %ld water cells in the blend strip made meadow\n", W, H, post,
                lo, hi, dried);

    DemHd dh = Eb.dh;
    dh.w = W; dh.minM = lo; dh.maxM = hi;
    dh.olon = Wb.dh.olon;   // nominal only -- the grid is two places
    CovHd ch = appendEast ? Wb.ch : Eb.ch;   // --append-east: the world's ramp is WEST's
    ch.w = W; ch.olon = Wb.ch.olon;
    const std::string out = argv[4];
    FILE *f = std::fopen((out + ".vbdem").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&dh, sizeof dh, 1, f);
    std::fwrite(h.data(), 4, N, f);
    std::fclose(f);
    f = std::fopen((out + ".vbcov").c_str(), "wb");
    if (!f) return 1;
    std::fwrite(&ch, sizeof ch, 1, f);
    std::fwrite(cov.data(), 1, N, f);
    std::fwrite(shore.data(), 1, N, f);
    std::fclose(f);
    // World x is centred on the joined grid: the seam sits at -W/2 + WW.
    if (!keepOrigin)   // under --keep-origin the block list below gives the real x
        std::printf("seam at world x %.1f (west block is x < this); east block's old x maps to old + %.1f\n",
                (double(WW) - double(W) * 0.5) * post, double(WW) * 0.5 * post);
    std::printf("wrote %s.vbdem / .vbcov\n", out.c_str());

    // -- THE SIDECAR -----------------------------------------------------------
    // World x at shrink 1: the joined grid spans [-W/2, W/2] * post. The west
    // block is [-W/2, -W/2 + WW]; the east block (or blocks) sat centred on its
    // own grid, so everything in it moves by +WW/2 * post.
    struct Entry { std::string name, role; double x0, x1; };
    std::vector<Entry> blocks;
    auto split = [](const std::string &tag, std::string *name, std::string *role) {
        const size_t c = tag.find(':');
        *name = tag.substr(0, c);
        *role = c == std::string::npos ? "unknown" : tag.substr(c + 1);
    };
    std::vector<std::string> ramps;   // "ramp <name> ..." lines, carried and new
    double westOrigin = 0.0;
    if (appendEast) {
        // WEST's own blocks, moved by the re-centring: its grid was centred on
        // itself, and now sits at [-W/2, -W/2 + WW].
        FILE *wf = std::fopen((std::string(argv[1]) + ".vbjoin").c_str(), "r");
        if (!wf) { std::fprintf(stderr, "vbjoin: --append-east needs WEST's sidecar (%s.vbjoin)\n", argv[1]); return 1; }
        char line[512];
        // WEST's own origin, if it already had one (0: it was centred)
        while (std::fgets(line, sizeof line, wf)) {
            double o = 0.0;
            if (std::sscanf(line, "origin %lf", &o) == 1) westOrigin = o;
        }
        std::rewind(wf);
        const double wMoved = keepOrigin ? 0.0 : -double(WE) * 0.5 * post;
        while (std::fgets(line, sizeof line, wf)) {
            char nm[128], rl[64];
            double a = 0, b = 0;
            if (std::sscanf(line, "block %127s %63s %lf %lf", nm, rl, &a, &b) == 4) {
                blocks.push_back({nm, rl, a + wMoved, b + wMoved});
            } else if (std::strncmp(line, "ramp ", 5) == 0) {
                std::string r = line;
                while (!r.empty() && (r.back() == '\n' || r.back() == '\r')) r.pop_back();
                ramps.push_back(r);
            }
        }
        std::fclose(wf);
        // ...and EAST's colours as a ramp line of their own, its indices kept.
        std::string nm, rl;
        split(eastTag, &nm, &rl);
        char buf[256];
        int o = std::snprintf(buf, sizeof buf, "ramp %s", nm.c_str());
        for (int c = 0; c < 10; ++c)
            o += std::snprintf(buf + o, sizeof buf - size_t(o), " #%02x%02x%02x", Eb.ch.ramp[c * 3], Eb.ch.ramp[c * 3 + 1],
                               Eb.ch.ramp[c * 3 + 2]);
        ramps.push_back(buf);
    } else {
        Entry e;
        split(westTag, &e.name, &e.role);
        e.x0 = -double(W) * 0.5 * post;
        e.x1 = e.x0 + double(WW) * post;
        blocks.push_back(e);
    }
    const double moved = double(WW) * 0.5 * post;
    bool carried = false;
    if (keepWestRamp) {
        std::string nm, rl;
        split(westTag, &nm, &rl);
        char buf[256];
        int o = std::snprintf(buf, sizeof buf, "ramp %s", nm.c_str());
        for (int c = 0; c < 10; ++c)
            o += std::snprintf(buf + o, sizeof buf - size_t(o), " #%02x%02x%02x", Wb.ch.ramp[c * 3],
                               Wb.ch.ramp[c * 3 + 1], Wb.ch.ramp[c * 3 + 2]);
        ramps.push_back(buf);
    }
    if (FILE *sf = std::fopen((std::string(argv[2]) + ".vbjoin").c_str(), "r")) {
        char line[512];
        while (std::fgets(line, sizeof line, sf)) {
            char nm[128], rl[64];
            double a = 0, b = 0;
            if (std::sscanf(line, "block %127s %63s %lf %lf", nm, rl, &a, &b) == 4) {
                blocks.push_back({nm, rl, a + moved, b + moved});
                carried = true;
            } else if (std::strncmp(line, "ramp ", 5) == 0) {
                std::string r = line;
                while (!r.empty() && (r.back() == '\n' || r.back() == '\r')) r.pop_back();
                ramps.push_back(r);
            }
        }
        std::fclose(sf);
    }
    // THE ORIGIN: the old world's west edge stays put, so the grid's centre
    // moves east by half of what was added: WEST's old origin + WE/2.
    const double newOrigin = (appendEast && keepOrigin) ? westOrigin + double(WE) * 0.5 * post : 0.0;
    if (!carried) {
        Entry e;
        split(eastTag, &e.name, &e.role);
        e.x0 = newOrigin - double(W) * 0.5 * post + double(WW) * post;
        e.x1 = newOrigin + double(W) * 0.5 * post;
        blocks.push_back(e);
    }
    if (FILE *sf = std::fopen((out + ".vbjoin").c_str(), "w")) {
        std::fprintf(sf, "VBJOIN1 %.1f %.1f\n", double(W) * post, double(H) * post);
        if (newOrigin != 0.0) std::fprintf(sf, "origin %.1f\n", newOrigin);
        for (const Entry &e : blocks) std::fprintf(sf, "block %s %s %.1f %.1f\n", e.name.c_str(), e.role.c_str(), e.x0, e.x1);
        for (const std::string &r : ramps) std::fprintf(sf, "%s\n", r.c_str());
        std::fclose(sf);
    }
    std::printf("wrote %s.vbjoin:", out.c_str());
    for (const Entry &e : blocks) std::printf("  %s (%s) x %.0f..%.0f", e.name.c_str(), e.role.c_str(), e.x0, e.x1);
    std::printf("\n");
    return 0;
}
