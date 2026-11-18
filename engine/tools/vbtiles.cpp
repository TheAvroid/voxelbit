// ---------------------------------------------------------------------------
// vbtiles.cpp -- a block's .vbdem + .vbcov -> its .vbtile, STREAMED and PACKED (user 2026-10-23, the 100 km block).
//
//   vbtiles BLOCK.vbdem BLOCK.vbcov OUT.vbtile [--world-datum ASL]
//
// The engine bakes a missing .vbtile itself (DemTiles::bake) -- with the whole 1 m DEM in RAM twice over, ~13 GB for
// 40 km and ~80 GB for 100 km. This makes the same tiles a row at a time (a few hundred MB): every level's rows are
// made from the pairs of the level below as they arrive, a level's tile row goes out as its 256th row is in, each
// tile packed (src/world/tilepack.h) -- VBTILE2, ready to ship, the same numbers DemTiles::bake writes (the same
// float arithmetic, in the same order).
//
// --world-datum ASL: what world y 0 would be, in metres above sea level -- kept in the header ("WDT1") ONLY: the engine
// does NOT read it (2026-10-23: the walk, the digs and the saved edits all take world y as the ground's voxels above
// the datum, ClipGround::topVox, with no offset -- an offset only the drawing honoured would part the two). A block
// with lower ground re-bases world y on its own datum instead; /home adds the difference (kTahoe40DatumAsl).
//
// Build: tools/vbtiles.bat
// ---------------------------------------------------------------------------
#include "world/tilepack.h"
#include "world/tilereduce.h"   // one sample from four: water and land not mixed (2026-11-17)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace v2;

namespace {

constexpr int kTile = 256, kLevels = 6;
constexpr float kFloorM = 20.0f;   // ClipGround::kFloorM: the datum this far under the lowest ground

#pragma pack(push, 1)
struct TileHeader {
    char magic[8];
    int32_t levels, tile, w0, h0;
    float datum;
    int32_t rampCount;
    uint8_t ramp[30];
    float worldDatum;   // ASL of world y 0 (wdTag "WDT1"; absent: world y = height above the datum)
    char wdTag[4];
    uint8_t pad[58];
};
#pragma pack(pop)
static_assert(sizeof(TileHeader) == 128, "vbtile header");

struct Level {
    int w = 0, h = 0, tx = 0, ty = 0;
    std::vector<std::vector<float>> rows;     // this tile row's rows so far (<= 256)
    std::vector<std::vector<uint8_t>> covs;
    int next = 0;                             // the next row index this level is given
    std::vector<float> evenH;                 // the row waiting for its pair (for the level above)
    std::vector<uint8_t> evenC;
    bool haveEven = false;
    FILE *f = nullptr;                        // where its blobs go (level 0: the output itself)
    uint64_t base = 0;                        // its blobs' offsets are relative to this in f
    std::vector<uint64_t> off;                // each of its records' blob offset in f
    uint64_t end = 0;
};

Level L[kLevels];
std::atomic<uint64_t> gRaw{0}, gPacked{0};

void emitTileRow(int d) {
    Level &lv = L[d];
    const int ty = (lv.next - 1) / kTile;
    const int nr = int(lv.rows.size());
    std::vector<std::vector<uint8_t>> blobs(size_t(lv.tx));
    std::atomic<int> nextT{0};
    std::vector<std::thread> pool;
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned t = 0; t < nt; ++t)
        pool.emplace_back([&] {
            std::vector<uint8_t> rec(size_t(kTile) * kTile * 3);
            for (int x; (x = nextT.fetch_add(1)) < lv.tx;) {
                uint16_t *hp = reinterpret_cast<uint16_t *>(rec.data());
                uint8_t *cp = rec.data() + size_t(kTile) * kTile * 2;
                for (int j = 0; j < kTile; ++j) {
                    const int r = std::min(nr - 1, j);   // past the level's last row: the last row (DemTiles::bake's clamp)
                    const std::vector<float> &hr = lv.rows[size_t(r)];
                    const std::vector<uint8_t> &cr = lv.covs[size_t(r)];
                    for (int i = 0; i < kTile; ++i) {
                        const int sx = std::min(lv.w - 1, x * kTile + i);
                        hp[size_t(j) * kTile + i] = uint16_t(std::clamp(std::lround(hr[size_t(sx)]), 0L, 65535L));
                        cp[size_t(j) * kTile + i] = cr[size_t(sx)];
                    }
                }
                if (!tpPack(rec.data(), rec.size(), &blobs[size_t(x)])) {
                    std::fprintf(stderr, "vbtiles: the codec refused a tile\n");
                    std::exit(1);
                }
            }
        });
    for (auto &t : pool) t.join();
    for (int x = 0; x < lv.tx; ++x) {
        lv.off[size_t(ty) * lv.tx + x] = lv.end;
        std::fwrite(blobs[size_t(x)].data(), 1, blobs[size_t(x)].size(), lv.f);
        lv.end += blobs[size_t(x)].size();
        gRaw += uint64_t(kTile) * kTile * 3;
        gPacked += blobs[size_t(x)].size();
    }
    lv.rows.clear(), lv.covs.clear();
}

