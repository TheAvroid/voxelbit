// ---------------------------------------------------------------------------
// vbpack.cpp -- the streamed ground's files PACKED A TILE AT A TIME (src/world/tilepack.h; user 2026-10-23,
// the 100 km block: "go ahead and build out the entire thing").
//
//   vbpack IN OUT       IN a raw .vbtile (VBTILE1) or .vbrocks / .vboutcrops (VBROCKS1), OUT its packed twin
//                       (VBTILE2 / VBROCKS2). Every tile is unpacked again and compared with IN before OUT is
//                       called good -- a byte off and it says so and exits 1.
//
// The engine reads either kind (DemTiles::open, RockTiles::open). The tools keep writing the raw kind
// (rock2tiles, rock2boulders, DemTiles::bake), so this is the LAST step before a block ships.
//
// Build (tools/vbpack.bat): cl /O2 /std:c++20 /EHsc vbpack.cpp ..\src\world\tilepack.cpp /I ..\src Cabinet.lib
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#include <algorithm>
#include <atomic>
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

// THE WORK: `count` records of `recBytes`, record r read from `src(r)` (its raw offset, 0 = absent), packed on every
// core in batches, written in order. Returns each record's packed blob as (offset, length) in OUT.
struct Packed {
    std::vector<uint64_t> off;
    std::vector<uint32_t> len;
    uint64_t rawBytes = 0, packedBytes = 0;
};

bool packAll(FILE *in, FILE *out, size_t count, size_t recBytes, const std::vector<uint64_t> &srcOff, Packed *p) {
    p->off.assign(count, 0);
    p->len.assign(count, 0);
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    const size_t batch = 256;
    std::vector<std::vector<uint8_t>> raw(batch), blob(batch);
    for (size_t b0 = 0; b0 < count; b0 += batch) {
        const size_t b1 = std::min(count, b0 + batch);
        for (size_t r = b0; r < b1; ++r) {   // read in order (one disk, one head)
            std::vector<uint8_t> &rr = raw[r - b0];
            rr.clear();
            if (srcOff[r] == 0) continue;
            rr.resize(recBytes);
            if (!readAt(in, srcOff[r], rr.data(), rr.size())) {
                std::fprintf(stderr, "vbpack: short read at record %zu\n", r);
                return false;
            }
        }
        std::atomic<size_t> next{b0};
        std::atomic<bool> bad{false};
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < nt; ++t)
            pool.emplace_back([&] {
                for (size_t r; (r = next.fetch_add(1)) < b1;) {
                    blob[r - b0].clear();
                    if (raw[r - b0].empty()) continue;
                    if (!tpPack(raw[r - b0].data(), raw[r - b0].size(), &blob[r - b0])) bad = true;
                }
            });
        for (auto &t : pool) t.join();
        if (bad) {
            std::fprintf(stderr, "vbpack: the codec refused a record in %zu..%zu\n", b0, b1);
            return false;
        }
        for (size_t r = b0; r < b1; ++r) {
            if (blob[r - b0].empty()) continue;
            p->off[r] = uint64_t(_ftelli64(out));
            p->len[r] = uint32_t(blob[r - b0].size());
            std::fwrite(blob[r - b0].data(), 1, blob[r - b0].size(), out);
            p->rawBytes += recBytes;
            p->packedBytes += blob[r - b0].size();
        }
        if ((b0 / batch) % 40 == 0)
            std::printf("  %zu / %zu records, %.0f MB -> %.0f MB\n", b1, count, p->rawBytes / 1048576.0, p->packedBytes / 1048576.0);
    }
    return true;
}

