// swiss2raw.cpp -- a block of swisstopo tiles into the engine's .vbdem/.vbcov,
// plus the lidar's own trees (.vbtrees).
//
//   g++ -std=c++20 -O2 tools/swiss2raw.cpp -o tools/swiss2raw.exe -lz
//   tools/swiss2raw.exe ALTI_DIR IMG_DIR LAS_DIR E0 E1 N0 N1 OUT_PREFIX
//
// E0..E1, N0..N1 are LV95 KILOMETRE indices (2633 2637 1156 1160 is a 4 x 4 km
// block of the Lauterbrunnen valley). Inputs, as tools/swissfetch.py and
// tools/swissimg.py leave them:
//
//   ALTI_DIR  swissALTI3D 0.5 m GeoTIFFs -- float32, LZW, 128 px tiles, 2000^2
//   IMG_DIR   E-N.rgb, SWISSIMAGE 10 cm averaged to 0.5 m (2000^2 RGB)
//   LAS_DIR   swissSURFACE3D *.las.zip -- LAS 1.2 format 1, streamed through
//             zlib straight out of the zip, never unpacked to disk
//
// THE GRID IS THE DATA'S OWN. The tiles are 1 km squares on one 0.5 m lattice
// in LV95 metres, so the mosaic is a copy with no resampling; the .vbdem header
// carries the WGS84 of its north-west corner and a linearised degree step only
// so anything that asks for a latitude gets a sane one. Everything the engine
// does with the grid is in metres (metresPerSampleX/Y = 0.5).
//
// WHAT THE COVER IS BUILT FROM:
//   Forest  the LIDAR: vegetation returns (class 3) standing >= 3 m over the
//           bare ground, closed over one cell -- the photograph cannot tell a
//           spruce's shadow from the spruce, the laser can.
//   Water   class 9 returns.
//   Snow    bright and colourless in the photograph.
//   Rock    steeper than 50 degrees, or grey and not green in the photograph.
//   Meadow  the rest.
// The colour nibble is the nearest of ten k-means colours of the Rock/Snow
// cells -- the same ten-entry ramp every .vbcov carries (CoverField::kRamp).
//
// AND THE TREES: local maxima of the canopy height model, one per crown, with
// the crown radius estimated from the drop to half height around the top.
// Written as OUT.vbtrees -- "VBTREE1\0", int32 count, then per tree float
// x, z (metres east / south of the grid's NW corner), height m, crown radius m.
#include <algorithm>
#include <array>
#include <cctype>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <zlib.h>

namespace fs = std::filesystem;