void push(int d, std::vector<float> &&h, std::vector<uint8_t> &&c);

// the pair (even row a, odd row b) -> level d + 1's row, DemTiles::bake's rule (b == a: a level's odd last row)
// ...WATER AND LAND NOT MIXED (world/tilereduce.h, 2026-11-17 -- the flat sheets of water at Diablo Dam): was the plain
// 2 x 2 average with the top-left sample's cover
void pairUp(int d, const std::vector<float> &a, const std::vector<uint8_t> &ac, const std::vector<float> &b,
            const std::vector<uint8_t> &bc) {
    if (d + 1 >= kLevels) return;
    const Level &lv = L[d];
    const int nw = (lv.w + 1) / 2;
    std::vector<float> nh(static_cast<size_t>(nw));
    std::vector<uint8_t> nc(static_cast<size_t>(nw));
    for (int i = 0; i < nw; ++i) {
        const int x0 = 2 * i, x1 = std::min(lv.w - 1, x0 + 1);
        const float h4[4] = {a[size_t(x0)], a[size_t(x1)], b[size_t(x0)], b[size_t(x1)]};
        const uint8_t c4[4] = {ac[size_t(x0)], ac[size_t(x1)], bc[size_t(x0)], bc[size_t(x1)]};
        v2::tileReduce4(h4, c4, &nh[size_t(i)], &nc[size_t(i)]);
    }
    push(d + 1, std::move(nh), std::move(nc));
}

void push(int d, std::vector<float> &&h, std::vector<uint8_t> &&c) {
    Level &lv = L[d];
    const int r = lv.next++;
    const bool last = r == lv.h - 1;
    // the level above, from this row's pair
    if (d + 1 < kLevels) {
        if ((r & 1) == 0) {
            if (last) pairUp(d, h, c, h, c);   // an odd height: the last row is its own pair (y1 = min(h - 1, y0 + 1))
            else lv.evenH = h, lv.evenC = c, lv.haveEven = true;
        } else {
            pairUp(d, lv.evenH, lv.evenC, h, c);
            lv.haveEven = false;
        }
    }
    lv.rows.push_back(std::move(h));
    lv.covs.push_back(std::move(c));
    if (int(lv.rows.size()) == kTile || last) emitTileRow(d);
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: vbtiles BLOCK.vbdem BLOCK.vbcov OUT.vbtile [--world-datum ASL]\n");
        return 2;
    }
    const std::string demPath = argv[1], covPath = argv[2], outPath = argv[3];
    bool haveWorld = false, haveAlign = false;
    float worldDatum = 0.0f;
    double alignTo = 0.0;
    for (int i = 4; i + 1 < argc; ++i) {
        if (std::string(argv[i]) == "--world-datum") haveWorld = true, worldDatum = float(std::atof(argv[++i]));
        // --align-datum ASL (2026-10-23, the 60 km block round an unchanged tahoe40): the datum a whole number of 10 cm
        // steps under another block's, so every column the two share rounds to the SAME voxel -- a datum off that
        // lattice moved the 40 km's tops by a step here and there
        else if (std::string(argv[i]) == "--align-datum") haveAlign = true, alignTo = std::atof(argv[++i]);
    }
    const auto t0 = std::chrono::steady_clock::now();
    FILE *fd = std::fopen(demPath.c_str(), "rb"), *fc = std::fopen(covPath.c_str(), "rb");
    if (!fd || !fc) {
        std::fprintf(stderr, "vbtiles: cannot open the .vbdem / .vbcov\n");
        return 1;
    }
#pragma pack(push, 1)
    struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; } dh{};
    struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[30]; int32_t pad[28]; } ch{};
