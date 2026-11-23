// ---------------------------------------------------------------------------
// vbpack.cpp -- the streamed ground's files PACKED A TILE AT A TIME (src/world/tilepack.h; user 2026-10-23,
// the 100 km block: "go ahead and build out the entire thing").
//
//   vbpack IN OUT       IN a .vbtile (VBTILE1 raw / VBTILE2 XPRESS) or .vbrocks / .vboutcrops (VBROCKS1 / VBROCKS2),
//                       OUT its LZMS twin (VBTILE3 / VBROCKS3). Every tile is unpacked again and compared with IN's
//                       before OUT is called good -- a byte off and it says so and exits 1.
//
// LZMS since 2026-11-05 (user: "the first download smaller and faster"): tools/package.py runs this on the shipped
// map's .vbtile and .vboutcrops at staging (cached in dist/lzms-cache), so the players' download is ~3.4 GB smaller.
// The map tools keep writing the raw kind or VBTILE2/VBROCKS2 (rock2tiles, rockclip, vbtiles, DemTiles::bake ...);
// the engine reads all of them (DemTiles::open, RockTiles::open).
//
// Build (tools/vbpack.bat): cl /O2 /std:c++20 /EHsc vbpack.cpp ..\src\world\tilepack.cpp /I ..\src Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace v2;

