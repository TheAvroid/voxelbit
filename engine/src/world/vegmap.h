// vegmap.h -- WHICH TREES grow here, from LANDFIRE's vegetation map.
//
// Loads a .vbveg (tools/evt2veg.py builds it from LANDFIRE Existing Vegetation
// Type, 30 m) and answers: at this world point, what forest group is it --
// "Sierra red fir", "Sub-boreal aspen-birch", "Sierra cliff and canyon" -- and
// with it the species WEIGHTS the tree scatter draws from, instead of rolling
// a species on elevation.
//
// (2026-09-27: "trees get their species from data instead of an elevation
//  dice roll".)
//
// Two layers, both one byte a cell on one world-aligned grid (10 m for
// forest.vbveg):
//   * the group the map itself calls this cell (vegAt);
//   * the nearest FOREST group within the file's nearM (300 m), never across
//     the join's seam (vegForestNear) -- what a measured lidar crown on a
//     cliff, a meadow edge or a lakeshore should take its species from.
//
// Every group carries weights, not only the forests: "Sierra cliff and canyon"
// is BARE and still holds Jeffrey and lodgepole in its cracks, and the lidar
// found those trees. The flags say what the ground is; the caller decides.
//
// THE OAK SIDE (2026-09-27, Kettle Moraine, Wisconsin -- the third block of the
// joined --tahoe world) adds a third set of weights, oak[6], and the flag kOak.
// On a kOak group a tree is conifer with probability 1 - broadleaf (pick with
// pickConifer; the conifers there are look-alikes, kStandIn), else broadleaf:
// quaking aspen with probability `aspen`, otherwise an oak-forest species
// picked with pickOak (white oak, bur oak, northern red oak, black oak,
// shagbark hickory, other hardwood). On every other group oak[] is all zero,
// pickOak returns -1, and the broadleaf rest is paper birch as before.
// File version 2 carries oak[]; version 1 files (no oak[]) still load, with
// oak[] zero.
//
// Standard library only, like cover.h, so a probe can include it alone.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

// One record of the .vbveg group table: byte for byte in a version 2 file
// (116 bytes, packed); a version 1 record is the first 92 bytes of it.
struct VegGroup {
    enum Flag : uint32_t {
        kForest = 1,      // a stand of trees: plant from the weights
        kWet = 2,         // wetland, riparian, wet meadow, water
        kBare = 4,        // rock, cliff, scree: scattered trees at most
        kWater = 8,       // open water
        kShrub = 16,      // shrubland (chaparral, alpine dwarf-shrub, willow)
        kHerb = 32,       // meadow, fen, marsh, ruderal grass
        kDeveloped = 64,  // roads, built land -- read vegForestNear instead
        kStandIn = 128,   // conifer weights are LOOK-ALIKES (the birch side:
                          // jack pine -> lodgepole, balsam fir/spruce -> red fir,
                          // black spruce/tamarack/cedar -> hemlock, red pine ->
                          // Jeffrey, eastern white -> western white pine; the oak
                          // side: red pine -> Jeffrey, eastern white -> western
                          // white, tamarack / eastern red cedar -> hemlock)
        kOak = 256,       // the oak side: the broadleaf trees that are not aspen
                          // are picked from oak[] (pickOak), not paper birch
        kDesert = 512,    // the desert side (Organ Pipe, 2026-09-28): oak[] is
                          // the PLANT MIX instead -- see DesertMix
        kSwamp = 2048,    // the swamp side (Congaree NP since 2026-09-29): oak[] is SwampMix
    };
    // Index into oak[] ON A kSwamp GROUP (tools/evt2veg.py's SWAMP_MIX).
    enum SwampMix : int { kSwCypressW = 0, kSwTupeloW, kSwLiveOakW, kSwBottomlandW, kSwMapleW, kSwPalmettoW, kSwampMixCount };
    // Index into oak[] ON A kDesert GROUP (tools/evt2veg.py's DESERT_MIX): the
    // share of the plants that are each of these.
    enum DesertMix : int { kSaguaro = 0, kOrganPipe, kCholla, kDesertTree, kDesertShrub, kOcotillo, kDesertMixCount };
    // Index into conifer[] -- the SAME numbering as pinegen's kPgJeffrey..kPgHemlock.
    enum Conifer : int { kJeffrey = 0, kLodgepole, kWhitePine, kRedFir, kSugarPine, kWhitebark, kHemlock, kConiferCount };
    // Index into oak[] -- the oak-forest models' order.
    enum Oak : int { kWhiteOak = 0, kBurOak, kRedOak, kBlackOak, kHickory, kOtherHardwood, kOakCount };

