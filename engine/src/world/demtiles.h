// ---------------------------------------------------------------------------
// demtiles.h -- THE GROUND'S DATA FROM DISK, IN TILES (user 2026-10-09: "DEM
// tiles from disk or a server. The whole 34 km DEM is read into RAM, about
// 1 GB" -> "really do all of this").
//
// A .vbdem (1 m float heights) and its .vbcov (a class byte a metre) are baked
// ONCE into a .vbtile beside them: 256 x 256-sample tiles, at 1, 2, 4, 8, 16
// and 32 m a sample (each level the 2 x 2 average of the one below), every
// tile a fixed record -- heights as 10 cm steps above the datum (the ground
// columns' own unit) and the cover byte. Fixed records mean a tile is one seek
// and one read here, and one HTTP range request from a server later.
//
// At run time tiles are read as they are asked for and kept in an LRU cache
// of kCacheBytes; a clipmap level reads the DEM level whose sample is no
// coarser than its column, so the 52 km level touches ~170 16 m tiles, not
// the whole 1 m DEM. A job PINS the tiles under its strip first (View) and
// samples them with no lock.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <unordered_set>
#include <thread>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace v2 {

struct DemTiles {
    static constexpr int kTile = 256;          // samples a side
    static constexpr int kLevels = 6;          // 1 .. 32 m a sample
    static constexpr size_t kCacheBytes = 384ull << 20;
    static constexpr size_t kRecord = size_t(kTile) * kTile * 3;   // 2 bytes of height + 1 of cover a sample

    struct Tile {
        std::vector<uint16_t> h;   // 10 cm steps above the datum
        std::vector<uint8_t> c;    // the cover byte: class << 4 | ramp
    };

    // Bake `out` from the .vbdem and .vbcov (the cover may be missing). floorM:
    // how far under the lowest sample the datum goes.
    static bool bake(const std::string &dem, const std::string &cov, const std::string &out, float floorM,
                     std::string *err);
    bool open(const std::string &path, std::string *err);
    // THE MAP CHANGED UNDER A RUNNING GAME (user 2026-11-30: "cant you figure out how we can compile changes to map data
    // live"): a .vbtile baked again from the edited .vbdem / .vbcov to a NEW file (the old one is open) takes this one's
    // place -- the same size and datum or nothing happens; the cache emptied, every tile read again from the new file.
    // A map on disk only (not a streamed one)
    bool reopenLocal(const std::string &path, std::string *err);
    ~DemTiles();

    int w0 = 0, h0 = 0;          // level 0's samples (1 m), the DEM centred on world 0
    // PAST THE DATA'S EDGE the ground eases down to a flat plain at the lowest
    // ground (kEdgeFadeM wide), instead of the edge row repeated for ever -- which
    // extruded every bump on the edge into a ridge, a striped wall seen across a
    // valley (2026-10-09). A continent has no edge; a test strip does.
    static constexpr double kEdgeFadeM = 500.0;
    float plainM = 20.0f;        // metres above the datum: the lowest ground (the bake's floorM)
    static float edgeFade(double wx, double wz, int w0, int h0, float plainM, float h) {
        const double ox = std::max(0.0, std::abs(wx) - 0.5 * w0), oz = std::max(0.0, std::abs(wz) - 0.5 * h0);
        const double d = std::sqrt(ox * ox + oz * oz);
        if (d <= 0.0) return h;
        const double t = std::min(1.0, d / kEdgeFadeM);
        const float s = float(t * t * (3.0 - 2.0 * t));
        return h + (plainM - h) * s;
    }
    float datum = 0.0f;          // ASL of height 0
    uint8_t ramp[30] = {};       // the cover's bare-ground colours
    int rampCount = 0;
    int levelW(int d) const { return (w0 + (1 << d) - 1) >> d; }
    int levelH(int d) const { return (h0 + (1 << d) - 1) >> d; }
    int tilesX(int d) const { return (levelW(d) + kTile - 1) / kTile; }
    int tilesY(int d) const { return (levelH(d) + kTile - 1) / kTile; }

    // One tile, from the cache or the file (locked).
    std::shared_ptr<const Tile> tile(int d, int tx, int ty);

    // THE SAMPLES UNDER A WORLD RECTANGLE (metres) at level d, COPIED into one
    // dense window when the view is made: sampling it is an array index, no
    // tile arithmetic and no lock (2026-10-09: through the tiles it was ~1.6 us a
    // column, a 128-column strip 425 ms).
    struct View {
        int d = 0;
        int a0 = 0, b0 = 0, w = 0, h = 0;   // the window: level-d samples [a0, a0+w) x [b0, b0+h)
        int lw = 0, lh = 0, w0 = 0, h0 = 0; // the level's own size, and level 0's (the centring)
        float plainM = 20.0f;               // see DemTiles::edgeFade
        std::vector<uint16_t> hs;           // 10 cm steps above the datum
        std::vector<uint8_t> cs;            // the cover byte
        float heightM(double wx, double wz) const;   // metres above the datum, bilinear, clamped at the data's edge
        uint8_t cover(double wx, double wz) const;   // the nearest sample's
    };
    View view(int d, double x0, double z0, double x1, double z1);

    // The walk's and the spawn's question, level 0 (locked).
    float heightM(double wx, double wz);
    // ...and the cover byte there, the nearest sample's (locked; 0 with no cover) -- the lakes past the
    // near window (ClipGround::nearColumn, 2026-10-11: the elk stood on the water out there)
    uint8_t coverAt(double wx, double wz);