#pragma pack(pop)
    if (std::fread(&dh, sizeof dh, 1, fd) != 1 || std::memcmp(dh.magic, "VBDEM01", 7) != 0 ||
        std::fread(&ch, sizeof ch, 1, fc) != 1 || std::memcmp(ch.magic, "VBCOV03", 7) != 0 || ch.w != dh.w || ch.h != dh.h) {
        std::fprintf(stderr, "vbtiles: not a VBDEM01 + VBCOV03 pair of one size\n");
        return 1;
    }
    const int W = dh.w, H = dh.h;
    // THE DATUM, as DemTiles::bake makes it: the lowest sample less kFloorM (the header's min is the same lowest)
    float lowest = dh.minM;
    float datum = lowest - kFloorM;
    if (haveAlign && double(datum) < alignTo)
        datum = float(alignTo - 0.1 * std::ceil((alignTo - double(datum)) / 0.1 - 1e-9));
    TileHeader th{};
    std::memcpy(th.magic, "VBTILE2", 8);
    th.levels = kLevels, th.tile = kTile, th.w0 = W, th.h0 = H, th.datum = datum;
    th.rampCount = std::min(10, int(ch.rampCount));
    std::memcpy(th.ramp, ch.ramp, sizeof th.ramp);
    if (haveWorld) th.worldDatum = worldDatum, std::memcpy(th.wdTag, "WDT1", 4);

    // the record table: each level's tiles in turn, as the raw file lays them out
    uint64_t nrec = 0;
    uint64_t first[kLevels] = {};
    for (int d = 0; d < kLevels; ++d) {
        Level &lv = L[d];
        lv.w = (W + (1 << d) - 1) >> d, lv.h = (H + (1 << d) - 1) >> d;
        lv.tx = (lv.w + kTile - 1) / kTile, lv.ty = (lv.h + kTile - 1) / kTile;
        lv.off.assign(size_t(lv.tx) * lv.ty, 0);
        first[d] = nrec;
        nrec += uint64_t(lv.tx) * lv.ty;
    }
    FILE *o = std::fopen(outPath.c_str(), "wb");
    if (!o) {
        std::fprintf(stderr, "vbtiles: cannot write %s\n", outPath.c_str());
        return 1;
    }
    std::fwrite(&th, sizeof th, 1, o);
    std::fwrite(&nrec, 8, 1, o);
    std::vector<uint64_t> table(size_t(nrec) + 1, 0);
    std::fwrite(table.data(), 8, table.size(), o);   // (filled in at the end)
    const uint64_t blobs0 = uint64_t(sizeof th) + 8 + table.size() * 8;
    // level 0's blobs straight into the output (they come in record order); the others into their own scratch file,
    // appended in level order at the end -- so every level's records lie in order and blob r ends where r + 1 starts
    L[0].f = o, L[0].end = 0;
    for (int d = 1; d < kLevels; ++d) {
        if (tmpfile_s(&L[d].f) != 0) L[d].f = nullptr;
        if (!L[d].f) {
            std::fprintf(stderr, "vbtiles: no scratch file\n");
            return 1;
        }
    }
    std::vector<float> dr(static_cast<size_t>(W));
    for (int j = 0; j < H; ++j) {
        std::vector<float> h(static_cast<size_t>(W));
        std::vector<uint8_t> c(static_cast<size_t>(W));
        if (std::fread(dr.data(), 4, size_t(W), fd) != size_t(W) ||
            (_fseeki64(fc, int64_t(sizeof ch) + int64_t(j) * W, SEEK_SET), std::fread(c.data(), 1, size_t(W), fc)) != size_t(W)) {
            std::fprintf(stderr, "vbtiles: short read at row %d\n", j);
            return 1;
        }
        for (int i = 0; i < W; ++i) h[size_t(i)] = (dr[size_t(i)] - datum) * 10.0f;
        push(0, std::move(h), std::move(c));
        if ((j & 4095) == 4095 || j == H - 1)
            std::printf("  rows %d / %d -- %.0f MB -> %.0f MB\n", j + 1, H, gRaw / 1048576.0, gPacked / 1048576.0), std::fflush(stdout);
    }
    std::fclose(fd), std::fclose(fc);
    // the levels above, appended in order
    uint64_t at = blobs0 + L[0].end;
    for (int d = 0; d < kLevels; ++d) {
        Level &lv = L[d];
        if (d > 0) {
            lv.base = at;
            std::rewind(lv.f);
            std::vector<uint8_t> buf(1 << 22);
            for (size_t got; (got = std::fread(buf.data(), 1, buf.size(), lv.f)) > 0;) std::fwrite(buf.data(), 1, got, o);
            std::fclose(lv.f);
            at += lv.end;
        } else {
            lv.base = blobs0;
        }
        for (size_t q = 0; q < lv.off.size(); ++q) table[size_t(first[d] + q)] = lv.base + lv.off[q];
    }
    table[size_t(nrec)] = at;
    _fseeki64(o, int64_t(sizeof th) + 8, SEEK_SET);
    std::fwrite(table.data(), 8, table.size(), o);
    std::fclose(o);
    std::printf("vbtiles: %s -- %d x %d, %llu tiles in %d levels, datum %.4f m ASL%s, %.0f MB -> %.0f MB (%.1fx) in %.0f s\n",
                outPath.c_str(), W, H, (unsigned long long)nrec, kLevels, double(datum),
                haveWorld ? (" (world y 0 = " + std::to_string(worldDatum) + " m ASL)").c_str() : "", gRaw / 1048576.0,
                gPacked / 1048576.0, double(gRaw) / double(std::max<uint64_t>(1, gPacked)),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return 0;
}