    char name[48];              // NUL-terminated
    float conifer[7];           // species weights, sum 1 (all 0 for water / developed)
    float aspen;                // share of the broadleaf trees that are quaking aspen (paper birch = 1 - aspen)
    float broadleaf;            // share of all trees that are broadleaf (aspen + birch); conifers are 1 - this
    uint32_t flags;             // Flag bits
    int32_t evtCount;           // how many LANDFIRE EVT classes were folded into this group
    // ---- version 2 from here (zero when a version 1 file was read) ----
    float oak[6];               // kWhiteOak..kOtherHardwood weights, sum 1 on kOak groups, else all 0

    bool forest() const { return (flags & kForest) != 0; }
    bool has(Flag f) const { return (flags & f) != 0; }
    bool hasConifers() const {
        for (float w : conifer)
            if (w > 0.0f) return true;
        return false;
    }
    // Pick a conifer by weight with u in [0, 1): returns kJeffrey..kHemlock,
    // or -1 when the group has no conifer weights at all.
    int pickConifer(float u) const {
        float acc = 0.0f;
        int lastK = -1;
        for (int k = 0; k < kConiferCount; ++k) {
            if (conifer[k] <= 0.0f) continue;
            acc += conifer[k];
            lastK = k;
            if (u < acc) return k;
        }
        return lastK;   // u at/over the (float-rounded) total
    }
    bool hasOaks() const {
        for (float w : oak)
            if (w > 0.0f) return true;
        return false;
    }
    // Pick an oak-forest species by weight with u in [0, 1): returns
    // kWhiteOak..kOtherHardwood, or -1 when the group has no oak weights (every
    // group off the oak side, and every version 1 file).
    int pickOak(float u) const {
        float acc = 0.0f;
        int lastK = -1;
        for (int k = 0; k < kOakCount; ++k) {
            if (oak[k] <= 0.0f) continue;
            acc += oak[k];
            lastK = k;
            if (u < acc) return k;
        }
        return lastK;
    }
};
static_assert(sizeof(VegGroup) == 116, "VegGroup must match the version 2 .vbveg record");
static constexpr size_t kVegGroupBytesV1 = 92;   // a version 1 record: VegGroup without oak[]

