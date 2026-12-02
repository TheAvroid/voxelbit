// ---------------------------------------------------------------------------
// vbtpatch.cpp -- a packed .vbtile made again for ONE SQUARE of its map, every other tile copied as it is (user 2026-12-02,
// after tools/shore_square.py fixed Gorge Lake's walls in dia100's .vbdem: "dont do the whole 100km, just do my current area").
//
//   vbtpatch OLD.vbtile BLOCK.vbdem BLOCK.vbcov OUT.vbtile I0 J0 N
//
// I0 J0 N: the square in level-0 cells (the .vbdem's columns / rows). On every level, a sample whose 2^d x 2^d block of
// level-0 cells touches the square is made again -- the same float arithmetic in the same order as vbtiles.cpp (level 0
// = (dem - datum) * 10, each level up tileReduce4 of its 2 x 2) -- into the old tile's own record (unpacked, those samples
// written, packed again); the rest of the file's blobs copied byte for byte. The datum is the OLD file's (a moved datum
// needs a relaunch -- DemTiles::reopenLocal refuses it). Interior squares only (no map-edge clamps).
// Build: tools/vbtpatch.bat
// ---------------------------------------------------------------------------
#include "world/tilepack.h"
#include "world/tilereduce.h"

#include <algorithm>
#include <array>
#include <unordered_map>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace v2;

namespace {
constexpr int kTile = 256, kLevels = 6, kAlign = 1 << (kLevels - 1);
constexpr size_t kRecord = size_t(kTile) * kTile * 3;
#pragma pack(push, 1)
struct TileHeader {
    char magic[8];
    int32_t levels, tile, w0, h0;
    float datum;
    int32_t rampCount;
    uint8_t ramp[30];
    float worldDatum;
    char wdTag[4];
    uint8_t pad[58];
};
#pragma pack(pop)
static_assert(sizeof(TileHeader) == 128, "vbtile header");
constexpr int64_t kDemHdr = 104, kCovHdr = 210;
}  // namespace

