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
//   rockspike IN.vboutcrops OUT.vboutcrops [--dry] [--near X Z R]
//
// VBROCKS2 (XPRESS) or VBROCKS3 (LZMS -- the North Cascades' dia100, 2026-11-27: "still having the cliff spiking issue ... its
// happening at the base"): read and written in the input's own codec. --near counts the spikes within R m of world X, Z.
//
// Build: cl /O2 /std:c++20 /EHsc /DNOMINMAX /I ..\src rockspike.cpp ..\src\world\tilepack.cpp /link Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <vector>

using namespace v2;

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "rockspike IN OUT [--dry]\n");
        return 1;
    }
    bool dry = false, nearOn = false;
    double nx = 0, nz = 0, nr = 0;
    for (int a = 3; a < argc; ++a) {
        if (std::strcmp(argv[a], "--dry") == 0) dry = true;
        else if (std::strcmp(argv[a], "--near") == 0 && a + 3 < argc)
            nearOn = true, nx = std::atof(argv[a + 1]), nz = std::atof(argv[a + 2]), nr = std::atof(argv[a + 3]), a += 3;
    }
    constexpr int kMinCm = 200, kMaxMass = 9, kR = 3;
    FILE *f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (std::fread(mg, 8, 1, f) != 1 || (std::memcmp(mg, "VBROCKS2", 8) != 0 && std::memcmp(mg, "VBROCKS3", 8) != 0) ||
        std::fread(hd, 4, 3, f) != 3 || std::fread(ti, 4, 3, f) != 3) {
        std::fprintf(stderr, "rockspike: not a VBROCKS2 / VBROCKS3\n");
        return 1;
    }
    const int codec = std::memcmp(mg, "VBROCKS3", 8) == 0 ? kTpLzms : kTpXpress;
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
    // (ON EVERY CORE, 2026-11-27: one thread LZMS-repacking dia100's 312,450 hit tiles ran ~2 h. A batch of tiles is read in
    //  order, cleaned and repacked a tile per worker, then written in order -- the same bytes as the one-thread loop)
    std::atomic<long long> spikes{0}, tilesHit{0}, nearSp{0};
    std::mutex pm;
    const unsigned nth = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);   // (8: each holds an LZMS compressor -- large)
    constexpr size_t kBatch = 4096;
    std::vector<std::vector<uint8_t>> blob(kBatch), outb(kBatch);
    std::vector<char> repacked(kBatch);
    std::vector<size_t> ks;
    // ONE POOL FOR THE WHOLE RUN (2026-11-27: a pool started for every batch leaked -- tilepack's per-thread compressor is
    // a thread_local POINTER, never freed when its thread ends, and an LZMS compressor is large: 39 GB committed by a third
    // of the map, the machine at 0.5 GB free). The workers live across batches; the main thread hands each batch out by
    // a generation count and waits for them all.
    std::atomic<size_t> next{0};
    std::atomic<bool> fail{false};
    std::mutex bm;
    std::condition_variable cvGo, cvDone;
    unsigned gen = 0, doneCount = 0;
    bool quit = false;
    auto worker = [&] {
        std::vector<uint8_t> raw(size_t(n) * 3);
        std::vector<uint16_t> was(n), win;
        unsigned seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(bm);
                cvGo.wait(l, [&] { return gen != seen || quit; });
                if (quit) return;
                seen = gen;
            }
            for (size_t q0; (q0 = next.fetch_add(1)) < ks.size();) {
                const size_t k = ks[q0];
                repacked[q0] = 0;
                if (!tpUnpack(blob[q0].data(), blob[q0].size(), raw.data(), raw.size(), codec)) { fail = true; continue; }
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
                        for (int bb = std::max(0, j - kR); bb <= std::min(tc - 1, j + kR); ++bb)
                            for (int aa = std::max(0, i - kR); aa <= std::min(tc - 1, i + kR); ++aa) {
                                const int w = was[size_t(bb) * tc + aa];
                                mass += w * 2 >= v;
                                win.push_back(uint16_t(w));
                            }
                        if (mass > kMaxMass) continue;
                        std::nth_element(win.begin(), win.begin() + win.size() / 2, win.end());
                        const size_t q = size_t(j) * tc + i;
                        cm[q] = win[win.size() / 2];
                        if (cm[q] == 0) e[q] = 0;
                        if (nearOn) {
                            const double wx = hd[0] + ((k % tx) * tc + i + 0.5) * hd[2], wz = hd[1] + ((k / tx) * tc + j + 0.5) * hd[2];
                            if ((wx - nx) * (wx - nx) + (wz - nz) * (wz - nz) <= nr * nr) {
                                const long long c = nearSp.fetch_add(1);
                                if (dry && c < 40) {
                                    std::lock_guard<std::mutex> lg(pm);
                                    std::printf("  near: %.1f m at %.1f %.1f\n", v / 100.0, wx, wz);
                                }
                            }
                        }
                        ++here;
                    }
                spikes += here;
                tilesHit += here > 0;
                if (here && !dry) {
                    if (!tpPack(raw.data(), raw.size(), &outb[q0], codec)) { fail = true; continue; }
                    repacked[q0] = 1;
                }
            }
            {
                std::lock_guard<std::mutex> l(bm);
                if (++doneCount == nth) cvDone.notify_one();
            }
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nth; ++t) pool.emplace_back(worker);
    auto stopPool = [&] {
        {
            std::lock_guard<std::mutex> l(bm);
            quit = true;
        }
        cvGo.notify_all();
        for (std::thread &t : pool) t.join();
    };
    for (size_t k0 = 0; k0 < nt; k0 += kBatch) {
        ks.clear();
        for (size_t k = k0; k < std::min(nt, k0 + kBatch); ++k) {
            if (off[k] == 0) continue;
            std::vector<uint8_t> &bl = blob[ks.size()];
            bl.resize(len[k]);
            if (_fseeki64(f, off[k], SEEK_SET) != 0 || std::fread(bl.data(), 1, bl.size(), f) != bl.size()) {
                std::fprintf(stderr, "rockspike: tile %zu unreadable\n", k);
                stopPool();
                return 1;
            }
            ks.push_back(k);
        }
        next = 0;
        {
            std::unique_lock<std::mutex> l(bm);
            doneCount = 0;
            ++gen;
            cvGo.notify_all();
            cvDone.wait(l, [&] { return doneCount == nth; });
        }
        if (fail) {
            std::fprintf(stderr, "rockspike: a tile in the batch from %zu would not unpack / pack\n", k0);
            stopPool();
            return 1;
        }
        if (!o) continue;
        for (size_t q0 = 0; q0 < ks.size(); ++q0) {
            const std::vector<uint8_t> &src = repacked[q0] ? outb[q0] : blob[q0];
            noff[ks[q0]] = at, nlen[ks[q0]] = uint32_t(src.size());
            std::fwrite(src.data(), 1, src.size(), o);
            at += int64_t(src.size());
        }
        if ((k0 / kBatch) % 64 == 0) std::printf("  %.0f%% of the tiles\n", 100.0 * double(k0) / double(nt)), std::fflush(stdout);
    }
    stopPool();
    const long long nearSpikes = nearSp.load();
    if (o) {
        _fseeki64(o, 32, SEEK_SET);
        std::fwrite(noff.data(), 8, nt, o), std::fwrite(nlen.data(), 4, nt, o);
        std::fclose(o);
    }
    if (nearOn) std::printf("rockspike: %lld of them within %.0f m of %.0f, %.0f\n", nearSpikes, nr, nx, nz);
    std::printf("rockspike: %lld spike cells (over %.1f m, a trunk's mass) in %lld tiles%s\n", spikes.load(), kMinCm / 100.0, tilesHit.load(),
                dry ? " -- dry run, nothing written" : "");
    return 0;
}