    // -- the cache's own measure
    size_t cachedBytes = 0, loads = 0, hits = 0;

    // STREAMED (world/mapstream.h): the .vbtile here is a stub naming its URL -- every read a range request, cached
    bool remote() const { return remote_; }
    // THE TILES AHEAD (a streamed map; user 2026-10-28, "fetching tiles in the background ahead of the player"): the eye's
    // world point every frame; round it -- level 0 within kAheadM, each coarser level twice as far, and the same again
    // round where it will be in kLeadS at its pace -- 32 background workers fetch every tile not yet on disk into the cache,
    // nearest first, before anything asks for it (a read then is the disk's, never the wire's)
    void prefetch(double wx, double wz);
    size_t prefetched() const { return pfDone_.load(); }
    // THE WARMING SERVES THE EYE FIRST (user 2026-11-19, dia50 from the air: "theres patches in the terrain that are not
    // loading the trees properly" / "but they do eventually load in properly"): the workers took the NEWEST tile asked
    // for, and a wood region's fill asks nearest first, up to 48 regions a frame -- so the nearest asks sank under each
    // frame's new ones and their regions stood bare until the asking stopped. Now each worker takes the tile whose middle
    // is nearest this point (world metres, the eye's -- ClipGround::update, every frame)
    void setEye(double wx, double wz) {
        std::lock_guard<std::mutex> l(warmMu_);
        warmEyeX_ = wx, warmEyeZ_ = wz;
    }
    size_t warmQueued() {
        std::lock_guard<std::mutex> l(warmMu_);
        return warmQ_.size();
    }
    // ...AND AT THE START (the first build reads hundreds of tiles one after another -- at 80 ms a request that was 20 s):
    // every tile round the spawn fetched at once, waited for (timeoutS at most); false: the map is not streamed
    bool prefetchWait(double wx, double wz, double timeoutS);
    // ...AND NEVER WAITED FOR ON THE MAIN THREAD (user 2026-10-28: "when flying over the last map in colorado, it was
    // very laggy"): every level-d tile under the world rectangle in memory or on disk? -- if not, the missing ones go to
    // the FRONT of the prefetch queue and it says no, so the caller (a wood region's fill) tries again a frame later
    // instead of reading them over the wire (80 ms a tile: a 256 m region's fill was 170-840 ms a frame). Always true
    // for a map on disk.
    bool ready(int d, double x0, double z0, double x1, double z1);

  private:
    FILE *f_ = nullptr;
    bool remote_ = false;
    std::string url_, tileCache_;
    bool readAt(uint64_t off, void *dst, size_t len);   // the file's or the server's bytes
    bool recRange(uint32_t r, uint64_t *off, uint64_t *len) const;   // record r's bytes, packed or raw
    // (the prefetch's: its workers, the records queued nearest first, those already asked for or on disk)
    std::vector<std::thread> pfWorkers_;
    std::mutex pfMu_;
    std::condition_variable pfCv_;
    std::vector<uint32_t> pfQueue_;
    std::unordered_set<uint32_t> pfKnown_;
    std::unordered_set<uint32_t> pfHave_;   // (records known to be on disk: fetched here, or found there by ready)
    bool pfQuit_ = false;
    std::atomic<size_t> pfDone_{0};
    std::atomic<int> pfBusy_{0};   // (records being fetched this moment)
    double pfX_ = 1e30, pfZ_ = 1e30, pfVx_ = 0.0, pfVz_ = 0.0;
    std::chrono::steady_clock::time_point pfT_{};
    void pfWork();
    // A MAP ON DISK, TOO (2026-11-13, the frame-budget pass: a wood region's fill read its tiles off the disk on the main
    // thread -- one region was a 68-75 ms frame): ready() says no while a tile is not in the cache, and these workers read
    // it in -- the region is filled a frame or two later from memory. V2_TILE_WARM=0: as before (always ready)
    std::vector<std::thread> warmWorkers_;
    std::mutex warmMu_;
    std::condition_variable warmCv_;
    std::vector<std::array<int, 3>> warmQ_;   // (d, tx, ty), the newest wanted last (taken first)
    std::unordered_set<uint64_t> warmKnown_;
    double warmEyeX_ = 0.0, warmEyeZ_ = 0.0;   // (setEye)
    bool warmQuit_ = false;
    void warmWork();
    std::mutex mu_;       // the cache -- never held across a read
    std::mutex fileMu_;   // the file -- reads only
    float sampleAt(int d, int sx, int sy);   // one level-d sample (locked cache, no window)
    uint64_t levelBase_[kLevels] = {};   // file offset of each level's first tile
    // VBTILE2 (world/tilepack.h): every record its own packed blob -- packOff_[r] .. packOff_[r + 1] in the file, r
    // counted level by level as the raw file lays them out (levelFirst_[d] = level d's first record)
    bool packed_ = false;
    int codec_ = 0;   // VBTILE3: the records are LZMS (kTpLzms), VBTILE2 XPRESS
    std::vector<uint64_t> packOff_;
    uint64_t levelFirst_[kLevels] = {};
    struct Entry {
        std::shared_ptr<const Tile> tile;
        std::list<uint64_t>::iterator lru;
    };
    std::unordered_map<uint64_t, Entry> cache_;
    std::list<uint64_t> lru_;   // front: the most recently used
    static uint64_t key(int d, int tx, int ty) { return uint64_t(d) << 48 | uint64_t(uint32_t(ty)) << 24 | uint64_t(uint32_t(tx)); }
};

}  // namespace v2
