// ---------------------------------------------------------------------------
// rockmerge.cpp -- THE CANYON'S OUTCROPS ON TAHOE'S LATTICE (user 2026-10-31: "can you merge the canyons map to the
// pine forest map"): tools/tahoe_paste_canyon.py lays the 20 km canyon into the 80 km block; this does its .vboutcrops.
//
// Tahoe's are 128 m tiles of 0.5 m cells, the canyon's 64 m tiles of 0.25 m (its rock_cell). Every Tahoe tile clear of
// the canyon's square is copied byte for byte (its packed blob); a tile over it is unpacked, and each cell the canyon
// WINS -- the same weight and dither the paste gave the cover, a metre at a time -- takes the canyon's 2 x 2 finer cells
// under it (the tallest, so no rock is thinned away), shifted into Tahoe's world. Heights are cm over the ground, so
// the canyon's lowering does not touch them.
//
//   rockmerge TAHOE.vboutcrops CANYON.vboutcrops OUT.vboutcrops C0 R0 WG FEATHER W [SEAMS] [WARP 0/1] [ROUND] [MASK]
//   (C0, R0: the canyon's NW metre in the block; WG its size; W the block's)
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockmerge.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using namespace v2;

struct Rocks {
    FILE *f = nullptr;
    float x0 = 0, z0 = 0, cell = 0;
    int tc = 0, tx = 0, ty = 0;
    std::vector<int64_t> off;
    std::vector<uint32_t> len;
    bool open(const char *p) {
        f = std::fopen(p, "rb");
        if (!f) return false;
        char mg[8];
        float hd[3];
        int32_t ti[3];
        if (std::fread(mg, 8, 1, f) != 1 || std::memcmp(mg, "VBROCKS2", 8) != 0 || std::fread(hd, 4, 3, f) != 3 ||
            std::fread(ti, 4, 3, f) != 3)
            return false;
        x0 = hd[0], z0 = hd[1], cell = hd[2], tc = ti[0], tx = ti[1], ty = ti[2];
        off.resize(size_t(tx) * ty), len.resize(off.size());
        return std::fread(off.data(), 8, off.size(), f) == off.size() && std::fread(len.data(), 4, len.size(), f) == len.size();
    }
    bool blob(int a, int b, std::vector<uint8_t> *out) {
        const size_t k = size_t(b) * tx + a;
        if (off[k] == 0) return false;
        out->resize(len[k]);
        return _fseeki64(f, off[k], SEEK_SET) == 0 && std::fread(out->data(), 1, out->size(), f) == out->size();
    }
    // a tile unpacked: cm (n x 2 bytes) then e (n bytes); empty if none
    bool raw(int a, int b, std::vector<uint8_t> *out) {
        std::vector<uint8_t> bl;
        if (a < 0 || b < 0 || a >= tx || b >= ty || !blob(a, b, &bl)) return false;
        out->resize(size_t(tc) * tc * 3);
        return tpUnpack(bl.data(), bl.size(), out->data(), out->size());
    }
};

static int WG = 20000, FEATHER = 1500, SEAMS = 1 | 2 | 8;   // (the seam sides: 1 west, 2 north, 4 east, 8 south)
// THE SEAM'S WAVE (tahoe_paste_canyon.py --warp): the distance moved by a smooth wave of the world position, shifted in by
// its whole reach -- the same numbers as there, place.h's canyonWeight and TraceGround's canyonHere
static int WARP = 0;   // 1 the seam's wave, 2 and its lobes (place.h canyonLobe)
static double BX0 = 0.0, BZ0 = 0.0;   // the canyon square's NW corner, world m
static double warpAt(double wx, double wz) {
    return 900.0 * std::sin(wx / 2300.0 + 1.3) * std::cos(wz / 1900.0 + 0.7) + 420.0 * std::sin((wx + wz) / 830.0 + 2.1);
}