namespace {

constexpr double kPost = 0.5;          // metres a sample
constexpr int kTilePx = 2000;          // samples a 1 km tile

// -- LZW (TIFF flavour), from the earth tools -------------------------------
bool lzw(const uint8_t *in, size_t n, uint8_t *out, size_t outN) {
    static thread_local std::vector<uint16_t> prefix(4096);
    static thread_local std::vector<uint8_t> suffix(4096), first(4096);
    static thread_local std::vector<uint8_t> stack(4096);
    for (int i = 0; i < 256; ++i) { prefix[i] = 0xFFFF; suffix[i] = uint8_t(i); first[i] = uint8_t(i); }
    int next = 258, width = 9, prev = -1;
    size_t pos = 0, o = 0;
    const size_t nbits = n * 8;
    while (pos + size_t(width) <= nbits) {
        const size_t byte = pos >> 3;
        const int bit = int(pos & 7);
        uint32_t chunk = 0;
        for (int k = 0; k < 3; ++k) chunk = (chunk << 8) | (byte + size_t(k) < n ? in[byte + size_t(k)] : 0);
        const int code = int((chunk >> (24 - bit - width)) & ((1u << width) - 1));
        pos += size_t(width);
        if (code == 256) { next = 258; width = 9; prev = -1; continue; }
        if (code == 257) break;
        uint8_t firstByte;
        if (code < next) firstByte = first[size_t(code)];
        else if (prev >= 0) firstByte = first[size_t(prev)];
        else return false;
        if (prev >= 0 && next < 4096) {
            prefix[size_t(next)] = uint16_t(prev);
            suffix[size_t(next)] = firstByte;
            first[size_t(next)] = first[size_t(prev)];
            ++next;
        }
        int sp = 0;
        for (int k = code;;) {
            stack[size_t(sp++)] = suffix[size_t(k)];
            if (k < 256) break;
            k = prefix[size_t(k)];
        }
        while (sp > 0 && o < outN) out[o++] = stack[size_t(--sp)];
        prev = code;
        if (next + 1 >= (1 << width) && width < 12) ++width;
    }
    return o == outN;
}

std::vector<uint8_t> slurp(const fs::path &p) {
    FILE *f = std::fopen(p.string().c_str(), "rb");
    if (!f) return {};
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> d(static_cast<size_t>(n));
    const size_t got = std::fread(d.data(), 1, d.size(), f);
    std::fclose(f);
    if (got != d.size()) d.clear();
    return d;
}

// One swissALTI3D tile into its 2000^2 slot of the mosaic.
bool readAlti(const fs::path &p, float *dst, size_t stride) {
    const std::vector<uint8_t> d = slurp(p);
    if (d.size() < 16 || d[0] != 'I') return false;
    auto u16 = [&](size_t o) { uint16_t v; std::memcpy(&v, &d[o], 2); return v; };
    auto u32 = [&](size_t o) { uint32_t v; std::memcpy(&v, &d[o], 4); return v; };
    const size_t ifd = u32(4);
    const int n = u16(ifd);
    int W = 0, H = 0, tw = 0, th = 0, comp = 0, pred = 1, bits = 0, nTiles = 0;
    size_t offAt = 0, cntAt = 0;
    for (int k = 0; k < n; ++k) {
        const size_t e = ifd + 2 + 12 * size_t(k);
        const int tag = u16(e), typ = u16(e + 2);
        const uint32_t cnt = u32(e + 4);
        const uint32_t val = (typ == 3) ? u16(e + 8) : u32(e + 8);
        switch (tag) {
            case 256: W = int(val); break;
            case 257: H = int(val); break;
            case 258: bits = int(val); break;
            case 259: comp = int(val); break;
            case 317: pred = int(val); break;
            case 322: tw = int(val); break;
            case 323: th = int(val); break;
            case 324: offAt = cnt > 1 ? val : e + 8; nTiles = int(cnt); break;
            case 325: cntAt = cnt > 1 ? val : e + 8; break;
            default: break;
        }
    }
    if (W != kTilePx || H != kTilePx || comp != 5 || pred != 1 || bits != 32 || tw <= 0) {
        std::fprintf(stderr, "%s: want 2000^2 float32 LZW tiled (got %dx%d comp %d pred %d bits %d)\n",
                     p.string().c_str(), W, H, comp, pred, bits);
        return false;
    }
    const int across = (W + tw - 1) / tw;
    std::vector<uint8_t> tile(size_t(tw) * size_t(th) * 4);
    for (int t = 0; t < nTiles; ++t) {
        const uint32_t o = u32(offAt + 4 * size_t(t)), c = u32(cntAt + 4 * size_t(t));
        if (!lzw(&d[o], c, tile.data(), tile.size())) { std::fprintf(stderr, "%s: LZW tile %d\n", p.string().c_str(), t); return false; }
        const int tx = (t % across) * tw, ty = (t / across) * th;
        for (int r = 0; r < th && ty + r < H; ++r)
            for (int q = 0; q < tw && tx + q < W; ++q) {
                float v;
                std::memcpy(&v, &tile[(size_t(r) * size_t(tw) + size_t(q)) * 4], 4);
                dst[size_t(ty + r) * stride + size_t(tx + q)] = v;
            }
    }
    return true;
}

// -- THE POINT CLOUD, STRAIGHT OUT OF THE ZIP ------------------------------
struct Raster {
    int W = 0, H = 0;
    double e0 = 0, n1 = 0;                 // metres: west edge, north edge
    std::vector<float> vegTop;             // highest vegetation return, -inf none
    std::vector<uint8_t> water;            // class-9 returns (saturating)
    std::vector<uint8_t> building;
};

template <class F>
bool streamZipEntry(const fs::path &p, F &&sink) {
    FILE *f = std::fopen(p.string().c_str(), "rb");
    if (!f) return false;
    uint8_t lh[30];
    if (std::fread(lh, 1, 30, f) != 30 || lh[0] != 'P' || lh[1] != 'K' || lh[2] != 3 || lh[3] != 4) { std::fclose(f); return false; }
    uint16_t method, nlen, xlen;
    std::memcpy(&method, lh + 8, 2);
    std::memcpy(&nlen, lh + 26, 2);
    std::memcpy(&xlen, lh + 28, 2);
    std::fseek(f, long(nlen) + long(xlen), SEEK_CUR);
    std::vector<uint8_t> in(1 << 20), out(1 << 22);
    if (method == 0) {
        for (size_t got; (got = std::fread(in.data(), 1, in.size(), f)) > 0;) sink(in.data(), got);
        std::fclose(f);
        return true;
    }
    if (method != 8) { std::fclose(f); return false; }
    z_stream zs{};
    if (inflateInit2(&zs, -15) != Z_OK) { std::fclose(f); return false; }
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        zs.avail_in = unsigned(std::fread(in.data(), 1, in.size(), f));
        if (zs.avail_in == 0) break;
        zs.next_in = in.data();
        while (zs.avail_in > 0 && rc != Z_STREAM_END) {
            zs.next_out = out.data();
            zs.avail_out = unsigned(out.size());
            rc = inflate(&zs, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END) { inflateEnd(&zs); std::fclose(f); return false; }
            sink(out.data(), out.size() - zs.avail_out);
        }
    }
    inflateEnd(&zs);
    std::fclose(f);
    return rc == Z_STREAM_END;
}