int main(int argc, char **argv) {
    if (argc < 6) {
        std::fprintf(stderr, "usage: vbtpatch OLD.vbtile BLOCK.vbdem BLOCK.vbcov OUT.vbtile I0 J0 N | --list SQUARES.txt (I0 J0 N a line)\n");
        return 2;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::string oldPath = argv[1], demPath = argv[2], covPath = argv[3], outPath = argv[4];
    // THE SQUARES (2026-12-02, "apply those water wall fixes across the entire 100km map": many squares, ONE pass over the file)
    std::vector<std::array<int, 3>> sq;
    if (std::string(argv[5]) == "--list" && argc >= 7) {
        FILE *fl = std::fopen(argv[6], "r");
        if (!fl) return std::fprintf(stderr, "vbtpatch: cannot open %s\n", argv[6]), 1;
        for (int a, b, c; std::fscanf(fl, "%d %d %d", &a, &b, &c) == 3;) sq.push_back({a, b, c});
        std::fclose(fl);
    } else if (argc >= 8) {
        sq.push_back({std::atoi(argv[5]), std::atoi(argv[6]), std::atoi(argv[7])});
    }
    if (sq.empty()) return std::fprintf(stderr, "vbtpatch: no squares\n"), 1;
    FILE *fo = std::fopen(oldPath.c_str(), "rb");
    if (!fo) return std::fprintf(stderr, "vbtpatch: cannot open %s\n", oldPath.c_str()), 1;
    TileHeader th{};
    if (std::fread(&th, sizeof th, 1, fo) != 1 || th.levels != kLevels || th.tile != kTile ||
        (std::memcmp(th.magic, "VBTILE2", 7) != 0 && std::memcmp(th.magic, "VBTILE3", 7) != 0))
        return std::fprintf(stderr, "vbtpatch: not a packed VBTILE2/3 of this layout\n"), 1;
    const int codec = std::memcmp(th.magic, "VBTILE3", 7) == 0 ? kTpLzms : kTpXpress;
    const int W = th.w0, H = th.h0;
    uint64_t nrec = 0;
    std::fread(&nrec, 8, 1, fo);
    int lw[kLevels], lh[kLevels], ltx[kLevels], lty[kLevels];
    uint64_t first[kLevels], want = 0;
    for (int d = 0; d < kLevels; ++d) {
        lw[d] = (W + (1 << d) - 1) >> d, lh[d] = (H + (1 << d) - 1) >> d;
        ltx[d] = (lw[d] + kTile - 1) / kTile, lty[d] = (lh[d] + kTile - 1) / kTile;
        first[d] = want, want += uint64_t(ltx[d]) * lty[d];
    }
    if (nrec != want) return std::fprintf(stderr, "vbtpatch: record table of %llu, expected %llu\n", (unsigned long long)nrec, (unsigned long long)want), 1;
    std::vector<uint64_t> off(size_t(nrec) + 1);
    if (std::fread(off.data(), 8, off.size(), fo) != off.size()) return std::fprintf(stderr, "vbtpatch: short table\n"), 1;
    FILE *fd = std::fopen(demPath.c_str(), "rb"), *fc = std::fopen(covPath.c_str(), "rb");
    if (!fd || !fc) return std::fprintf(stderr, "vbtpatch: cannot open the .vbdem / .vbcov\n"), 1;

    // every touched record unpacked once and kept (two squares may share a tile); packed at the end
    std::unordered_map<uint64_t, std::vector<uint8_t>> rawOf;
    long long touched[kLevels] = {}, differ[kLevels] = {};
    for (const auto &q3 : sq) {
        const int I0 = q3[0], J0 = q3[1], N = q3[2];
        // THE WINDOW: the square widened to the coarsest level's 2^5 grid, so every 2 x 2 pairs as it does across the map
        const int wi0 = (I0 / kAlign) * kAlign, wj0 = (J0 / kAlign) * kAlign;
        const int wi1 = ((I0 + N + kAlign - 1) / kAlign) * kAlign, wj1 = ((J0 + N + kAlign - 1) / kAlign) * kAlign;
        if (wi0 < 0 || wj0 < 0 || wi1 > W || wj1 > H) {
            std::printf("  square %d %d + %d: at the map's edge -- skipped\n", I0, J0, N);
            continue;
        }
        const int ww = wi1 - wi0, wh = wj1 - wj0;
        std::vector<float> hv(static_cast<size_t>(ww) * wh);
        std::vector<uint8_t> cv(static_cast<size_t>(ww) * wh);
        std::vector<float> row(static_cast<size_t>(ww));
        for (int j = 0; j < wh; ++j) {
            _fseeki64(fd, kDemHdr + (int64_t(wj0 + j) * W + wi0) * 4, SEEK_SET);
            _fseeki64(fc, kCovHdr + int64_t(wj0 + j) * W + wi0, SEEK_SET);
            if (std::fread(row.data(), 4, size_t(ww), fd) != size_t(ww) || std::fread(&cv[size_t(j) * ww], 1, size_t(ww), fc) != size_t(ww))
                return std::fprintf(stderr, "vbtpatch: short read at row %d\n", wj0 + j), 1;
            for (int i = 0; i < ww; ++i) hv[size_t(j) * ww + i] = (row[size_t(i)] - th.datum) * 10.0f;
        }
        // each level's window (its samples [wi0 >> d, wi1 >> d)), made as vbtiles makes it
        std::vector<std::vector<float>> LH(kLevels);
        std::vector<std::vector<uint8_t>> LC(kLevels);
        LH[0] = std::move(hv), LC[0] = std::move(cv);
        for (int d = 1; d < kLevels; ++d) {
            const int pw = ww >> (d - 1), nw = ww >> d, nh = wh >> d;
            LH[d].resize(size_t(nw) * nh), LC[d].resize(size_t(nw) * nh);
            const std::vector<float> &a = LH[d - 1];
            const std::vector<uint8_t> &c = LC[d - 1];
            for (int j = 0; j < nh; ++j)
                for (int i = 0; i < nw; ++i) {
                    const size_t p00 = size_t(2 * j) * pw + 2 * i, p01 = p00 + 1, p10 = p00 + pw, p11 = p10 + 1;
                    const float h4[4] = {a[p00], a[p01], a[p10], a[p11]};
                    const uint8_t c4[4] = {c[p00], c[p01], c[p10], c[p11]};
                    tileReduce4(h4, c4, &LH[d][size_t(j) * nw + i], &LC[d][size_t(j) * nw + i]);
                }
        }
        for (int d = 0; d < kLevels; ++d) {
            const int s0 = I0 >> d, s1 = (I0 + N - 1) >> d, r0 = J0 >> d, r1 = (J0 + N - 1) >> d;   // samples touched, inclusive
            const int nw = ww >> d;
            for (int ty = r0 / kTile; ty <= r1 / kTile; ++ty)
                for (int tx = s0 / kTile; tx <= s1 / kTile; ++tx) {
                    const uint64_t r = first[d] + uint64_t(ty) * ltx[d] + tx;
                    auto it = rawOf.find(r);
                    if (it == rawOf.end()) {
                        std::vector<uint8_t> raw(kRecord), blob(size_t(off[r + 1] - off[r]));
                        _fseeki64(fo, int64_t(off[r]), SEEK_SET);
                        if (std::fread(blob.data(), 1, blob.size(), fo) != blob.size() || !tpUnpack(blob.data(), blob.size(), raw.data(), raw.size(), codec))
                            return std::fprintf(stderr, "vbtpatch: cannot read record %llu\n", (unsigned long long)r), 1;
                        it = rawOf.emplace(r, std::move(raw)).first;
                    }
                    uint16_t *hp = reinterpret_cast<uint16_t *>(it->second.data());
                    uint8_t *cp = it->second.data() + size_t(kTile) * kTile * 2;
                    for (int j = 0; j < kTile; ++j) {
                        const int sy = ty * kTile + j;
                        if (sy < r0 || sy > r1) continue;
                        for (int i = 0; i < kTile; ++i) {
                            const int sx = tx * kTile + i;
                            if (sx < s0 || sx > s1) continue;
                            const size_t q = size_t(sy - (wj0 >> d)) * nw + size_t(sx - (wi0 >> d));
                            const uint16_t nh = uint16_t(std::clamp(std::lround(LH[d][q]), 0L, 65535L));
                            ++touched[d], differ[d] += (hp[size_t(j) * kTile + i] != nh || cp[size_t(j) * kTile + i] != LC[d][q]) ? 1 : 0;
                            hp[size_t(j) * kTile + i] = nh;
                            cp[size_t(j) * kTile + i] = LC[d][q];
                        }
                    }
                }
        }
    }
    std::fclose(fd), std::fclose(fc);
    for (int d = 0; d < kLevels; ++d)
        std::printf("  level %d: %lld samples made again, %lld of them changed\n", d, touched[d], differ[d]);
    std::vector<std::vector<uint8_t>> fresh(static_cast<size_t>(nrec));
    std::vector<uint8_t> isNew(size_t(nrec), 0);
    int made = 0;
    for (auto &kv : rawOf) {
        if (!tpPack(kv.second.data(), kv.second.size(), &fresh[size_t(kv.first)], codec)) return std::fprintf(stderr, "vbtpatch: the codec refused a tile\n"), 1;
        isNew[size_t(kv.first)] = 1, ++made;
        std::vector<uint8_t>().swap(kv.second);
    }
    const int I0 = sq[0][0], J0 = sq[0][1], N = int(sq.size());
    // THE NEW FILE: header, table, every blob in record order (blob r ends where r + 1 starts)
    FILE *o = std::fopen(outPath.c_str(), "wb");
    if (!o) return std::fprintf(stderr, "vbtpatch: cannot write %s\n", outPath.c_str()), 1;
    std::fwrite(&th, sizeof th, 1, o);
    std::fwrite(&nrec, 8, 1, o);
    std::vector<uint64_t> noff(size_t(nrec) + 1);
    std::fwrite(noff.data(), 8, noff.size(), o);
    uint64_t at = sizeof th + 8 + noff.size() * 8;
    std::vector<uint8_t> buf(64u << 20);
    uint64_t r = 0;
    while (r < nrec) {
        if (isNew[size_t(r)]) {
            noff[size_t(r)] = at;
            std::fwrite(fresh[size_t(r)].data(), 1, fresh[size_t(r)].size(), o);
            at += fresh[size_t(r)].size();
            ++r;
            continue;
        }
        uint64_t e = r;   // a run of old records: one copy
        while (e < nrec && !isNew[size_t(e)]) ++e;
        const uint64_t a = off[size_t(r)], b = off[size_t(e)];
        for (uint64_t q = r; q < e; ++q) noff[size_t(q)] = at + (off[size_t(q)] - a);
        _fseeki64(fo, int64_t(a), SEEK_SET);
        for (uint64_t left = b - a; left > 0;) {
            const size_t n = size_t(std::min<uint64_t>(left, buf.size()));
            if (std::fread(buf.data(), 1, n, fo) != n) return std::fprintf(stderr, "vbtpatch: short copy\n"), 1;
            std::fwrite(buf.data(), 1, n, o);
            left -= n;
        }
        at += b - a;
        r = e;
    }
    noff[size_t(nrec)] = at;
    _fseeki64(o, int64_t(sizeof th) + 8, SEEK_SET);
    std::fwrite(noff.data(), 8, noff.size(), o);
    const bool okW = std::fclose(o) == 0;
    std::fclose(fo);
    if (!okW) return std::fprintf(stderr, "vbtpatch: write failed\n"), 1;
    std::printf("vbtpatch: %s -- first square %d %d, %d square(s), %d of %llu tiles made again, the rest copied, %.1f GB, in %.0f s\n", outPath.c_str(),
                I0, J0, N, made, (unsigned long long)nrec, at / 1073741824.0,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return 0;
}