class VegMap {
  public:
    // WORLD metres: the file is written in the joined world at shrink 1, and a
    // shrunk world divides it the way loadLidarTrees divides the crowns.
    bool load(const std::string &path, float shrink = 1.0f) {
        ok_ = false;
        FILE *f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
#pragma pack(push, 1)
        struct Hd {
            char magic[8];
            int32_t version, w, h, groups;
            float x0, z0, cell, nearM;
            char source[64];
        } hd{};
#pragma pack(pop)
        static_assert(sizeof(Hd) == 104, "the .vbveg header is 104 bytes");
        bool good = std::fread(&hd, sizeof hd, 1, f) == 1 && std::memcmp(hd.magic, "VBVEG01", 8) == 0 &&
                    (hd.version == 1 || hd.version == 2) && hd.w > 0 && hd.h > 0 && hd.w <= 65536 && hd.h <= 65536 &&
                    hd.groups > 0 && hd.groups <= 255 && hd.cell > 0.0f;
        if (good) {
            const size_t n = size_t(hd.w) * size_t(hd.h);
            id_.resize(n);
            near_.resize(n);
            groups_.assign(size_t(hd.groups), VegGroup{});
            good = std::fread(id_.data(), 1, n, f) == n && std::fread(near_.data(), 1, n, f) == n;
            // Version 1 records are 92 bytes (no oak[]): read each into the
            // front of a zeroed VegGroup.
            const size_t rec = hd.version == 1 ? kVegGroupBytesV1 : sizeof(VegGroup);
            for (size_t g = 0; good && g < groups_.size(); ++g)
                good = std::fread(&groups_[g], rec, 1, f) == 1;
        }
        std::fclose(f);
        if (!good) {
            id_.clear();
            near_.clear();
            groups_.clear();
            return false;
        }
        for (VegGroup &g : groups_) g.name[sizeof g.name - 1] = 0;
        for (size_t k = 0; k < id_.size(); ++k)   // an id past the table is no data, not a crash
            if (id_[k] > groups_.size()) id_[k] = 0;
        for (size_t k = 0; k < near_.size(); ++k)
            if (near_[k] > groups_.size()) near_[k] = 0;
        const float s = shrink > 0.0f ? shrink : 1.0f;
        w_ = hd.w;
        h_ = hd.h;
        x0_ = hd.x0 / s;
        z0_ = hd.z0 / s;
        cell_ = hd.cell / s;
        nearM_ = hd.nearM / s;
        hd.source[63] = 0;
        source_ = hd.source;
        version_ = hd.version;
        ok_ = true;
        return true;
    }

    bool ok() const { return ok_; }
    // The group the map calls (x, z), or nullptr outside the map / no data.
    const VegGroup *at(float x, float z) const { return group(idAt(x, z)); }
    // The nearest FOREST group (the cell's own, if it is forest), or nullptr
    // when no forest lies within nearM on this side of the seam.
    const VegGroup *forestNear(float x, float z) const {
        const int64_t k = index(x, z);
        return k < 0 ? nullptr : group(near_[size_t(k)]);
    }
    // 1-based group id at (x, z); 0 = outside / no data.
    int idAt(float x, float z) const {
        const int64_t k = index(x, z);
        return k < 0 ? 0 : int(id_[size_t(k)]);
    }
    const VegGroup *group(int id) const {
        return (id >= 1 && id <= int(groups_.size())) ? &groups_[size_t(id - 1)] : nullptr;
    }
    int groupCount() const { return int(groups_.size()); }
    int width() const { return w_; }
    int height() const { return h_; }
    float cellM() const { return cell_; }
    float originX() const { return x0_; }
    float originZ() const { return z0_; }
    float nearM() const { return nearM_; }
    const std::string &source() const { return source_; }
    int version() const { return version_; }
    // Raw layers, row-major from the north-west corner (row 0 = smallest z).
    const std::vector<uint8_t> &ids() const { return id_; }
    const std::vector<uint8_t> &nearIds() const { return near_; }

  private:
    int64_t index(float x, float z) const {
        if (!ok_) return -1;
        const float fx = (x - x0_) / cell_, fz = (z - z0_) / cell_;
        // Written so NaN fails too (every comparison with it is false).
        if (!(fx >= 0.0f && fx < float(w_) && fz >= 0.0f && fz < float(h_))) return -1;
        const int64_t i = int64_t(fx) < w_ ? int64_t(fx) : w_ - 1, j = int64_t(fz) < h_ ? int64_t(fz) : h_ - 1;
        return j * int64_t(w_) + i;
    }

    bool ok_ = false;
    int version_ = 0;
    int w_ = 0, h_ = 0;
    float x0_ = 0.0f, z0_ = 0.0f, cell_ = 1.0f, nearM_ = 0.0f;
    std::string source_;
    std::vector<uint8_t> id_, near_;
    std::vector<VegGroup> groups_;
};