struct LasStats { long points = 0, ground = 0, veg = 0, water = 0, building = 0, outside = 0; };

bool readLas(const fs::path &p, Raster &R, LasStats &st) {
    std::vector<uint8_t> hdr;
    uint32_t dataOff = 0;
    uint16_t recLen = 0;
    double sc[3] = {0, 0, 0}, of[3] = {0, 0, 0};
    std::vector<uint8_t> carry;
    size_t consumed = 0;   // bytes of the file seen so far
    bool bad = false;
    auto sink = [&](const uint8_t *d, size_t n) {
        size_t i = 0;
        // The header, then skip to the point data.
        while (hdr.size() < 227 && i < n) hdr.push_back(d[i++]), ++consumed;
        if (hdr.size() == 227 && recLen == 0) {
            if (std::memcmp(hdr.data(), "LASF", 4) != 0) { bad = true; return; }
            std::memcpy(&dataOff, &hdr[96], 4);
            const uint8_t fmt = hdr[104] & 0x3F;
            std::memcpy(&recLen, &hdr[105], 2);
            std::memcpy(sc, &hdr[131], 24);
            std::memcpy(of, &hdr[155], 24);
            if (fmt > 5) { bad = true; return; }   // class byte position below is for formats 0-5
        }
        if (recLen == 0) return;
        while (consumed < dataOff && i < n) ++i, ++consumed;
        // Points, possibly straddling the chunk boundary.
        auto point = [&](const uint8_t *r) {
            int32_t X, Y, Z;
            std::memcpy(&X, r, 4);
            std::memcpy(&Y, r + 4, 4);
            std::memcpy(&Z, r + 8, 4);
            const double x = X * sc[0] + of[0], y = Y * sc[1] + of[1], z = Z * sc[2] + of[2];
            const int cls = r[15] & 31;
            ++st.points;
            const int ci = int(std::floor((x - R.e0) / kPost)), cj = int(std::floor((R.n1 - y) / kPost));
            if (ci < 0 || cj < 0 || ci >= R.W || cj >= R.H) { ++st.outside; return; }
            const size_t k = size_t(cj) * size_t(R.W) + size_t(ci);
            if (cls == 2) ++st.ground;
            else if (cls >= 3 && cls <= 5) { ++st.veg; if (float(z) > R.vegTop[k]) R.vegTop[k] = float(z); }
            else if (cls == 9) { ++st.water; if (R.water[k] < 255) ++R.water[k]; }
            else if (cls == 6) { ++st.building; R.building[k] = 1; }
        };
        if (!carry.empty()) {
            const size_t need = std::min(size_t(recLen) - carry.size(), n - i);
            carry.insert(carry.end(), d + i, d + i + need);
            i += need;
            consumed += need;
            if (carry.size() == recLen) { point(carry.data()); carry.clear(); }
        }
        while (i + recLen <= n) { point(d + i); i += recLen; consumed += recLen; }
        if (i < n) { carry.assign(d + i, d + n); consumed += n - i; }
    };
    const bool ok = streamZipEntry(p, sink);
    return ok && !bad;
}