namespace {

bool readAt(FILE *f, uint64_t at, void *dst, size_t n) {
    return _fseeki64(f, int64_t(at), SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n;
}

// THE SOURCE: record r is srcLen[r] bytes at srcOff[r] (0 = absent) -- raw (srcPacked false, srcLen = the record)
// or an XPRESS blob to unpack into recBytes
struct Source {
    FILE *f = nullptr;
    size_t recBytes = 0;
    bool packed = false;
    std::vector<uint64_t> off;
    std::vector<uint32_t> len;
    // the bytes as stored (read in order on one thread -- one disk, one head)
    bool read(size_t r, std::vector<uint8_t> *b) const {
        b->clear();
        if (off[r] == 0 || len[r] == 0) return true;
        b->resize(len[r]);
        return readAt(f, off[r], b->data(), b->size());
    }
    // ...made the raw record (any thread)
    bool raw(std::vector<uint8_t> *b, std::vector<uint8_t> *scratch) const {
        if (!packed || b->empty()) return true;
        scratch->resize(recBytes);
        if (!tpUnpack(b->data(), b->size(), scratch->data(), scratch->size(), kTpXpress)) return false;
        b->swap(*scratch);
        return true;
    }
};

struct Packed {
    std::vector<uint64_t> off;
    std::vector<uint32_t> len;
    uint64_t rawBytes = 0, packedBytes = 0, inBytes = 0;
};

// THE WORK: every record read in order, unpacked (if it was) and packed LZMS on every core in batches, written in order
bool packAll(const Source &s, FILE *out, Packed *p) {
    const size_t count = s.off.size();
    p->off.assign(count, 0);
    p->len.assign(count, 0);
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    const size_t batch = 512;
    std::vector<std::vector<uint8_t>> in(batch), blob(batch);
    // ONE POOL FOR THE WHOLE RUN (user 2026-11-22, dia100's 2.44 M outcrop records: a pool made per batch left each
    // thread's LZMS + XPRESS compressors behind -- tilepack keeps them for the thread's life, never freed -- and at
    // ~700 k records the leaked compressors ran memory out: "a record would not unpack or pack")
    size_t b0 = 0, b1 = 0;
    std::atomic<size_t> next{0};
    std::atomic<bool> bad{false}, quit{false};
    std::barrier sync(std::ptrdiff_t(nt) + 1);
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < nt; ++t)
        pool.emplace_back([&] {
            std::vector<uint8_t> scratch;
            for (;;) {
                sync.arrive_and_wait();   // a batch is read (or the run is over)
                if (quit) return;
                for (size_t r; (r = next.fetch_add(1)) < b1;) {
                    blob[r - b0].clear();
                    std::vector<uint8_t> &rr = in[r - b0];
                    if (rr.empty()) continue;
                    if (!s.raw(&rr, &scratch) || rr.size() != s.recBytes ||
                        !tpPack(rr.data(), rr.size(), &blob[r - b0], kTpLzms))
                        bad = true;
                }
                sync.arrive_and_wait();   // this batch packed
            }
        });
    auto stop = [&] {
        quit = true;
        sync.arrive_and_wait();
        for (auto &t : pool) t.join();
    };
    for (b0 = 0; b0 < count; b0 += batch) {
        b1 = std::min(count, b0 + batch);
        for (size_t r = b0; r < b1; ++r) {
            if (!s.read(r, &in[r - b0])) {
                std::fprintf(stderr, "vbpack: short read at record %zu\n", r);
                stop();
                return false;
            }
            p->inBytes += in[r - b0].size();
        }
        next = b0;
        sync.arrive_and_wait();   // go
        sync.arrive_and_wait();   // done
        if (bad) {
            std::fprintf(stderr, "vbpack: a record in %zu..%zu would not unpack or pack\n", b0, b1);
            stop();
            return false;
        }
        for (size_t r = b0; r < b1; ++r) {
            if (blob[r - b0].empty()) continue;
            p->off[r] = uint64_t(_ftelli64(out));
            p->len[r] = uint32_t(blob[r - b0].size());
            std::fwrite(blob[r - b0].data(), 1, blob[r - b0].size(), out);
            p->rawBytes += s.recBytes;
            p->packedBytes += blob[r - b0].size();
        }
        if ((b0 / batch) % 40 == 0)
            std::printf("  %zu / %zu records, %.0f MB in -> %.0f MB\n", b1, count, p->inBytes / 1048576.0,
                        p->packedBytes / 1048576.0);
    }
    stop();
    return true;
}

// EVERY RECORD BACK OUT AND COMPARED: OUT is only good if it gives IN's raw records back byte for byte
bool verify(const Source &s, FILE *out, const Packed &p) {
    std::vector<uint8_t> a, b(s.recBytes), blob, scratch;
    double unpackS = 0.0;
    size_t n = 0;
    for (size_t r = 0; r < s.off.size(); ++r) {
        if (!s.read(r, &a) || !s.raw(&a, &scratch)) return false;
        if (a.empty() != (p.len[r] == 0)) {
            std::fprintf(stderr, "vbpack: record %zu is there in one file and not the other\n", r);
            return false;
        }
        if (a.empty()) continue;
        blob.resize(p.len[r]);
        if (!readAt(out, p.off[r], blob.data(), blob.size())) return false;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = tpUnpack(blob.data(), blob.size(), b.data(), b.size(), kTpLzms);
        unpackS += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        ++n;
        if (!ok || a.size() != b.size() || std::memcmp(a.data(), b.data(), b.size()) != 0) {
            std::fprintf(stderr, "vbpack: record %zu does NOT come back as it went in\n", r);
            return false;
        }
    }
    std::printf("vbpack: %zu records verified; an LZMS unpack takes %.3f ms\n", n, n ? unpackS / n * 1e3 : 0.0);
    return true;
}

#pragma pack(push, 1)
struct TileHeader {
    char magic[8];
    int32_t levels, tile, w0, h0;
    float datum;
    int32_t rampCount;
    uint8_t ramp[30];
    uint8_t pad[66];
};
#pragma pack(pop)
static_assert(sizeof(TileHeader) == 128, "vbtile header");

int packTiles(FILE *in, FILE *out, const TileHeader &th) {
    Source s;
    s.f = in;
    s.recBytes = size_t(th.tile) * th.tile * 3;
    s.packed = std::memcmp(th.magic, "VBTILE2", 7) == 0;
    uint64_t at = sizeof th, n = 0;
    for (int d = 0; d < th.levels; ++d) {
        const int lw = (th.w0 + (1 << d) - 1) >> d, lh = (th.h0 + (1 << d) - 1) >> d;
        const int tx = (lw + th.tile - 1) / th.tile, ty = (lh + th.tile - 1) / th.tile;
        n += uint64_t(tx) * uint64_t(ty);
    }
    if (s.packed) {   // the record count, then n + 1 offsets
        uint64_t m = 0;
        std::vector<uint64_t> t(size_t(n) + 1);
        if (!readAt(in, sizeof th, &m, 8) || m != n || !readAt(in, sizeof th + 8, t.data(), t.size() * 8)) {
            std::fprintf(stderr, "vbpack: a VBTILE2 with a bad record table\n");
            return 1;
        }
        for (size_t r = 0; r < size_t(n); ++r) {
            s.off.push_back(t[r + 1] > t[r] ? t[r] : 0);
            s.len.push_back(uint32_t(t[r + 1] > t[r] ? t[r + 1] - t[r] : 0));
        }
    } else {
        for (uint64_t r = 0; r < n; ++r, at += s.recBytes) s.off.push_back(at), s.len.push_back(uint32_t(s.recBytes));
    }
    TileHeader oh = th;
    std::memcpy(oh.magic, "VBTILE3", 8);
    std::fwrite(&oh, sizeof oh, 1, out);
    std::fwrite(&n, 8, 1, out);
    std::vector<uint64_t> table(size_t(n) + 1, 0);
    std::fwrite(table.data(), 8, table.size(), out);   // (filled in below)
    Packed p;
    if (!packAll(s, out, &p)) return 1;
    // record r is table[r] .. table[r + 1]: an absent one gets the next one's start (no bytes)
    table[size_t(n)] = uint64_t(_ftelli64(out));
    for (size_t r = size_t(n); r-- > 0;) table[r] = p.len[r] ? p.off[r] : table[r + 1];
    _fseeki64(out, int64_t(sizeof oh + 8), SEEK_SET);
    std::fwrite(table.data(), 8, table.size(), out);
    std::fflush(out);
    std::printf("vbpack: %llu tiles, %.0f MB in -> %.0f MB LZMS (%.0f MB raw); verifying...\n", (unsigned long long)n,
                p.inBytes / 1048576.0, p.packedBytes / 1048576.0, p.rawBytes / 1048576.0);
    return verify(s, out, p) ? 0 : 1;
}

int packRocks(FILE *in, FILE *out, bool packed) {
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (!readAt(in, 0, mg, 8) || std::fread(hd, 4, 3, in) != 3 || std::fread(ti, 4, 3, in) != 3) return 1;
    const size_t n = size_t(ti[1]) * size_t(ti[2]);
    Source s;
    s.f = in;
    s.recBytes = size_t(ti[0]) * size_t(ti[0]) * 3;
    s.packed = packed;
    std::vector<int64_t> o(n);
    if (std::fread(o.data(), 8, n, in) != n) return 1;
    s.off.resize(n);
    for (size_t i = 0; i < n; ++i) s.off[i] = uint64_t(std::max<int64_t>(0, o[i]));
    s.len.assign(n, uint32_t(s.recBytes));
    if (packed && std::fread(s.len.data(), 4, n, in) != n) return 1;
    std::fwrite("VBROCKS3", 8, 1, out);
    std::fwrite(hd, 4, 3, out);
    std::fwrite(ti, 4, 3, out);
    const uint64_t tableAt = uint64_t(_ftelli64(out));
    std::vector<int64_t> offOut(n, 0);
    std::vector<uint32_t> lenOut(n, 0);
    std::fwrite(offOut.data(), 8, n, out);
    std::fwrite(lenOut.data(), 4, n, out);
    Packed p;
    if (!packAll(s, out, &p)) return 1;
    size_t stored = 0;
    for (size_t i = 0; i < n; ++i) offOut[i] = int64_t(p.off[i]), lenOut[i] = p.len[i], stored += p.len[i] != 0;
    _fseeki64(out, int64_t(tableAt), SEEK_SET);
    std::fwrite(offOut.data(), 8, n, out);
    std::fwrite(lenOut.data(), 4, n, out);
    std::fflush(out);
    std::printf("vbpack: %zu of %zu rock tiles stored, %.0f MB in -> %.0f MB LZMS (%.0f MB raw); verifying...\n", stored, n,
                p.inBytes / 1048576.0, p.packedBytes / 1048576.0, p.rawBytes / 1048576.0);
    return verify(s, out, p) ? 0 : 1;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: vbpack IN OUT   (a .vbtile or .vbrocks/.vboutcrops -> its LZMS twin)\n");
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    FILE *in = std::fopen(argv[1], "rb");
    if (!in) {
        std::fprintf(stderr, "vbpack: cannot open %s\n", argv[1]);
        return 1;
    }
    FILE *out = std::fopen(argv[2], "w+b");
    if (!out) {
        std::fprintf(stderr, "vbpack: cannot write %s\n", argv[2]);
        return 1;
    }
    char mg[8] = {};
    std::fread(mg, 8, 1, in);
    int rc = 1;
    if (std::memcmp(mg, "VBTILE1", 7) == 0 || std::memcmp(mg, "VBTILE2", 7) == 0) {
        TileHeader th{};
        readAt(in, 0, &th, sizeof th);
        rc = packTiles(in, out, th);
    } else if (std::memcmp(mg, "VBROCKS1", 8) == 0 || std::memcmp(mg, "VBROCKS2", 8) == 0) {
        rc = packRocks(in, out, mg[7] == '2');
    } else {
        std::fprintf(stderr, "vbpack: %s is not a VBTILE1/2 or VBROCKS1/2 (already LZMS?)\n", argv[1]);
    }
    std::fclose(in);
    std::fclose(out);
    if (rc != 0) std::remove(argv[2]);
    std::printf("vbpack: %s in %.1f s\n", rc == 0 ? "GOOD -- every tile unpacked and matched" : "FAILED -- nothing written",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return rc;
}