// EVERY RECORD BACK OUT AND COMPARED: OUT is only good if it gives IN back byte for byte
bool verify(FILE *in, FILE *out, size_t count, size_t recBytes, const std::vector<uint64_t> &srcOff, const Packed &p) {
    std::vector<uint8_t> a(recBytes), b(recBytes), blob;
    for (size_t r = 0; r < count; ++r) {
        if (srcOff[r] == 0) continue;
        blob.resize(p.len[r]);
        if (!readAt(in, srcOff[r], a.data(), a.size()) || !readAt(out, p.off[r], blob.data(), blob.size()) ||
            !tpUnpack(blob.data(), blob.size(), b.data(), b.size()) || std::memcmp(a.data(), b.data(), recBytes) != 0) {
            std::fprintf(stderr, "vbpack: record %zu does NOT come back as it went in\n", r);
            return false;
        }
    }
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
    const size_t rec = size_t(th.tile) * th.tile * 3;
    std::vector<uint64_t> srcOff;
    uint64_t at = sizeof th;
    for (int d = 0; d < th.levels; ++d) {
        const int lw = (th.w0 + (1 << d) - 1) >> d, lh = (th.h0 + (1 << d) - 1) >> d;
        const int tx = (lw + th.tile - 1) / th.tile, ty = (lh + th.tile - 1) / th.tile;
        for (int i = 0; i < tx * ty; ++i, at += rec) srcOff.push_back(at);
    }
    const uint64_t n = srcOff.size();
    TileHeader oh = th;
    std::memcpy(oh.magic, "VBTILE2", 8);
    std::fwrite(&oh, sizeof oh, 1, out);
    std::fwrite(&n, 8, 1, out);
    std::vector<uint64_t> table(size_t(n) + 1, 0);
    std::fwrite(table.data(), 8, table.size(), out);   // (filled in below)
    Packed p;
    if (!packAll(in, out, size_t(n), rec, srcOff, &p)) return 1;
    for (size_t r = 0; r < n; ++r) table[r] = p.off[r];
    table[size_t(n)] = uint64_t(_ftelli64(out));
    _fseeki64(out, int64_t(sizeof oh + 8), SEEK_SET);
    std::fwrite(table.data(), 8, table.size(), out);
    std::fflush(out);
    std::printf("vbpack: %llu tiles, %.0f MB -> %.0f MB (%.1fx); verifying...\n", (unsigned long long)n,
                p.rawBytes / 1048576.0, p.packedBytes / 1048576.0, double(p.rawBytes) / double(std::max<uint64_t>(1, p.packedBytes)));
    return verify(in, out, size_t(n), rec, srcOff, p) ? 0 : 1;
}

int packRocks(FILE *in, FILE *out) {
    char mg[8];
    float hd[3];
    int32_t ti[3];
    if (!readAt(in, 0, mg, 8) || std::fread(hd, 4, 3, in) != 3 || std::fread(ti, 4, 3, in) != 3) return 1;
    const size_t n = size_t(ti[1]) * size_t(ti[2]), rec = size_t(ti[0]) * size_t(ti[0]) * 3;
    std::vector<int64_t> o(n);
    if (std::fread(o.data(), 8, n, in) != n) return 1;
    std::vector<uint64_t> srcOff(n);
    for (size_t i = 0; i < n; ++i) srcOff[i] = uint64_t(std::max<int64_t>(0, o[i]));
    std::fwrite("VBROCKS2", 8, 1, out);
    std::fwrite(hd, 4, 3, out);
    std::fwrite(ti, 4, 3, out);
    const uint64_t tableAt = uint64_t(_ftelli64(out));
    std::vector<int64_t> offOut(n, 0);
    std::vector<uint32_t> lenOut(n, 0);
    std::fwrite(offOut.data(), 8, n, out);
    std::fwrite(lenOut.data(), 4, n, out);
    Packed p;
    if (!packAll(in, out, n, rec, srcOff, &p)) return 1;
    for (size_t i = 0; i < n; ++i) offOut[i] = int64_t(p.off[i]), lenOut[i] = p.len[i];
    _fseeki64(out, int64_t(tableAt), SEEK_SET);
    std::fwrite(offOut.data(), 8, n, out);
    std::fwrite(lenOut.data(), 4, n, out);
    std::fflush(out);
    size_t stored = 0;
    for (uint64_t s : srcOff) stored += s != 0;
    std::printf("vbpack: %zu of %zu rock tiles stored, %.0f MB -> %.0f MB (%.1fx); verifying...\n", stored, n,
                p.rawBytes / 1048576.0, p.packedBytes / 1048576.0, double(p.rawBytes) / double(std::max<uint64_t>(1, p.packedBytes)));
    return verify(in, out, n, rec, srcOff, p) ? 0 : 1;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: vbpack IN OUT   (a .vbtile or .vbrocks/.vboutcrops, raw -> packed)\n");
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
    if (std::memcmp(mg, "VBTILE1", 7) == 0) {
        TileHeader th{};
        readAt(in, 0, &th, sizeof th);
        rc = packTiles(in, out, th);
    } else if (std::memcmp(mg, "VBROCKS1", 8) == 0) {
        rc = packRocks(in, out);
    } else {
        std::fprintf(stderr, "vbpack: %s is neither a VBTILE1 nor a VBROCKS1 (already packed?)\n", argv[1]);
    }
    std::fclose(in);
    std::fclose(out);
    if (rc != 0) std::remove(argv[2]);
    std::printf("vbpack: %s in %.1f s\n", rc == 0 ? "GOOD -- every tile unpacked and matched" : "FAILED -- nothing written",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return rc;
}