// -- LV95 <-> WGS84, swisstopo's approximate formulas (~1 m) ----------------
void lv95ToWgs(double E, double N, double *lon, double *lat) {
    const double y = (E - 2600000.0) / 1e6, x = (N - 1200000.0) / 1e6;
    const double l = 2.6779094 + 4.728982 * y + 0.791484 * y * x + 0.1306 * y * x * x - 0.0436 * y * y * y;
    const double p = 16.9023892 + 3.238272 * x - 0.270978 * y * y - 0.002528 * x * x - 0.0447 * y * y * x - 0.0140 * x * x * x;
    *lon = l * 100.0 / 36.0;
    *lat = p * 100.0 / 36.0;
}
void wgsToLv95(double lat, double lon, double *E, double *N) {
    const double p = (lat * 3600.0 - 169028.66) / 10000.0, l = (lon * 3600.0 - 26782.5) / 10000.0;
    *E = 2600072.37 + 211455.93 * l - 10938.51 * l * p - 0.36 * l * p * p - 44.54 * l * l * l;
    *N = 1200147.07 + 308807.95 * p + 3745.25 * l * l + 76.63 * p * p - 194.56 * l * l * p + 119.79 * p * p * p;
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 9) {
        std::fprintf(stderr, "usage: swiss2raw ALTI_DIR IMG_DIR LAS_DIR E0 E1 N0 N1 OUT_PREFIX\n");
        return 2;
    }
    const fs::path altiDir = argv[1], imgDir = argv[2], lasDir = argv[3];
    const int E0 = std::atoi(argv[4]), E1 = std::atoi(argv[5]), N0 = std::atoi(argv[6]), N1 = std::atoi(argv[7]);
    const std::string out = argv[8];
    const int W = (E1 - E0) * kTilePx, H = (N1 - N0) * kTilePx;
    const size_t n = size_t(W) * size_t(H);
    std::printf("block    E %d..%d km, N %d..%d km -> %dx%d at %.1f m\n", E0, E1, N0, N1, W, H, kPost);
    auto tileOf = [](const std::string &name, int *e, int *nn) {
        // ..._2633-1156_... : the first "dddd-dddd" field
        for (size_t k = 0; k + 9 <= name.size(); ++k)
            if (std::isdigit((unsigned char)name[k]) && name[k + 4] == '-' && std::sscanf(name.c_str() + k, "%4d-%4d", e, nn) == 2 &&
                *e > 2400 && *nn > 1000)
                return true;
        return false;
    };

    // -- 1. THE GROUND ------------------------------------------------------
    std::vector<float> dem(n, std::nanf(""));
    int altiN = 0;
    for (const auto &de : fs::directory_iterator(altiDir)) {
        int e, nn;
        const std::string name = de.path().filename().string();
        if (de.path().extension() != ".tif" || !tileOf(name, &e, &nn) || e < E0 || e >= E1 || nn < N0 || nn >= N1) continue;
        float *dst = &dem[size_t(N1 - 1 - nn) * kTilePx * size_t(W) + size_t(e - E0) * kTilePx];
        if (!readAlti(de.path(), dst, size_t(W))) return 1;
        ++altiN;
    }
    long holes = 0;
    float lo = 1e9f, hi = -1e9f;
    for (float v : dem) {
        if (!(v > -1000.0f)) { ++holes; continue; }
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    std::printf("ground   %d tiles, %.1f..%.1f m asl, %ld holes\n", altiN, lo, hi, holes);
    if (holes) {   // hold the nearest sample to the left/above: holes only happen at a missing tile
        for (size_t k = 0; k < n; ++k)
            if (!(dem[k] > -1000.0f)) dem[k] = (k % size_t(W)) ? dem[k - 1] : (k >= size_t(W) ? dem[k - size_t(W)] : lo);
    }

    // -- 2. THE PHOTOGRAPH --------------------------------------------------
    std::vector<uint8_t> rgb(n * 3, 0);
    int imgN = 0;
    for (const auto &de : fs::directory_iterator(imgDir)) {
        int e, nn;
        const std::string name = de.path().filename().string();
        if (de.path().extension() != ".rgb" || std::sscanf(name.c_str(), "%d-%d", &e, &nn) != 2 || e < E0 || e >= E1 || nn < N0 || nn >= N1) continue;
        const std::vector<uint8_t> t = slurp(de.path());
        if (t.size() != size_t(kTilePx) * kTilePx * 3) { std::fprintf(stderr, "%s: wrong size\n", name.c_str()); return 1; }
        for (int r = 0; r < kTilePx; ++r)
            std::memcpy(&rgb[((size_t(N1 - 1 - nn) * kTilePx + size_t(r)) * size_t(W) + size_t(e - E0) * kTilePx) * 3],
                        &t[size_t(r) * kTilePx * 3], size_t(kTilePx) * 3);
        ++imgN;
    }
    std::printf("photo    %d tiles\n", imgN);

    // -- 3. THE LIDAR -------------------------------------------------------
    Raster R;
    R.W = W; R.H = H; R.e0 = E0 * 1000.0; R.n1 = N1 * 1000.0;
    R.vegTop.assign(n, -1e30f);
    R.water.assign(n, 0);
    R.building.assign(n, 0);
    std::vector<fs::path> las;
    for (const auto &de : fs::directory_iterator(lasDir)) {
        int e, nn;
        const std::string name = de.path().filename().string();
        if (name.size() > 8 && name.substr(name.size() - 8) == ".las.zip" && tileOf(name, &e, &nn) && e >= E0 && e < E1 && nn >= N0 && nn < N1)
            las.push_back(de.path());
    }
    std::atomic<size_t> nextLas{0};
    std::mutex mu;
    LasStats total;
    std::vector<std::thread> pool;
    const unsigned nt = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    for (unsigned t = 0; t < nt; ++t)
        pool.emplace_back([&]() {
            for (size_t i = nextLas.fetch_add(1); i < las.size(); i = nextLas.fetch_add(1)) {
                LasStats st;
                // Tiles cover disjoint cells, so threads never write the same one.
                if (!readLas(las[i], R, st)) std::fprintf(stderr, "  %s: FAILED\n", las[i].filename().string().c_str());
                std::lock_guard<std::mutex> g(mu);
                total.points += st.points; total.ground += st.ground; total.veg += st.veg;
                total.water += st.water; total.building += st.building; total.outside += st.outside;
                std::printf("  lidar %s  %.1f M points\n", las[i].filename().string().c_str(), st.points / 1e6);
                std::fflush(stdout);
            }
        });
    for (auto &t : pool) t.join();
    std::printf("lidar    %zu tiles, %.1f M points: ground %.1f%%, vegetation %.1f%%, water %.2f%%, building %.2f%%\n",
                las.size(), total.points / 1e6, 100.0 * total.ground / std::max(1L, total.points),
                100.0 * total.veg / std::max(1L, total.points), 100.0 * total.water / std::max(1L, total.points),
                100.0 * total.building / std::max(1L, total.points));

    // -- 4. CANOPY HEIGHT ----------------------------------------------------
    std::vector<float> chm(n, 0.0f);
    for (size_t k = 0; k < n; ++k)
        if (R.vegTop[k] > -1e29f) {
            // NOTHING GROWS 60 m TALL HERE (Switzerland's tallest spruces are
            // ~55 m). Past that it is a shrub on a cliff FACE measured against
            // the bare ground at the wall's foot -- the first run found
            // "trees" of 341 m. Those cells are rock with plants on, not wood.
            const float h = R.vegTop[k] - dem[k];
            chm[k] = (h > 60.0f) ? 0.0f : std::max(0.0f, h);
        }
    // Fill single-cell gaps in the canopy (15 returns a square metre is under
    // four a cell, so a crown is speckled with cells no pulse happened to hit).
    std::vector<float> chmF = chm;
    for (int j = 1; j < H - 1; ++j)
        for (int i = 1; i < W - 1; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            if (chm[k] > 0.0f) continue;
            float s = 0.0f;
            int c = 0;
            for (int b = -1; b <= 1; ++b)
                for (int a = -1; a <= 1; ++a) {
                    const float v = chm[k + size_t(b) * size_t(W) + size_t(a)];
                    if (v > 0.0f) { s += v; ++c; }
                }
            if (c >= 5) chmF[k] = s / float(c);
        }
    chm.swap(chmF);

    // -- 5. CLASSES ---------------------------------------------------------
    enum : uint8_t { Unknown = 0, Forest = 1, Meadow = 2, Rock = 3, Snow = 4, Water = 5 };
    std::vector<uint8_t> cls(n, Meadow);
    long cnt[6] = {0};
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            const int r = rgb[k * 3], g = rgb[k * 3 + 1], b = rgb[k * 3 + 2];
            const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
            const float dx = (i + 1 < W ? dem[k + 1] : dem[k]) - (i > 0 ? dem[k - 1] : dem[k]);
            const float dz = (j + 1 < H ? dem[k + size_t(W)] : dem[k]) - (j > 0 ? dem[k - size_t(W)] : dem[k]);
            const float grade = std::sqrt(dx * dx + dz * dz) / float(2.0 * kPost);   // rise over run
            uint8_t c = Meadow;
            if (R.water[k] >= 2) c = Water;
            else if (chm[k] >= 3.0f) c = Forest;
            else if (mn > 185 && mx - mn < 30) c = Snow;
            else if (grade > 1.19f) c = Rock;                                         // > 50 degrees
            else if (mx - mn < 22 && !(g > r + 3 && g >= b) && mx > 70) c = Rock;     // grey, not green
            cls[k] = c;
            ++cnt[c];
        }
    std::printf("cover    forest %.1f%%  meadow %.1f%%  rock %.1f%%  snow %.1f%%  water %.2f%%\n",
                100.0 * cnt[Forest] / double(n), 100.0 * cnt[Meadow] / double(n), 100.0 * cnt[Rock] / double(n),
                100.0 * cnt[Snow] / double(n), 100.0 * cnt[Water] / double(n));

    // -- 6. THE RAMP: ten k-means colours of the bare ground ----------------
    constexpr int K = 10;
    std::vector<std::array<float, 3>> samp;
    for (size_t k = 0; k < n; k += 13)
        if (cls[k] == Rock || cls[k] == Snow) samp.push_back({float(rgb[k * 3]), float(rgb[k * 3 + 1]), float(rgb[k * 3 + 2])});
    if (samp.size() < size_t(K)) samp.push_back({128, 128, 128});
    std::sort(samp.begin(), samp.end(), [](const auto &a, const auto &b) { return a[0] + a[1] + a[2] < b[0] + b[1] + b[2]; });
    float cen[K][3];
    for (int c = 0; c < K; ++c) {
        const auto &s = samp[std::min(samp.size() - 1, (size_t(c) * 2 + 1) * samp.size() / (2 * K))];
        cen[c][0] = s[0]; cen[c][1] = s[1]; cen[c][2] = s[2];
    }
    std::vector<long> members(K, 0);
    for (int it = 0; it < 12; ++it) {
        double acc[K][3] = {};
        std::fill(members.begin(), members.end(), 0);
        for (const auto &s : samp) {
            int best = 0;
            float bd = 1e30f;
            for (int c = 0; c < K; ++c) {
                const float d = (s[0] - cen[c][0]) * (s[0] - cen[c][0]) + (s[1] - cen[c][1]) * (s[1] - cen[c][1]) + (s[2] - cen[c][2]) * (s[2] - cen[c][2]);
                if (d < bd) { bd = d; best = c; }
            }
            for (int q = 0; q < 3; ++q) acc[best][q] += s[size_t(q)];
            ++members[size_t(best)];
        }
        for (int c = 0; c < K; ++c)
            if (members[size_t(c)])
                for (int q = 0; q < 3; ++q) cen[c][q] = float(acc[c][q] / double(members[size_t(c)]));
    }
    int order[K];
    for (int c = 0; c < K; ++c) order[c] = c;
    std::sort(order, order + K, [&](int a, int b) { return members[size_t(a)] > members[size_t(b)]; });   // most common first
    uint8_t ramp[K * 3];
    std::printf("ramp    ");
    for (int c = 0; c < K; ++c) {
        for (int q = 0; q < 3; ++q) ramp[c * 3 + q] = uint8_t(std::lround(cen[order[c]][q]));
        std::printf(" #%02x%02x%02x", ramp[c * 3], ramp[c * 3 + 1], ramp[c * 3 + 2]);
    }
    std::printf("\n");
    std::vector<uint8_t> cov(n);
    for (size_t k = 0; k < n; ++k) {
        int best = 0;
        int bd = 1 << 30;
        for (int c = 0; c < K; ++c) {
            const int dr = rgb[k * 3] - ramp[c * 3], dg = rgb[k * 3 + 1] - ramp[c * 3 + 1], db = rgb[k * 3 + 2] - ramp[c * 3 + 2];
            const int d = dr * dr + dg * dg + db * db;
            if (d < bd) { bd = d; best = c; }
        }
        cov[k] = uint8_t((cls[k] << 4) | best);
    }

    // -- 7. DISTANCE TO SHORE, as tools/naip2cov.py bakes it ----------------
    std::vector<int> dist(n);
    const int INF = 1 << 30;
    for (size_t k = 0; k < n; ++k) dist[k] = (cls[k] == Water) ? INF : 0;
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            if (!dist[k]) continue;
            int best = dist[k];
            if (i) best = std::min(best, dist[k - 1] + 10);
            if (j) {
                best = std::min(best, dist[k - size_t(W)] + 10);
                if (i) best = std::min(best, dist[k - size_t(W) - 1] + 14);
                if (i < W - 1) best = std::min(best, dist[k - size_t(W) + 1] + 14);
            }
            dist[k] = best;
        }
    for (int j = H - 1; j >= 0; --j)
        for (int i = W - 1; i >= 0; --i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            if (!dist[k]) continue;
            int best = dist[k];
            if (i < W - 1) best = std::min(best, dist[k + 1] + 10);
            if (j < H - 1) {
                best = std::min(best, dist[k + size_t(W)] + 10);
                if (i) best = std::min(best, dist[k + size_t(W) - 1] + 14);
                if (i < W - 1) best = std::min(best, dist[k + size_t(W) + 1] + 14);
            }
            dist[k] = best;
        }
    std::vector<uint8_t> shore(n);
    for (size_t k = 0; k < n; ++k) {
        const int d = dist[k] >= INF ? 2550 : dist[k];
        shore[k] = uint8_t(std::min(255, int(d * kPost / 10.0)));
    }

    // -- 8. THE HEADERS -----------------------------------------------------
    double lon0, lat0, lonE, latS;
    lv95ToWgs(E0 * 1000.0, N1 * 1000.0, &lon0, &lat0);
    lv95ToWgs(E1 * 1000.0, N0 * 1000.0, &lonE, &latS);
    const double slon = (lonE - lon0) / W, slat = (lat0 - latS) / H;
    {
        #pragma pack(push, 1)
        struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; float minM, maxM; int32_t pad[8]; } hd{};
        #pragma pack(pop)
        std::memcpy(hd.magic, "VBDEM01", 8);
        hd.w = W; hd.h = H; hd.olon = lon0; hd.olat = lat0; hd.slon = slon; hd.slat = slat;
        hd.mx = kPost; hd.my = kPost; hd.minM = lo; hd.maxM = hi;
        FILE *f = std::fopen((out + ".vbdem").c_str(), "wb");
        if (!f) return 1;
        std::fwrite(&hd, sizeof hd, 1, f);
        std::fwrite(dem.data(), 4, n, f);
        std::fclose(f);
    }
    {
        #pragma pack(push, 1)
        struct { char magic[8]; int32_t w, h; double olon, olat, slon, slat, mx, my; int32_t rampCount; uint8_t ramp[K * 3]; int32_t pad[28]; } hd{};
        #pragma pack(pop)
        std::memcpy(hd.magic, "VBCOV03", 8);
        hd.w = W; hd.h = H; hd.olon = lon0; hd.olat = lat0; hd.slon = slon; hd.slat = slat;
        hd.mx = kPost; hd.my = kPost; hd.rampCount = K;
        std::memcpy(hd.ramp, ramp, sizeof ramp);
        FILE *f = std::fopen((out + ".vbcov").c_str(), "wb");
        if (!f) return 1;
        std::fwrite(&hd, sizeof hd, 1, f);
        std::fwrite(cov.data(), 1, n, f);
        std::fwrite(shore.data(), 1, n, f);
        std::fclose(f);
    }

    // -- 9. THE TREES: one per crown ---------------------------------------
    // A top is the highest cell within a radius that grows with the tree
    // (0.12 x height + 1 m, a conifer's crown), at least 3 m tall.
    struct Tree { float x, z, h, r; };
    std::vector<Tree> trees;
    for (int j = 2; j < H - 2; ++j)
        for (int i = 2; i < W - 2; ++i) {
            const size_t k = size_t(j) * size_t(W) + size_t(i);
            const float h = chm[k];
            if (h < 3.0f) continue;
            const int rad = std::max(2, int(std::lround((0.12f * h + 1.0f) / kPost)));
            bool top = true;
            for (int b = -rad; b <= rad && top; ++b)
                for (int a = -rad; a <= rad; ++a) {
                    if (!a && !b) continue;
                    if (a * a + b * b > rad * rad) continue;
                    const int u = i + a, v = j + b;
                    if (u < 0 || v < 0 || u >= W || v >= H) continue;
                    const float o = chm[size_t(v) * size_t(W) + size_t(u)];
                    if (o > h || (o == h && (b < 0 || (b == 0 && a < 0)))) { top = false; break; }
                }
            if (!top) continue;
            // Crown radius: mean distance, over 8 rays, to where the canopy drops below half the top.
            float rs = 0.0f;
            for (int d = 0; d < 8; ++d) {
                const float ax = std::cos(d * 0.785398f), az = std::sin(d * 0.785398f);
                float r = 0.0f;
                for (int s = 1; s < 40; ++s) {
                    const int u = i + int(std::lround(ax * s)), v = j + int(std::lround(az * s));
                    if (u < 0 || v < 0 || u >= W || v >= H) break;
                    if (chm[size_t(v) * size_t(W) + size_t(u)] < 0.5f * h) break;
                    r = float(s) * float(kPost);
                }
                rs += r;
            }
            trees.push_back({float((i + 0.5) * kPost), float((j + 0.5) * kPost), h, std::max(0.5f, rs / 8.0f)});
        }
    {
        FILE *f = std::fopen((out + ".vbtrees").c_str(), "wb");
        if (!f) return 1;
        std::fwrite("VBTREE1", 8, 1, f);
        const int32_t c = int32_t(trees.size());
        std::fwrite(&c, 4, 1, f);
        std::fwrite(trees.data(), sizeof(Tree), trees.size(), f);
        std::fclose(f);
    }
    double hs = 0, hmax = 0;
    for (const Tree &t : trees) { hs += t.h; hmax = std::max(hmax, double(t.h)); }
    std::printf("trees    %zu crowns (%.0f a hectare of the block), mean %.1f m, tallest %.1f m\n", trees.size(),
                trees.size() / (double(n) * kPost * kPost / 1e4), trees.empty() ? 0.0 : hs / trees.size(), hmax);

    // -- 10. PLACES TO CHECK BY EYE -----------------------------------------
    struct Place { const char *name; double lat, lon; float real; };
    const Place places[] = {
        {"Lauterbrunnen station", 46.5985, 7.9092, 796.0f},
        {"Stechelberg (valley)", 46.5445, 7.9036, 910.0f},
        {"Muerren station", 46.5594, 7.8927, 1639.0f},
    };
    for (const Place &p : places) {
        double E, N;
        wgsToLv95(p.lat, p.lon, &E, &N);
        const int i = int((E - E0 * 1000.0) / kPost), j = int((N1 * 1000.0 - N) / kPost);
        if (i < 0 || j < 0 || i >= W || j >= H) { std::printf("  %-22s outside the block\n", p.name); continue; }
        const size_t k = size_t(j) * size_t(W) + size_t(i);
        std::printf("  %-22s real ~%5.0f m  map %7.1f m  world x %.0f z %.0f  class %d\n", p.name, p.real, dem[k],
                    (i + 0.5) * kPost - W * kPost * 0.5, (j + 0.5) * kPost - H * kPost * 0.5, cls[k]);
    }
    std::printf("wrote    %s.vbdem / .vbcov / .vbtrees\n", out.c_str());
    return 0;
}
