// ---------------------------------------------------------------------------
// rockspike.cpp -- THE SPIKES OUT OF THE OUTCROPS (user 2026-10-31: "remove these spike artifacts in the terrain" -- grey
// cones 3-6 m tall standing in the meadows, their sides the terrain's stepped 10 cm columns).
//
// The outcrops are the lidar's rock tops over the ground at 0.5 m (tools/rock2tiles); the terrain raises a column under
// each and rounds a shoulder off by the distance to the rock's edge -- so a lone TALL cell or two (a snag, a stump the
// survey read as stone) stands as a cone. A cell is a spike when it is over kMinCm tall and, in its 7 x 7 window (3.5 m),
// no more than kMaxMass cells reach half its height: no rock mass under it, a trunk. It takes its window's median (the
// rock round it, or nothing); its edge distance is cleared with it when it goes to nothing.
//
//   rockspike IN.vboutcrops OUT.vboutcrops [--dry]
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockspike.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "rockspike IN OUT [--dry]\n");
        return 1;
    }
    const bool dry = argc > 3 && std::strcmp(argv[3], "--dry") == 0;
    constexpr int kMinCm = 200, kMaxMass = 9, kR = 3;
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (std::fread(mg, 8, 1, f) != 1 || std::memcmp(mg, "VBROCKS2", 8) != 0 || std::fread(hd, 4, 3, f) != 3 ||
        std::fread(ti, 4, 3, f) != 3) {
        std::fprintf(stderr, "rockspike: not a VBROCKS2\n");
        return 1;
    }
    const int tc = ti[0], tx = ti[1], ty = ti[2];
    const size_t nt = size_t(tx) * ty;
    std::vector<int64_t> off(nt);
    std::vector<uint32_t> len(nt);
    if (std::fread(off.data(), 8, nt, f) != nt || std::fread(len.data(), 4, nt, f) != nt) return 1;
    const int n = tc * tc;
    FILE *o = dry ? nullptr : std::fopen(argv[2], "wb");
    if (!dry && !o) return 1;
    std::vector<int64_t> noff(nt, 0);
    std::vector<uint32_t> nlen(nt, 0);
    if (o) std::fwrite(mg, 8, 1, o), std::fwrite(hd, 4, 3, o), std::fwrite(ti, 4, 3, o), std::fwrite(noff.data(), 8, nt, o),
        std::fwrite(nlen.data(), 4, nt, o);
    int64_t at = 32 + int64_t(nt) * 12;
    long long spikes = 0, tilesHit = 0;
    std::vector<uint8_t> bl, raw(size_t(n) * 3), packed;
    std::vector<uint16_t> was(n), win;
    for (size_t k = 0; k < nt; ++k) {
        if (off[k] == 0) continue;
        bl.resize(len[k]);
        if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size() ||
            !tpUnpack(bl.data(), bl.size(), raw.data(), raw.size())) {
            std::fprintf(stderr, "rockspike: tile %zu unreadable\n", k);
            return 1;
        }
        uint16_t *cm = reinterpret_cast<uint16_t *>(raw.data());
        uint8_t *e = raw.data() + size_t(n) * 2;
        std::memcpy(was.data(), cm, size_t(n) * 2);
        long long here = 0;
        for (int j = 0; j < tc; ++j)
            for (int i = 0; i < tc; ++i) {
                const int v = was[size_t(j) * tc + i];
                if (v < kMinCm) continue;
                int mass = 0;
                win.clear();
                for (int b = std::max(0, j - kR); b <= std::min(tc - 1, j + kR); ++b)
                    for (int a = std::max(0, i - kR); a <= std::min(tc - 1, i + kR); ++a) {
                        const int w = was[size_t(b) * tc + a];
                        mass += w * 2 >= v;
                        win.push_back(uint16_t(w));
                    }
                if (mass > kMaxMass) continue;
                std::nth_element(win.begin(), win.begin() + win.size() / 2, win.end());
                const size_t q = size_t(j) * tc + i;
                cm[q] = win[win.size() / 2];
                if (cm[q] == 0) e[q] = 0;
                if (dry && (spikes + here) % 200000 == 0)   // (a few of them, where -- world metres, for a look)
                    std::printf("  spike %.1f m at %.1f %.1f\n", v / 100.0, hd[0] + ((k % tx) * tc + i + 0.5) * hd[2],
                                hd[1] + ((k / tx) * tc + j + 0.5) * hd[2]);
                ++here;
            }
        spikes += here;
        tilesHit += here > 0;
        if (!o) continue;
        const uint8_t *src = bl.data();
        size_t sn = bl.size();
        if (here) {
            if (!tpPack(raw.data(), raw.size(), &packed)) return 1;
            src = packed.data(), sn = packed.size();
        }
        noff[k] = at, nlen[k] = uint32_t(sn);
        std::fwrite(src, 1, sn, o);
        at += int64_t(sn);
    }
    if (o) {
        _fseeki64(o, 32, SEEK_SET);
        std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
        std::fclose(o);
    }
    std::printf("rockspike: %lld spike cells (over %.1f m, a trunk's mass) in %lld tiles%s\n", spikes, kMinCm / 100.0, tilesHit,
                dry ? " -- dry run, nothing written" : "");
    return 0;
}