static double ROUND = 0.0;   // the corners between two seams rounded to this radius, m (tahoe_paste_canyon.py --round)
// ...OR THE CANYON'S OWN SHAPE (2026-11-02, tools/canyon_mask.py): a VBCANYM1 file's weights on a lattice over the square,
// bilinear -- tahoe_paste_canyon.py --mask, place.h canyonWeight and TraceGround's canyonHere the same
static std::vector<float> MASK;
static int MASK_N = 0;
static double MASK_CELL = 50.0;
static bool loadMask(const char *path) {
    FILE *f = std::fopen(path, "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    float hd[4] = {};
    bool ok = std::fread(magic, 8, 1, f) == 1 && !std::memcmp(magic, "VBCANYM1", 8) && std::fread(&n, 4, 1, f) == 1 &&
              std::fread(hd, 4, 4, f) == 4 && n > 1;
    if (ok) {
        MASK.resize(size_t(n) * n);
        ok = std::fread(MASK.data(), 4, MASK.size(), f) == MASK.size();
        MASK_N = n, MASK_CELL = hd[0];
    }
    std::fclose(f);
    return ok;
}
static double maskWeight(double i, double j) {
    const double u = std::clamp(i / MASK_CELL, 0.0, MASK_N - 1.000001), v = std::clamp(j / MASK_CELL, 0.0, MASK_N - 1.000001);
    const int i0 = int(u), j0 = int(v);
    const double fu = u - i0, fv = v - j0;
    const float *r0 = &MASK[size_t(j0) * MASK_N], *r1 = r0 + MASK_N;
    return (r0[i0] * (1 - fu) + r0[i0 + 1] * fu) * (1 - fv) + (r1[i0] * (1 - fu) + r1[i0 + 1] * fu) * fv;
}
static double weight(int64_t i, int64_t j) {
    if (!MASK.empty()) return maskWeight(double(i), double(j));
    // (from the nearest SEAM side -- a side on the map's edge is none; tahoe_paste_canyon.py's seam_dist)
    double a = 1e9, b = 1e9;
    if (SEAMS & 1) a = std::min(a, double(i));
    if (SEAMS & 4) a = std::min(a, double(int64_t(WG - 1) - i));
    if (SEAMS & 2) b = std::min(b, double(j));
    if (SEAMS & 8) b = std::min(b, double(int64_t(WG - 1) - j));
    double d = a < ROUND && b < ROUND ? ROUND - std::hypot(ROUND - a, ROUND - b) : std::min(a, b);
    if (WARP) d = d - 1320.0 + warpAt(BX0 + double(i), BZ0 + double(j));
    if (WARP >= 2) {
        const double x = BX0 + double(i), z = BZ0 + double(j);
        d -= 3000.0 * (0.5 + 0.28 * std::sin(x / 4100.0 + 0.4) * std::cos(z / 3700.0 + 1.9) + 0.22 * std::sin((x - 0.6 * z) / 2900.0 + 0.8));
    }
    const double t = std::clamp(d / FEATHER, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}
static double dither(int64_t i, int64_t j) {   // tahoe_paste_canyon.py's, bit for bit (uint64 wraps)
    uint64_t h = (uint64_t(i) * 73856093ull) ^ (uint64_t(j) * 19349663ull);
    h = (h ^ (h >> 13)) * 0x5bd1e995ull;
    return double((h >> 8) & 0xffffull) / 65536.0;
}
static bool wins(int64_t i, int64_t j) {
    if (i < 0 || j < 0 || i >= WG || j >= WG) return false;
    return dither(i, j) < weight(i, j);
}

int main(int argc, char **argv) {
    if (argc < 9) {
        std::fprintf(stderr, "rockmerge TAHOE CANYON OUT C0 R0 WG FEATHER W\n");
        return 1;
    }
    Rocks T, C;
    if (!T.open(argv[1]) || !C.open(argv[2])) {
        std::fprintf(stderr, "rockmerge: cannot read the two VBROCKS2 files\n");
        return 1;
    }
    const int C0 = std::atoi(argv[4]), R0 = std::atoi(argv[5]);
    WG = std::atoi(argv[6]), FEATHER = std::atoi(argv[7]);
    const int W = std::atoi(argv[8]);
    if (argc > 9) SEAMS = std::atoi(argv[9]);   // (the bottom right corner: 1 | 2 -- west and north only)
    if (argc > 10) WARP = std::atoi(argv[10]);   // (the seam's wave -- tahoe_paste_canyon.py --warp)
    if (argc > 11) ROUND = std::atof(argv[11]);       // (the corners' radius -- tahoe_paste_canyon.py --round)
    if (argc > 12 && !loadMask(argv[12])) {           // (the canyon's own shape -- tahoe_paste_canyon.py --mask)
        std::fprintf(stderr, "rockmerge: cannot read the mask %s\n", argv[12]);
        return 1;
    }
    BX0 = C0 - W / 2.0, BZ0 = R0 - W / 2.0;
    const double bx0 = C0 - W / 2.0, bz0 = R0 - W / 2.0;               // the canyon's square, Tahoe world
    const double CX = C0 + WG / 2.0 - W / 2.0, CZ = R0 + WG / 2.0 - W / 2.0;   // the canyon's world 0 in Tahoe's
    const int n = T.tc * T.tc;
    const double tileM = T.tc * double(T.cell);
    const int ratio = std::max(1, int(std::lround(T.cell / C.cell)));
    std::printf("rockmerge: Tahoe %dx%d tiles of %.2f m, the canyon %dx%d of %.2f m (%d to a cell); square at world "
                "(%.0f, %.0f) %d m\n", T.tx, T.ty, double(T.cell), C.tx, C.ty, double(C.cell), ratio, bx0, bz0, WG);

    FILE *o = std::fopen(argv[3], "wb");
    if (!o) return 1;
    const size_t nt = size_t(T.tx) * T.ty;
    std::vector<int64_t> off(nt, 0);
    std::vector<uint32_t> len(nt, 0);
    std::fwrite("VBROCKS2", 8, 1, o);
    const float hd[3] = {T.x0, T.z0, T.cell};
    const int32_t ti[3] = {T.tc, T.tx, T.ty};
    std::fwrite(hd, 4, 3, o), std::fwrite(ti, 4, 3, o);
    std::fwrite(off.data(), 8, nt, o), std::fwrite(len.data(), 4, nt, o);
    int64_t at = 8 + 12 + 12 + int64_t(nt) * 12;

    std::unordered_map<int64_t, std::vector<uint8_t>> cache;   // the canyon's tiles, unpacked ("" = none)
    int cacheRow = -1;
    size_t copied = 0, rebuilt = 0, gained = 0, lost = 0;
    std::vector<uint8_t> bl, tr, packed;
    for (int b = 0; b < T.ty; ++b) {
        const double tz0 = T.z0 + b * tileM;
        for (int a = 0; a < T.tx; ++a) {
            const size_t k = size_t(b) * T.tx + a;
            const double tx0 = T.x0 + a * tileM;
            const bool over = tx0 < bx0 + WG && tx0 + tileM > bx0 && tz0 < bz0 + WG && tz0 + tileM > bz0;
            if (!over) {   // byte for byte
                if (T.off[k] == 0 || !T.blob(a, b, &bl)) continue;
                off[k] = at, len[k] = uint32_t(bl.size());
                std::fwrite(bl.data(), 1, bl.size(), o);
                at += int64_t(bl.size());
                ++copied;
                continue;
            }
            const bool had = T.raw(a, b, &tr);
            if (!had) tr.assign(size_t(n) * 3, 0);
            uint16_t *cm = reinterpret_cast<uint16_t *>(tr.data());
            uint8_t *e = tr.data() + size_t(n) * 2;
            for (int cj = 0; cj < T.tc; ++cj)
                for (int ci = 0; ci < T.tc; ++ci) {
                    const double wx = tx0 + (ci + 0.5) * T.cell, wz = tz0 + (cj + 0.5) * T.cell;
                    if (!wins(int64_t(std::floor(wx - bx0)), int64_t(std::floor(wz - bz0)))) continue;
                    // the canyon's finer cells under this one (its world = Tahoe's less its middle)
                    const double cx = wx - CX - 0.5 * T.cell, cz = wz - CZ - 0.5 * T.cell;
                    const int64_t gi0 = int64_t(std::floor((cx - C.x0) / C.cell + 1e-6));
                    const int64_t gj0 = int64_t(std::floor((cz - C.z0) / C.cell + 1e-6));
                    uint16_t best = 0;
                    uint8_t bestE = 0;
                    for (int dj = 0; dj < ratio; ++dj)
                        for (int di = 0; di < ratio; ++di) {
                            const int64_t gi = gi0 + di, gj = gj0 + dj;
                            if (gi < 0 || gj < 0 || gi >= int64_t(C.tx) * C.tc || gj >= int64_t(C.ty) * C.tc) continue;
                            const int ca = int(gi / C.tc), cb = int(gj / C.tc);
                            const int64_t key = int64_t(cb) * C.tx + ca;
                            auto it = cache.find(key);
                            if (it == cache.end()) {
                                std::vector<uint8_t> r;
                                if (!C.raw(ca, cb, &r)) r.clear();
                                it = cache.emplace(key, std::move(r)).first;
                            }
                            if (it->second.empty()) continue;
                            const size_t ix = size_t(gj % C.tc) * C.tc + size_t(gi % C.tc);
                            const uint16_t v = reinterpret_cast<const uint16_t *>(it->second.data())[ix];
                            if (v > best) best = v, bestE = it->second[size_t(C.tc) * C.tc * 2 + ix];
                        }
                    if (cm[size_t(cj) * T.tc + ci] && !best) ++lost;
                    if (best && !cm[size_t(cj) * T.tc + ci]) ++gained;
                    cm[size_t(cj) * T.tc + ci] = best;
                    e[size_t(cj) * T.tc + ci] = bestE;
                }
            bool any = false;
            for (int i = 0; i < n && !any; ++i) any = cm[i] != 0;
            if (!any) continue;
            if (!tpPack(tr.data(), tr.size(), &packed)) {
                std::fprintf(stderr, "rockmerge: pack failed at tile %d %d\n", a, b);
                return 1;
            }
            off[k] = at, len[k] = uint32_t(packed.size());
            std::fwrite(packed.data(), 1, packed.size(), o);
            at += int64_t(packed.size());
            ++rebuilt;
        }
        // the canyon's tiles above this band are done with
        const int needRow = int(std::floor((tz0 - CZ - C.z0) / (C.tc * double(C.cell)))) - 1;
        if (needRow > cacheRow) {
            for (auto it = cache.begin(); it != cache.end();)
                it = (it->first / C.tx < needRow) ? cache.erase(it) : std::next(it);
            cacheRow = needRow;
        }
        if (b % 64 == 0) std::printf("  row %d of %d (%zu copied, %zu rebuilt)\n", b, T.ty, copied, rebuilt), std::fflush(stdout);
    }
    _fseeki64(o, 32, SEEK_SET);
    std::fwrite(off.data(), 8, nt, o), std::fwrite(len.data(), 4, nt, o);
    std::fclose(o);
    std::printf("rockmerge: %zu tiles copied, %zu rebuilt over the canyon; %zu rock cells came with it, %zu of Tahoe's went\n",
                copied, rebuilt, gained, lost);
    return 0;
}
