// ---------------------------------------------------------------------------
// plantgen.h -- the SMALL PLANTS, grown from a seed instead of loaded.
//
// (user 2026-09-26: "everything is now procedurally generated with the
//  exception of the life".)
//
// WHAT THIS REPLACES, slot for slot, and why the sizes are what they are:
//
//     flowers.vox     6 models   3x3x3, 3x3x3, 3x3x3, 3x3x8, 3x3x3, 5x5x5
//     mushroom.vox    3 models   8x8x7, 12x12x11, 23x24x21
//     lillypad_*.vox  3 models   5x4x1, 7x6x1, 9x9x3
//
// Every box is the box of the model it replaces. The scatter's footprints, the
// mushroom size draw, the lily pad's half-box and its bank disc are all
// measured off these extents, so a generator that drifted a voxel would move
// things the life code has been tuned against. The .vox files stay on disk,
// unused.
//
// The wood is a Sierra Nevada pine forest (Tahoe / Desolation Wilderness), so
// the species are that country's:
//
//     flower 0  3x3x3  shooting star   magenta, nodding, dark beak
//     flower 1  3x3x3  pussypaws       pink-and-white heads on a flat rosette
//     flower 2  3x3x3  penstemon       blue-violet tubes, all on one side
//     flower 3  3x3x8  lupine          a blue-purple raceme over palmate leaves
//     flower 4  3x3x3  mule's ears     yellow rays round an orange disc
//     flower 5  5x5x5  paintbrush      a clump of stems tipped with scarlet
//     mushroom 0  8x8x7     fly agaric BUTTON: globose, crowded warts
//     mushroom 1  12x12x11  fly agaric, mature: convex scarlet, skirt, ruffs
//     mushroom 2  23x24x21  fly agaric, old: upturned plate, rain-washed
//     lily 0/1/2  Nuphar pads, round with a notch; the large one carries the
//                 yellow cup
//
// Slot colours follow the originals (pink, white, blue, purple spike, yellow,
// red) so a patch of "flower 2" is still the blue patch.
//
// -- THE CONTRACT WITH World::loadModelSet, AND IT IS A COLOUR CONTRACT ------
//
// The loader does not know which voxel is a stem. It asks the COLOUR, per
// palette entry:
//
//     green     = g > r && g > b                    -> stemId (the grass ramp)
//     chromatic = (max - min) > max / 3   (integer)  -> bloomBase (cherry pink)
//     otherwise                                      -> kept as authored
//
// The pine and birch sets pass stemId = GRASS_0 / BGRASS_0, so every
// green-dominant voxel of a flower -- stem AND leaf -- is repainted from the
// wood's grass ramp. The cherry copy also passes bloomBase = CPINK_0, so every
// chromatic non-green voxel -- petal, disc, cap -- is ranked by luminance onto
// the six pinks, and every GREY (white petals, a mushroom's stem and gills,
// the fly agaric's warts) is left exactly as authored. That is the user's
// "keep the white base of the mushroom the same", and it is why a cap colour
// here MUST be chromatic and a stem or gill colour MUST NOT be.
//
// Mushrooms pass no stemId, but `conifer` is true for them, so a green-dominant
// colour would get the pine-needle lift (x1.7, translucent). None is used.
//
// So the palette is laid out in three BANDS and plantGenSelfCheck enforces
// them, which makes the classification a checked property instead of a hope:
//
//     entries  1..15  GREEN   green-dominant: stems, leaves, pads
//     entries 16..31  BLOOM   chromatic, not green: petals, discs, caps
//     entries 32..47  PALE    neither: white petals, stems, gills, warts
//
// OTHER FACTS THE MODELS OBEY, each one a thing the engine relies on:
//
//   * TIGHT BOUNDS. toWorld() trims every decor model to its occupied box, so
//     the box above is only the box the engine sees if something actually
//     touches every face of it. Checked.
//   * NOTHING FLOATS. Every voxel is 26-connected to a voxel on z = 0.
//     Checked.
//   * THE BASE IS CENTRED. The scatter stands a model at (x - sx/2, z - sz/2),
//     so the stem sits on the centre column (or the central 2x2 on an even
//     box). Checked.
//   * SOLID. The mushrooms are generated solid; loadMushrooms' solidify pass
//     then has nothing to fill, which is what it would have converged to.
//   * LILY PADS ARE ONE VOXEL THICK. lake.h loads them through toWorldWhole
//     (no trim) and draws them from the underside at the water line; the
//     large pad is 3 tall only because its flower stands on it.
//   * DETERMINISTIC. The same seed gives the same bytes. Each model is built
//     from its own sub-seed and, if a draw misses a face of its box (the
//     self-check fails), redrawn from the next sub-seed; a fixed "full" draw
//     is the last resort. Nothing reads a clock or a global.
//
// Z-UP, 10 cm voxels, indexed x + y*sx + z*sx*sy -- VoxModel's own layout, so
// the output goes into loadModelSet / addFlyerModel exactly where a parsed
// file did.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "voxel/vox.h"

namespace v2 {

// Declared up front: the generators redraw until it passes.
inline bool plantGenSelfCheck(const VoxModel &m, std::string *why);

namespace plantgen {

// -- THE THREE PALETTE BANDS (see the note at the top) -----------------------
inline constexpr int kGreenLo = 1, kGreenHi = 15;
inline constexpr int kBloomLo = 16, kBloomHi = 31;
inline constexpr int kPaleLo = 32, kPaleHi = 47;

enum class PlRole : uint8_t { Green, Bloom, Pale, None };

struct PlRgb {
    int r = 0, g = 0, b = 0;
};

// loadModelSet's two tests, verbatim, so this file and the loader cannot
// disagree about what a colour is.
inline bool plIsGreen(int r, int g, int b) { return g > r && g > b; }
inline bool plIsChromatic(int r, int g, int b) {
    const int mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b));
    return mx > 0 && (mx - mn) > mx / 3;
}
inline bool plFitsRole(const PlRgb &c, PlRole role) {
    const bool gr = plIsGreen(c.r, c.g, c.b), ch = plIsChromatic(c.r, c.g, c.b);
    switch (role) {
    case PlRole::Green: return gr;
    case PlRole::Bloom: return ch && !gr;
    case PlRole::Pale: return !ch && !gr;
    default: return false;
    }
}
inline PlRole plRoleOfIndex(int e) {
    if (e >= kGreenLo && e <= kGreenHi) return PlRole::Green;
    if (e >= kBloomLo && e <= kBloomHi) return PlRole::Bloom;
    if (e >= kPaleLo && e <= kPaleHi) return PlRole::Pale;
    return PlRole::None;
}

// -- A SMALL, PRIVATE RNG ------------------------------------------------------
// splitmix64. Named Pl* because v2 already has an Rng.
struct PlRng {
    uint64_t s;
    explicit PlRng(uint64_t seed) : s(seed ^ 0x6A09E667F3BCC909ull) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float unit() { return float(next() >> 40) * (1.0f / 16777216.0f); }  // [0, 1)
    float range(float a, float b) { return a + (b - a) * unit(); }
    int irange(int a, int b) { return a + int(next() % uint64_t(b - a + 1)); }  // inclusive
    bool chance(float p) { return unit() < p; }
    template <class T>
    void shuffle(T *v, int n) {
        for (int i = n - 1; i > 0; --i) std::swap(v[i], v[irange(0, i)]);
    }
};

inline uint64_t plMix(uint32_t seed, uint32_t salt, uint32_t attempt) {
    uint64_t h = (uint64_t(seed) << 32) ^ (uint64_t(salt) * 0x9E3779B1ull) ^
                 (uint64_t(attempt) * 0xC2B2AE3D27D4EB4Full);
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    return h;
}

// A per-voxel hash for texture (net, warts, speckle) that does not consume
// the stream -- so adding a speckle never reshapes the plant.
inline uint32_t plHash(int x, int y, int z, uint32_t s) {
    uint32_t h = s * 0x9E3779B9u ^ uint32_t(x) * 0x85EBCA6Bu ^ uint32_t(y) * 0xC2B2AE35u ^
                 uint32_t(z) * 0x27D4EB2Fu;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}
inline float plHashUnit(int x, int y, int z, uint32_t s) {
    return float(plHash(x, y, z, s) >> 8) * (1.0f / 16777216.0f);
}

inline constexpr int kCard[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
inline constexpr int kDiag[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
inline constexpr float kPi = 3.14159265358979f;

// -- THE CANVAS ----------------------------------------------------------------
class PlCanvas {
  public:
    VoxModel mo;

    PlCanvas(int sx, int sy, int sz) {
        mo.sx = sx;
        mo.sy = sy;
        mo.sz = sz;
        mo.m.assign(size_t(sx) * size_t(sy) * size_t(sz), 0);
        mo.pal = {};
    }
    bool in(int x, int y, int z) const {
        return x >= 0 && y >= 0 && z >= 0 && x < mo.sx && y < mo.sy && z < mo.sz;
    }
    void set(int x, int y, int z, uint8_t e) {
        if (in(x, y, z)) mo.m[size_t(x) + size_t(y) * mo.sx + size_t(z) * mo.sx * mo.sy] = e;
    }
    uint8_t get(int x, int y, int z) const { return mo.at(x, y, z); }

    // Mint the next entry of a band. A jittered colour that would cross into
    // another band falls back to the base, which is chosen well inside its own
    // -- so the jitter can vary a plant but never reclassify it.
    uint8_t add(PlRole role, PlRgb base, PlRng *jit = nullptr, int amt = 0) {
        PlRgb c = base;
        if (jit && amt > 0) {
            const int lum = jit->irange(-amt, amt);
            c.r = std::clamp(c.r + lum + jit->irange(-amt / 2, amt / 2), 0, 255);
            c.g = std::clamp(c.g + lum + jit->irange(-amt / 2, amt / 2), 0, 255);
            c.b = std::clamp(c.b + lum + jit->irange(-amt / 2, amt / 2), 0, 255);
            if (!plFitsRole(c, role)) c = base;
        }
        const int band = role == PlRole::Green ? 0 : role == PlRole::Bloom ? 1 : 2;
        const int hi = band == 0 ? kGreenHi : band == 1 ? kBloomHi : kPaleHi;
        int e = next_[band];
        if (e > hi) return uint8_t(hi);  // band full: reuse its last entry
        next_[band] = e + 1;
        mo.pal[size_t(e - 1)] = {uint8_t(c.r), uint8_t(c.g), uint8_t(c.b), 255};
        return uint8_t(e);
    }

  private:
    int next_[3] = {kGreenLo, kBloomLo, kPaleLo};
};

// Redraw from the next sub-seed until the model passes, then fall back to the
// fixed "full" draw (every optional part on), which the probe checks passes.
template <class Build>
inline VoxModel plBuildChecked(uint32_t seed, uint32_t salt, Build build) {
    for (uint32_t attempt = 0; attempt < 48; ++attempt) {
        PlRng r(plMix(seed, salt, attempt));
        VoxModel m = build(r, false);
        if (plantGenSelfCheck(m, nullptr)) return m;
    }
    PlRng r(plMix(seed, salt, 0xFFFFu));
    return build(r, true);
}

// =============================================================================
// FLOWERS. The stem is on the centre column, z = 0 up. Greens are the GREEN
// band (repainted by the wood's grass ramp in the engine); petals the BLOOM
// band; a white petal the PALE band.
// =============================================================================

// TWO COLOURS SHARED ACROSS SPECIES, unjittered, so the set asks the shared
// palette for one entry each rather than one per flower: the white (the
// pussypaws' heads, the lupine's banner) and the dark violet bud (lupine,
// penstemon). Measured on the probe's seed: 18 non-green colours for the set
// without this, 14 with it -- the same as flowers.vox asked for.
inline constexpr PlRgb kWhitePetal = {244, 238, 246};
inline constexpr PlRgb kVioletBud = {80, 62, 164};

// 0 -- SHOOTING STAR (Dodecatheon). Two or three nodding heads on a short
// scape: magenta petals swept UP at the top, the dark beak pointing DOWN
// beneath each, a flat rosette on the ground.
inline VoxModel plShootingStar(PlRng &r, bool full) {
    PlCanvas c(3, 3, 3);
    const uint8_t g1 = c.add(PlRole::Green, {72, 118, 52}, &r, 8);
    const uint8_t g2 = c.add(PlRole::Green, {56, 98, 44}, &r, 8);
    const uint8_t m1 = c.add(PlRole::Bloom, {206, 58, 142}, &r, 10);
    const uint8_t m2 = c.add(PlRole::Bloom, {232, 118, 186}, &r, 10);
    const uint8_t bk = c.add(PlRole::Bloom, {92, 34, 80}, &r, 6);
    c.set(1, 1, 0, g2);
    c.set(1, 1, 1, g1);
    int ord[4] = {0, 1, 2, 3};
    r.shuffle(ord, 4);
    const int nLeaf = full ? 4 : r.irange(2, 3);
    for (int i = 0; i < nLeaf; ++i)
        c.set(1 + kCard[ord[i]][0], 1 + kCard[ord[i]][1], 0, r.chance(0.5f) ? g1 : g2);
    const int p = r.irange(0, 1);
    for (int k : {p, p + 2}) {
        const int x = 1 + kDiag[k][0], y = 1 + kDiag[k][1];
        c.set(x, y, 2, r.chance(0.5f) ? m1 : m2);
        c.set(x, y, 1, bk);
    }
    if (full || r.chance(0.5f)) {
        const int q = r.irange(0, 3);
        c.set(1 + kCard[q][0], 1 + kCard[q][1], 2, m2);
        c.set(1 + kCard[q][0], 1 + kCard[q][1], 1, bk);
    }
    c.set(1, 1, 2, (full || r.chance(0.5f)) ? g1 : m1);
    return c.mo;
}

// 1 -- PUSSYPAWS (Calyptridium). A flat rosette of spoon leaves with fuzzy
// pink-and-white heads lying out over it -- the plant that carpets the
// Desolation granite sand.
inline VoxModel plPussypaws(PlRng &r, bool full) {
    PlCanvas c(3, 3, 3);
    const uint8_t g1 = c.add(PlRole::Green, {70, 112, 50}, &r, 8);
    const uint8_t g2 = c.add(PlRole::Green, {92, 128, 60}, &r, 8);
    const uint8_t p1 = c.add(PlRole::Bloom, {224, 118, 168}, &r, 8);
    const uint8_t p2 = c.add(PlRole::Bloom, {242, 150, 198}, &r, 6);
    const uint8_t wt = c.add(PlRole::Pale, kWhitePetal);
    auto head = [&]() -> uint8_t {
        const float u = r.unit();
        return u < 0.4f ? p1 : u < 0.75f ? p2 : wt;
    };
    c.set(1, 1, 0, g1);
    for (int k = 0; k < 4; ++k) c.set(1 + kCard[k][0], 1 + kCard[k][1], 0, r.chance(0.5f) ? g1 : g2);
    for (int k = 0; k < 4; ++k)
        if (full || r.chance(0.35f)) c.set(1 + kDiag[k][0], 1 + kDiag[k][1], 0, g2);
    c.set(1, 1, 1, g1);
    int ring[8][2];
    for (int k = 0; k < 4; ++k) {
        ring[k][0] = kDiag[k][0];
        ring[k][1] = kDiag[k][1];
        ring[k + 4][0] = kCard[k][0];
        ring[k + 4][1] = kCard[k][1];
    }
    int ord[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    r.shuffle(ord, 8);
    const int n1 = full ? 4 : r.irange(2, 3);
    for (int i = 0; i < n1; ++i) c.set(1 + ring[ord[i]][0], 1 + ring[ord[i]][1], 1, head());
    bool top = false;
    if (full || r.chance(0.6f)) {
        c.set(1, 1, 2, head());
        top = true;
    }
    const int n2 = full ? 2 : r.irange(0, 2);
    for (int i = 0; i < n2; ++i) {
        c.set(1 + ring[ord[i]][0], 1 + ring[ord[i]][1], 2, head());
        top = true;
    }
    if (!top) c.set(1, 1, 2, head());
    return c.mo;
}

// 2 -- PENSTEMON (showy penstemon, P. speciosus). Blue-violet tubes held all
// on ONE side of the stem, which is the whole silhouette of the genus.
inline VoxModel plPenstemon(PlRng &r, bool full) {
    PlCanvas c(3, 3, 3);
    const uint8_t g1 = c.add(PlRole::Green, {66, 112, 50}, &r, 8);
    const uint8_t g2 = c.add(PlRole::Green, {52, 92, 42}, &r, 8);
    const uint8_t b1 = c.add(PlRole::Bloom, {108, 90, 206}, &r, 10);
    const uint8_t b2 = c.add(PlRole::Bloom, {142, 124, 230}, &r, 8);
    const uint8_t b3 = c.add(PlRole::Bloom, kVioletBud);
    const int d = r.irange(0, 3);
    const int dx = kCard[d][0], dy = kCard[d][1];
    const int px = -dy, py = dx;  // the perpendicular
    c.set(1, 1, 0, g2);
    c.set(1 - dx, 1 - dy, 0, g1);  // a leaf opposite the flowers
    if (full || r.chance(0.6f)) c.set(1 + px, 1 + py, 0, g1);
    if (full || r.chance(0.6f)) c.set(1 - px, 1 - py, 0, g1);
    c.set(1, 1, 1, g1);
    c.set(1 + dx, 1 + dy, 1, b1);
    if (full || r.chance(0.6f)) {
        const int s = r.chance(0.5f) ? 1 : -1;
        c.set(1 + dx + s * px, 1 + dy + s * py, 1, b2);
    }
    c.set(1, 1, 2, r.chance(0.5f) ? b3 : g1);  // a bud or the stem tip
    c.set(1 + dx, 1 + dy, 2, r.chance(0.5f) ? b1 : b2);
    for (int s : {1, -1})
        if (full || r.chance(0.7f)) c.set(1 + dx + s * px, 1 + dy + s * py, 2, r.chance(0.5f) ? b1 : b3);
    if (!full && r.chance(0.3f)) {
        const int s = r.chance(0.5f) ? 1 : -1;
        c.set(1 + s * px, 1 + s * py, 2, b2);
    }
    return c.mo;
}

// 3 -- LUPINE (Lupinus). Palmate leaves low, then a tapering raceme of
// blue-purple whorls: open flowers below, some with the white banner spot,
// dark tight buds at the tip.
inline VoxModel plLupine(PlRng &r, bool full) {
    PlCanvas c(3, 3, 8);
    const uint8_t g1 = c.add(PlRole::Green, {70, 120, 52}, &r, 8);
    const uint8_t g2 = c.add(PlRole::Green, {54, 96, 42}, &r, 8);
    const uint8_t l1 = c.add(PlRole::Bloom, {118, 96, 212}, &r, 10);
    const uint8_t l2 = c.add(PlRole::Bloom, {152, 132, 232}, &r, 8);
    const uint8_t l3 = c.add(PlRole::Bloom, kVioletBud);
    const uint8_t wt = c.add(PlRole::Pale, kWhitePetal);
    c.set(1, 1, 0, g2);
    c.set(1, 1, 1, g2);
    for (int k = 0; k < 4; ++k) c.set(1 + kCard[k][0], 1 + kCard[k][1], 1, g1);
    for (int k = 0; k < 4; ++k)
        if (full || r.chance(0.5f)) c.set(1 + kDiag[k][0], 1 + kDiag[k][1], 1, r.chance(0.5f) ? g1 : g2);
    const int rs = full ? 2 : (r.chance(0.5f) ? 2 : 3);  // where the raceme starts
    if (rs == 3) {
        c.set(1, 1, 2, g1);
        const int n = r.irange(0, 2);
        for (int i = 0; i < n; ++i) {
            const int k = r.irange(0, 3);
            c.set(1 + kCard[k][0], 1 + kCard[k][1], 2, g2);
        }
    }
    const int phase = r.irange(0, 1);
    for (int z = rs; z <= 6; ++z) {
        const float t = float(z - rs) / float(7 - rs);  // 0 at the bottom whorl
        c.set(1, 1, z, t < 0.5f ? l1 : l3);
        const bool fullWhorl = ((z - rs + phase) % 2) == 0;
        for (int k = 0; k < 4; ++k) {
            const float p = fullWhorl ? 1.0f - 0.45f * t : 0.35f - 0.2f * t;
            if (!(r.chance(p) || (full && fullWhorl))) continue;
            uint8_t e;
            if (t < 0.45f)
                e = r.chance(0.16f) ? wt : (r.chance(0.5f) ? l1 : l2);
            else
                e = r.chance(0.6f) ? l3 : l1;
            c.set(1 + kCard[k][0], 1 + kCard[k][1], z, e);
        }
        if (z == rs)
            for (int k = 0; k < 4; ++k)
                if (r.chance(0.25f)) c.set(1 + kDiag[k][0], 1 + kDiag[k][1], z, l1);
    }
    c.set(1, 1, 7, r.chance(0.6f) ? l3 : l2);
    return c.mo;
}

// 4 -- MULE'S EARS (Wyethia mollis). Big woolly grey-green leaves standing up
// from the ground, and one sunflower head: yellow rays round an orange disc.
inline VoxModel plMulesEars(PlRng &r, bool full) {
    PlCanvas c(3, 3, 3);
    const uint8_t g1 = c.add(PlRole::Green, {106, 134, 84}, &r, 8);  // woolly, grey
    const uint8_t g2 = c.add(PlRole::Green, {80, 114, 62}, &r, 8);
    const uint8_t y1 = c.add(PlRole::Bloom, {250, 208, 42}, &r, 6);
    const uint8_t y2 = c.add(PlRole::Bloom, {236, 180, 28}, &r, 6);
    const uint8_t ds = c.add(PlRole::Bloom, {196, 124, 34}, &r, 8);
    c.set(1, 1, 0, g2);
    c.set(1, 1, 1, g2);
    int ord[4] = {0, 1, 2, 3};
    r.shuffle(ord, 4);
    const int nLeaf = full ? 4 : r.irange(2, 3);
    for (int i = 0; i < nLeaf; ++i) {
        const int x = 1 + kCard[ord[i]][0], y = 1 + kCard[ord[i]][1];
        c.set(x, y, 0, g1);
        if (full || r.chance(0.55f)) c.set(x, y, 1, r.chance(0.5f) ? g1 : g2);  // leaf standing up
    }
    c.set(1, 1, 2, ds);
    for (int k = 0; k < 4; ++k) c.set(1 + kCard[k][0], 1 + kCard[k][1], 2, r.chance(0.65f) ? y1 : y2);
    for (int k = 0; k < 4; ++k)
        if (!full && r.chance(0.28f)) c.set(1 + kDiag[k][0], 1 + kDiag[k][1], 2, y2);
    return c.mo;
}

// 5 -- INDIAN PAINTBRUSH (Castilleja). A clump: four or five stems spraying
// out of one base, each tipped with scarlet bracts, orange at the very tip.
inline VoxModel plPaintbrush(PlRng &r, bool full) {
    PlCanvas c(5, 5, 5);
    const uint8_t g1 = c.add(PlRole::Green, {78, 120, 56}, &r, 8);
    const uint8_t g2 = c.add(PlRole::Green, {60, 100, 46}, &r, 8);
    const uint8_t r1 = c.add(PlRole::Bloom, {218, 44, 34}, &r, 10);
    const uint8_t r2 = c.add(PlRole::Bloom, {240, 96, 48}, &r, 8);
    const uint8_t r3 = c.add(PlRole::Bloom, {176, 30, 38}, &r, 8);
    c.set(2, 2, 0, g2);

    struct Stem {
        int tx, ty, tz;
    };
    std::vector<Stem> stems;
    for (int side = 0; side < 4; ++side) {
        Stem s;
        const int along = r.irange(1, 3);
        s.tx = side == 0 ? 4 : side == 2 ? 0 : along;
        s.ty = side == 1 ? 4 : side == 3 ? 0 : along;
        s.tz = r.irange(3, 4);
        stems.push_back(s);
    }
    if (full || r.chance(0.6f)) stems.push_back({2 + r.irange(-1, 1), 2 + r.irange(-1, 1), r.irange(3, 4)});
    bool tall = false;
    for (const Stem &s : stems) tall = tall || s.tz == 4;
    if (!tall) stems[size_t(r.irange(0, int(stems.size()) - 1))].tz = 4;

    for (const Stem &s : stems) {
        // Above 1 the stem rises first and flares late: a spray, not a star.
        const float pw = r.range(1.0f, 1.8f);
        int px = 2, py = 2;
        for (int z = 1; z <= s.tz; ++z) {
            const float f = std::pow(float(z) / float(s.tz), pw);
            int nx = int(std::lround(2.0f + float(s.tx - 2) * f));
            int ny = int(std::lround(2.0f + float(s.ty - 2) * f));
            nx = std::clamp(nx, px - 1, px + 1);  // 26-connected, a step at a time
            ny = std::clamp(ny, py - 1, py + 1);
            px = nx;
            py = ny;
            uint8_t e;
            if (z == s.tz)
                e = r.chance(0.6f) ? r2 : r1;
            else if (z == s.tz - 1)
                e = r1;
            else if (z == s.tz - 2 && s.tz >= 4 && r.chance(0.6f))
                e = r3;
            else
                e = r.chance(0.5f) ? g1 : g2;
            c.set(px, py, z, e);
            // A narrow leaf off the lower stem now and then.
            if (z <= 2 && e != r1 && e != r2 && e != r3 && r.chance(0.2f)) {
                const int k = r.irange(0, 3);
                const int lx = px + kCard[k][0], ly = py + kCard[k][1];
                if (c.in(lx, ly, z) && !c.get(lx, ly, z)) c.set(lx, ly, z, g1);
            }
        }
    }
    return c.mo;
}

// =============================================================================
// MUSHROOMS. Caps are the BLOOM band (chromatic, so the cherry copy turns them
// pink); stems, gills, rings and warts are PALE (grey, so they stay as they
// are). No green anywhere. The cap shape first, then THE FLY AGARIC.
// =============================================================================

struct PlCap {
    float cx, cy, rx, ry;  // centre and radii in voxel units (voxel x spans [x, x+1))
    int zb, zt;            // underside and top layers, inclusive
    float pw;              // dome exponent: 2 is a half-ellipsoid, higher is a flatter bun
    float lump = 0.0f;     // how far the rim wanders, as a fraction of the radius
    float lumpPh = 0.0f;
    // -- ORGANIC (user 2026-09-27: "they are currently very round domes. I want
    //    you to make them more organic looking. more irregular") ------------
    // A real cap is never a turned dome: it LEANS (tiltX/Y, voxels of rise at
    // the rim), its margin WAVES up and down as it goes round (wave, voxels at
    // the rim), its top is LUMPY (bump, voxels), and its outline is ragged
    // (lump, now three harmonics). All zero is the old dome, exactly.
    float tiltX = 0.0f, tiltY = 0.0f;
    float wave = 0.0f, wavePh = 0.0f;
    float bump = 0.0f;
    uint32_t seed = 0;
    // -- DISH (user 2026-09-27: "remake the mushroom again. make them red") --
    // Voxels of lift at the rim, growing with the square of the radius: <0
    // curls the margin DOWN round the stem (a button fresh out of its egg),
    // >0 turns it UP into a saucer (an old cap, gills showing). Zero is the
    // old cap, exactly.
    float dish = 0.0f;
};

// The radial distance of a voxel from the cap axis, 1 at the rim of the
// underside -- with a ragged outline: three harmonics, not one.
inline float plCapU(const PlCap &k, int x, int y) {
    const float dx = (float(x) + 0.5f - k.cx) / k.rx, dy = (float(y) + 0.5f - k.cy) / k.ry;
    float u = std::sqrt(dx * dx + dy * dy);
    if (k.lump > 0.0f) {
        const float a = std::atan2(dy, dx);
        u *= 1.0f + k.lump * (0.55f * std::sin(3.0f * a + k.lumpPh) + 0.3f * std::sin(5.0f * a + 2.1f * k.lumpPh + 1.0f) +
                              0.2f * std::sin(8.0f * a + 0.7f * k.lumpPh + 2.3f));
    }
    return u;
}
// How far this column of the cap is lifted (or dropped), in voxels: the lean,
// the wavy margin (growing toward the rim), and a coarse lumpiness.
inline float plCapLift(const PlCap &k, int x, int y) {
    if (k.tiltX == 0.0f && k.tiltY == 0.0f && k.wave == 0.0f && k.bump == 0.0f && k.dish == 0.0f) return 0.0f;
    const float dx = (float(x) + 0.5f - k.cx) / k.rx, dy = (float(y) + 0.5f - k.cy) / k.ry;
    const float rr = std::min(1.2f, std::sqrt(dx * dx + dy * dy));
    float lift = k.tiltX * dx + k.tiltY * dy + k.dish * rr * rr;
    lift += k.wave * rr * rr * std::sin(4.0f * std::atan2(dy, dx) + k.wavePh);
    if (k.bump > 0.0f) lift += k.bump * (plHashUnit(x >> 1, y >> 1, 11, k.seed) - 0.5f) * rr;
    return lift;
}
// How far out the cap reaches at layer z, as a fraction of the rim; <0 off it.
inline float plCapRadF(const PlCap &k, float z) {
    if (z < float(k.zb) - 0.5f || z > float(k.zt) + 0.5f) return -1.0f;
    const float h = std::clamp((z - float(k.zb)) / float(k.zt - k.zb + 1), 0.0f, 1.0f);
    return std::pow(std::max(0.0f, 1.0f - std::pow(h, k.pw)), 1.0f / k.pw);
}
inline float plCapRad(const PlCap &k, int z) {
    if (z < k.zb || z > k.zt) return -1.0f;
    return plCapRadF(k, float(z));
}
inline bool plInCap(const PlCap &k, int x, int y, int z) {
    const float rad = plCapRadF(k, float(z) - plCapLift(k, x, y));
    return rad >= 0.0f && plCapU(k, x, y) <= rad;
}

// Stamp a cap. `paint(x, y, z, u, h, under)` picks each voxel's entry: u is
// 0..1 across its layer, h is 0..1 bottom to top, `under` is true for the
// underside a viewer sees from below (gills or pores).
template <class Paint>
inline void plStampCap(PlCanvas &c, const PlCap &k0, Paint paint, bool full = false) {
    // THE LAST-RESORT DRAW HAS TO FILL ITS BOX, and a ragged outline can pull
    // the rim in off an edge -- so it keeps the lean, the wave and the lumps
    // and loses only the ragged outline.
    PlCap k = k0;
    if (full) k.lump = 0.0f;
    // The lifted surface can reach a layer or two either side of zb..zt; the
    // PAINT is handed the layer UNLIFTED, so every rule written against zb
    // (the gills on the underside, the bands by height) follows the cap
    // wherever it leans.
    // ...and the dish carries it further: 1.44 is rr's clamp (1.2) squared.
    const int reach = 2 + int(std::ceil(std::fabs(k.dish) * 1.44f));
    const int z0 = std::max(0, k.zb - reach), z1 = std::min(c.mo.sz - 1, k.zt + reach);
    for (int z = z0; z <= z1; ++z) {
        bool any = false;
        for (int y = 0; y < c.mo.sy; ++y)
            for (int x = 0; x < c.mo.sx; ++x) {
                const float lift = plCapLift(k, x, y);
                const float zf = float(z) - lift;
                const float rad = plCapRadF(k, zf);
                if (rad < 0.0f) continue;
                const float u = plCapU(k, x, y);
                if (u > rad) continue;
                const int zp = std::clamp(int(std::lround(zf)), k.zb, k.zt);
                const float h = float(zp - k.zb) / float(std::max(1, k.zt - k.zb));
                const bool under = !plInCap(k, x, y, z - 1);
                c.set(x, y, z, paint(x, y, under ? k.zb : zp, rad > 0.0f ? u / rad : 0.0f, h, under));
                any = true;
            }
        // The crown of the dome can be narrower than a voxel; keep it.
        if (!any && z >= k.zb && z <= k.zt) {
            const int x = int(std::floor(k.cx)), y = int(std::floor(k.cy));
            const float h = float(z - k.zb) / float(std::max(1, k.zt - k.zb));
            c.set(x, y, z, paint(x, y, z, 0.0f, h, false));
        }
    }
}

// A horizontal disc of stem at layer z.
template <class Paint>
inline void plDisc(PlCanvas &c, float cx, float cy, float r, int z, Paint paint) {
    bool any = false;
    // Not a turned column: the section is a little out of round, differently
    // at every layer, so the stem reads as grown.
    const float wob = r > 1.2f ? 0.12f * r : 0.0f;
    const float ph = float(z) * 1.7f + cx * 0.3f;
    for (int y = 0; y < c.mo.sy; ++y)
        for (int x = 0; x < c.mo.sx; ++x) {
            const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
            const float rr = r + wob * std::sin(2.0f * std::atan2(dy, dx) + ph);
            if (dx * dx + dy * dy <= rr * rr) {
                c.set(x, y, z, paint(x, y, z, std::sqrt(dx * dx + dy * dy) / std::max(r, 1e-3f)));
                any = true;
            }
        }
    if (!any) c.set(int(std::floor(cx)), int(std::floor(cy)), z, paint(int(cx), int(cy), z, 0.0f));
}

// A thick line, densely sampled so consecutive voxels always touch.
inline void plLine(PlCanvas &c, float x0, float y0, float z0, float x1, float y1, float z1,
                   float rad, uint8_t lower, uint8_t upper, int zSplit) {
    const float len = std::max(std::fabs(x1 - x0), std::max(std::fabs(y1 - y0), std::fabs(z1 - z0)));
    const int n = int(len * 4.0f) + 1;
    const int reach = int(std::ceil(rad));
    for (int i = 0; i <= n; ++i) {
        const float t = float(i) / float(n);
        const float px = x0 + (x1 - x0) * t, py = y0 + (y1 - y0) * t, pz = z0 + (z1 - z0) * t;
        const int ix = int(std::floor(px)), iy = int(std::floor(py)), iz = int(std::floor(pz));
        c.set(ix, iy, iz, iz <= zSplit ? lower : upper);
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx) {
                const float qx = float(ix + dx) + 0.5f - px, qy = float(iy + dy) + 0.5f - py;
                if (qx * qx + qy * qy <= rad * rad) c.set(ix + dx, iy + dy, iz, iz <= zSplit ? lower : upper);
            }
    }
}

// =============================================================================
// THE FLY AGARIC (Amanita muscaria), AT THREE AGES.
//
// (user 2026-09-27: "also remake the mushroom again. make them red.")
//
// The red mushroom that actually grows in both woods: it is mycorrhizal with
// pine AND birch, so it fruits under the Tahoe/Desolation pines (the western
// var. flavivolvata, whose warts run yellowish) and under the Boundary Waters
// birches alike. What the references agree on (Wikipedia, "Amanita muscaria",
// Description), and where each lands below:
//
//   * it comes out of the soil as a white EGG, the universal veil; the cap
//     goes GLOBOSE -> HEMISPHERICAL -> PLATE-LIKE with age        -> the ages
//   * the veil breaks into small white-to-yellow pyramidal WARTS; they do not
//     grow, so they spread thinner as the cap expands, and age and RAIN wash
//     them off and fade the red                                     -> warts
//   * the cap is bright red, paler/orange toward the margin, which is faintly
//     STRIATE on an older cap                                        -> ramp
//   * FREE gills, white; the stem white and fibrous; a white RING (partial
//     veil) that goes wide and flaccid with age                      -> ring
//   * a BULB at the foot carrying the veil's remains as two to four
//     concentric rings or ruffs                                      -> bulb
//
//   0  BUTTON  8x8x7     just out of the egg: a globose cap curled down round
//                        the stem, the partial veil still whole over the
//                        gills, crowded with warts; a stub of stem in a
//                        ringed bulb
//   1  MATURE  12x12x11  convex, scarlet going orange at the margin, warts
//                        scattered and some standing proud; white gills, a
//                        hanging skirt, ruffs on the bulb
//   2  OLD     23x24x21  plate-like with the margin turned UP so the gills
//                        show, rain-washed toward orange with most warts
//                        gone, the margin striate and split; a tall curving
//                        stem, the ring slack and torn
//
// Same boxes as every mushroom set before it, so the scatter's size draw,
// sink and spacing hold. Caps are the BLOOM band (the cherry copy pinks them);
// warts, gills, stem, ring and bulb are PALE, so a pink cherry-wood agaric
// keeps its white spots and white stem -- "keep the white base the same".
// =============================================================================

// ONE RAMP AND ONE SET OF WHITES FOR ALL THREE, unjittered, so the set asks
// the shared palette for eleven colours and not one per model (the flowers'
// shared-white rule). Crown to margin, crimson to the old cap's washed
// orange; each age wears a four- or five-entry slice of it. (A first cut ran
// the mature margin and the old cap out to apricot and the previews read
// ORANGE, which is not what was asked -- the power in the cap's paint keeps
// the orange to the last of the margin.)
inline constexpr PlRgb kAgRed[6] = {{166, 14, 20}, {194, 20, 22}, {216, 30, 24},
                                    {230, 50, 28},  {240, 78, 36}, {244, 112, 54}};
inline constexpr PlRgb kAgWhite = {244, 240, 228};  // warts, gills, stem, ring
inline constexpr PlRgb kAgShade = {216, 210, 196};  // stem fibres, the veil's creases
inline constexpr PlRgb kAgGap = {186, 180, 166};    // between the gills
inline constexpr PlRgb kAgCream = {236, 224, 186};  // flavivolvata's yellowish veil
inline constexpr PlRgb kAgSoil = {192, 180, 152};   // the bulb's lowest ruff, in the dirt

// Cellular noise: the distance to the nearest of one jittered point per cube
// of side g, and a hash naming that point. A wart is a PATCH round a point --
// the veil cracks into pieces -- where a per-voxel hash would be salt.
inline float plWorley(float x, float y, float z, float g, uint32_t s, uint32_t *cell) {
    const int ix = int(std::floor(x / g)), iy = int(std::floor(y / g)), iz = int(std::floor(z / g));
    float best = 1e9f;
    uint32_t bestCell = 0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int qx = ix + dx, qy = iy + dy, qz = iz + dz;
                const uint32_t h = plHash(qx, qy, qz, s);
                const float px = (float(qx) + float(h & 255u) / 255.0f) * g;
                const float py = (float(qy) + float((h >> 8) & 255u) / 255.0f) * g;
                const float pz = (float(qz) + float((h >> 16) & 255u) / 255.0f) * g;
                const float d2 = (x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz);
                if (d2 < best) {
                    best = d2;
                    bestCell = plHash(qx, qy, qz, s ^ 0x5EEDu);
                }
            }
    *cell = bestCell;
    return std::sqrt(best);
}

inline VoxModel plFlyAgaric(PlRng &r, bool full, int age) {
    const int SX = age == 0 ? 8 : age == 1 ? 12 : 23;
    const int SY = age == 0 ? 8 : age == 1 ? 12 : 24;
    const int SZ = age == 0 ? 7 : age == 1 ? 11 : 21;
    PlCanvas c(SX, SY, SZ);
    // The reds, crown to margin: the button's are the deepest (the red is only
    // just showing through the veil), the old cap's the most washed out.
    const int red0 = age == 2 ? 1 : 0;
    const int nRed = age == 0 ? 4 : 5;
    uint8_t red[5] = {};
    bool isRed[256] = {};
    for (int i = 0; i < nRed; ++i) {
        red[i] = c.add(PlRole::Bloom, kAgRed[red0 + i]);
        isRed[red[i]] = true;
    }
    const uint8_t wt = c.add(PlRole::Pale, kAgWhite), sh = c.add(PlRole::Pale, kAgShade),
                  gp = c.add(PlRole::Pale, kAgGap), cr = c.add(PlRole::Pale, kAgCream),
                  so = c.add(PlRole::Pale, kAgSoil);
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f;

    // -- THE STEM AND ITS BULB ------------------------------------------------
    // bulbAdd: how much wider than the stem each of the bottom layers is, and
    // whether it is one of the veil's RUFFS (a proud, cream-edged roll) or the
    // swollen flesh between them.
    static constexpr float kBulbAdd[3][6] = {
        {0.9f, 1.2f, 0.0f, 0.0f, 0.0f, 0.0f},
        {1.1f, 1.6f, 1.0f, 1.2f, 0.0f, 0.0f},
        {1.6f, 2.3f, 1.7f, 2.0f, 1.1f, 1.3f},
    };
    static constexpr int kBulbN[3] = {2, 4, 6};
    const int nBulb = kBulbN[age];
    const int zb = age == 0 ? r.irange(2, 3) : age == 1 ? r.irange(6, 7) : 16;  // the cap's underside
    const float rs = age == 0 ? r.range(1.3f, 1.6f) : age == 1 ? r.range(1.2f, 1.5f) : r.range(1.7f, 2.1f);
    // An old stem curves; a button's has not had the height to.
    const float leanAmt = age == 0 ? 0.0f : age == 1 ? 0.6f : 1.3f;
    const float la = r.range(0.0f, 2.0f * kPi);
    const float lx = std::cos(la) * leanAmt * r.range(0.5f, 1.0f), ly = std::sin(la) * leanAmt * r.range(0.5f, 1.0f);
    auto stemAt = [&](int z, float *sxo, float *syo) {
        const float bend = std::sin(kPi * float(z) / float(zb));
        *sxo = cx + lx * bend;
        *syo = cy + ly * bend;
    };
    for (int z = 0; z < zb; ++z) {
        const float t = float(z) / float(zb);
        float rad = rs * (1.0f + 0.15f * (1.0f - t));   // tapering upward
        const bool bulb = z < nBulb;
        const bool ruff = bulb && (z & 1) == 1;
        if (bulb) rad += kBulbAdd[age][z];
        if (z == zb - 1 && age > 0) rad += 0.3f;         // the apex flares into the cap
        float scx, scy;
        stemAt(z, &scx, &scy);
        plDisc(c, scx, scy, rad, z, [&](int x, int y, int zz, float u) -> uint8_t {
            const float n = plHashUnit(x, y, zz, tex ^ 0x57E3u);
            if (bulb) {
                if (zz == 0 && u > 0.6f && n < 0.45f) return so;       // dirt on the foot
                if (ruff && u > 0.7f) return n < 0.6f ? cr : wt;       // the ruff's edge
                return n < 0.15f ? sh : wt;
            }
            // FIBROUS: faint streaks that run up the stem, not speckle
            return plHashUnit(x, y, zz / 3, tex ^ 0xF1B3u) < 0.16f ? sh : wt;
        });
    }

    // -- THE RING (the partial veil, torn free of the cap's margin) -----------
    // A shelf round the stem and a skirt hanging from it, open underneath. A
    // button has none: its veil is still whole across the gills.
    if (age > 0) {
        const int zr = age == 1 ? zb - 1 : zb - r.irange(3, 4);
        const int nHang = age == 1 ? 1 : 2;
        const float ringW = age == 1 ? r.range(1.1f, 1.4f) : r.range(2.2f, 2.7f);
        const float ringPh = r.range(0.0f, 2.0f * kPi);
        for (int j = 0; j <= nHang; ++j) {
            const int z = zr - j;
            float scx, scy;
            stemAt(z, &scx, &scy);
            // slack with age: the skirt sags outward as it hangs
            const float outer = rs + ringW + (age == 2 ? 0.25f * float(j) : -0.1f * float(j));
            for (int y = 0; y < SY; ++y)
                for (int x = 0; x < SX; ++x) {
                    const float dx = float(x) + 0.5f - scx, dy = float(y) + 0.5f - scy;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    const float a = std::atan2(dy, dx);
                    const float o = outer + 0.35f * std::sin(3.0f * a + ringPh + float(j));
                    if (d > o) continue;
                    if (j > 0 && d < o - 1.1f) continue;     // the skirt is a sleeve, not a disc
                    if (j > 0 && c.get(x, y, z)) continue;    // never paint over the stem
                    // the old ring hangs in tatters
                    if (!full && age == 2 && j == nHang && plHashUnit(x, y, z, tex ^ 0x7EA2u) < 0.35f) continue;
                    const bool edge = d > o - 1.0f;
                    c.set(x, y, z, edge && (j == nHang || plHashUnit(x, y, z, tex ^ 0x21u) < 0.3f) ? cr : wt);
                }
        }
    }

    // -- THE CAP --------------------------------------------------------------
    PlCap k{cx, cy, SX * 0.5f, SY * 0.5f, zb, SZ - 1, 2.0f, 0.0f, r.range(0.0f, 2.0f * kPi)};
    k.seed = uint32_t(r.next());
    {
        const float ta = r.range(0.0f, 2.0f * kPi);
        float lean = 0.0f;
        if (age == 0) {
            // GLOBOSE: a fat dome whose margin curls down toward the bulb
            k.pw = r.range(1.6f, 1.9f);
            k.dish = -r.range(0.8f, 1.3f);
            lean = r.range(0.0f, 0.4f);
            k.wave = r.range(0.1f, 0.3f);
            k.bump = r.range(0.3f, 0.6f);
            k.lump = r.range(0.03f, 0.07f);
        } else if (age == 1) {
            // CONVEX: flatter across the top, the margin level
            k.pw = r.range(2.2f, 2.8f);
            k.dish = r.range(-0.4f, 0.3f);
            lean = r.range(0.3f, 0.8f);
            k.wave = r.range(0.3f, 0.6f);
            k.bump = r.range(0.4f, 0.8f);
            k.lump = r.range(0.05f, 0.1f);
        } else {
            // PLATE-LIKE: a thin lens whose margin has turned up. The rim's
            // total rise is budgeted so it does not run out of the box's top.
            k.pw = r.range(1.8f, 2.2f);
            k.dish = r.range(1.4f, 2.0f);
            lean = r.range(0.2f, 0.6f);
            k.wave = r.range(0.4f, 0.8f);
            k.bump = r.range(0.6f, 1.0f);
            k.lump = r.range(0.06f, 0.11f);
        }
        k.tiltX = std::cos(ta) * lean, k.tiltY = std::sin(ta) * lean;
        k.wavePh = r.range(0.0f, 2.0f * kPi);
    }
    const int nGill = age == 1 ? 18 : 30;
    const int nSplit = (full || age < 2) ? 0 : r.irange(1, 2);
    const float splitA[2] = {r.range(-kPi, kPi), r.range(-kPi, kPi)};
    const float fadeCut = r.range(0.62f, 0.72f);
    plStampCap(c, k, [&](int x, int y, int z, float, float, bool under) -> uint8_t {
        const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
        const float a = std::atan2(dy, dx);
        const float rr = plCapU(k, x, y);   // 0 on the axis, ~1 at the rim
        const float n = plHashUnit(x, y, z, tex ^ 0xA6A6u);
        // SPLITS: an old margin tears in from the edge, a V wider at the rim
        for (int s = 0; s < nSplit; ++s) {
            float da = std::fabs(a - splitA[s]);
            if (da > kPi) da = 2.0f * kPi - da;
            if (rr > 0.78f && da * rr * k.rx < 0.35f + 3.0f * (rr - 0.78f)) return 0;
        }
        if (under) {
            if (age == 0) return rr > 0.86f ? red[nRed - 1] : (n < 0.2f ? sh : wt);   // the veil, still whole
            if (rr < 0.26f) return gp;   // FREE gills: a dark gap round the stem apex
            // radial gills, with the short ones (lamellulae) between them
            // toward the rim, where the circumference has room for twice as many
            const float per = float(rr > 0.6f ? 2 * nGill : nGill) * (a + kPi) / (2.0f * kPi);
            const float f = per - std::floor(per);
            return f < 0.55f ? (n < 0.12f ? cr : wt) : (n < 0.5f ? gp : sh);
        }
        // CROWN TO MARGIN: deeper red in the middle, paler and more orange
        // toward the rim, mottled so the bands are not rings on a target. The
        // power keeps it RED -- the orange is only the last of the margin.
        float t = rr + 0.2f * (n - 0.5f);
        // RAIN-WASHED: an old cap fades in broad soft patches, not per voxel
        if (age == 2 && plHashUnit(x / 3, y / 3, 7, tex ^ 0x2A1Du) > fadeCut) t += 0.2f;
        t = std::pow(std::clamp(t, 0.0f, 1.2f), 1.8f);
        int i = std::clamp(int(std::floor(t * (float(nRed) - 0.4f))), 0, nRed - 1);
        // STRIATE MARGIN: fine grooves at the edge of a grown cap
        if (age > 0 && rr > 0.84f && std::sin(a * float(nGill)) > 0.55f) i = std::min(i + 1, nRed - 1);
        return red[i];
    }, full);

    // -- THE WARTS ------------------------------------------------------------
    // Patches round cellular points over the exposed top and shoulders. The
    // button's are crowded (the veil has only just cracked); the mature cap's
    // scattered, a few standing up a voxel like the little pyramids they are;
    // the old cap's mostly gone, the survivors near the crown where the rain
    // reaches them last.
    const float wg = age == 0 ? 1.7f : age == 1 ? 2.1f : 2.8f;       // spacing
    const float wr = age == 0 ? 0.85f : age == 1 ? 0.85f : 1.0f;     // patch radius
    const float wp = age == 0 ? 0.9f : age == 1 ? 0.75f : 0.4f;      // share of points that are a wart
    const float wTall = age == 0 ? 0.0f : age == 1 ? 0.4f : 0.3f;    // share that stand proud
    const float wCream = age == 0 ? 0.55f : 0.3f;                    // young warts run yellowish
    struct Raise {
        int x, y, z;
        uint8_t e;
    };
    std::vector<Raise> proud;
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const uint8_t here = c.get(x, y, z);
                if (!here || !isRed[here]) continue;
                const bool top = !c.get(x, y, z + 1);
                const bool exposed = top || !c.get(x + 1, y, z) || !c.get(x - 1, y, z) || !c.get(x, y + 1, z) ||
                                     !c.get(x, y - 1, z);
                if (!exposed) continue;
                const float rr = plCapU(k, x, y);
                if (age > 0 && rr > 0.92f) continue;   // the margin's warts wash off first
                uint32_t cell = 0;
                const float d = plWorley(float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f, wg, tex ^ 0xBA75u, &cell);
                const float pick = float(cell >> 8) * (1.0f / 16777216.0f);
                const float p = age == 2 ? wp * std::clamp(1.3f - rr, 0.0f, 1.0f) : wp;
                if (pick >= p) continue;
                if (d >= wr * (1.0f - 0.3f * rr)) continue;
                const uint8_t e = float(cell & 255u) / 255.0f < wCream ? cr : wt;
                c.set(x, y, z, e);
                // THE PYRAMID: the voxel nearest the point stands up one
                if (top && d < 0.62f && z + 1 < SZ && pick < p * wTall) proud.push_back({x, y, z + 1, e});
            }
    for (const Raise &w : proud) c.set(w.x, w.y, w.z, w.e);
    return c.mo;
}

// =============================================================================
// LILY PADS -- Nuphar polysepala, the Sierra's yellow pond-lily. One voxel
// thick, round-to-oval with the deep narrow sinus running in to the stalk;
// green band throughout, the flower in the bloom band.
// =============================================================================
// `pink`: the same pad with a PINK flower (user 2026-09-27: "have half of the
// lillypad flowers yellow and the other half pink") -- a fourth model, so the
// lake's uniform pick over its models makes it exactly half of the flowering
// pads. Lily pads are loaded as flyer models with their own colour table, so
// the pinks cost the world palette nothing.
inline VoxModel plLilyPad(PlRng &r, bool full, int SX, int SY, int SZ, bool pink = false) {
    PlCanvas c(SX, SY, SZ);
    const uint8_t g1 = c.add(PlRole::Green, {104, 152, 64}, &r, 8);   // the leaf
    const uint8_t g2 = c.add(PlRole::Green, {132, 176, 82}, &r, 8);   // light, the hub
    const uint8_t g3 = c.add(PlRole::Green, {80, 128, 54}, &r, 6);    // the rim
    const uint8_t g4 = c.add(PlRole::Green, {136, 158, 72}, &r, 6);   // a sun-yellowed patch
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f, rx = SX * 0.5f, ry = SY * 0.5f;
    const float lim = r.range(0.96f, 1.08f);
    // The sinus: along one of eight directions (four on the smallest pad,
    // where a diagonal cut is a bite, not a notch), from near the stalk out.
    const int dirs = (SX * SY <= 20) ? 4 : 8;
    const int di = r.irange(0, dirs - 1);
    const float ang = float(di) * 2.0f * kPi / float(dirs);
    const float ux = std::cos(ang), uy = std::sin(ang);
    const float ox = std::floor(cx) + 0.5f, oy = std::floor(cy) + 0.5f;
    const float rIn = r.range(0.15f, 0.35f) * std::min(rx, ry);
    // A WEDGE, not a slot: one voxel wide at the stalk, opening toward the
    // rim, which is what the sinus of a Nuphar leaf looks like from above.
    // (A wide wedge can take the only voxel on an edge row, which the
    // self-check catches and a redraw fixes; the last-resort draw uses a
    // one-voxel slot, which takes at most one voxel of a row that always has
    // two or more -- the probe sweeps it.)
    const float open = full ? 0.0f : (SX * SY <= 20) ? 0.08f : r.range(0.18f, 0.3f);
    for (int y = 0; y < SY; ++y)
        for (int x = 0; x < SX; ++x) {
            const float dx = (float(x) + 0.5f - cx) / rx, dy = (float(y) + 0.5f - cy) / ry;
            const float u = dx * dx + dy * dy;
            if (u > lim) continue;
            const float px = float(x) + 0.5f - ox, py = float(y) + 0.5f - oy;
            const float along = px * ux + py * uy, perp = std::fabs(px * uy - py * ux);
            if (along > rIn && perp < 0.55f + open * along) continue;
            const float n = plHashUnit(x, y, 0, tex);
            uint8_t e = g1;
            if (u < 0.12f) e = g2;
            else if (u > 0.62f) e = n < 0.7f ? g3 : g1;
            else if (n < 0.05f) e = g4;
            else if (n < 0.2f) e = g2;
            c.set(x, y, 0, e);
        }
    if (SZ >= 3) {
        // THE FLOWER: a yellow cup, the sepals curving up round an orange-red
        // ring of stamens and the flat stigma disc. Sometimes a closed bud.
        // Yellow: the Nuphar's cup. Pink: a water-lily pink with a golden heart.
        const uint8_t y1 = pink ? c.add(PlRole::Bloom, {240, 138, 184}, &r, 6)
                                : c.add(PlRole::Bloom, {248, 208, 40}, &r, 6);
        const uint8_t y2 = pink ? c.add(PlRole::Bloom, {218, 100, 156}, &r, 6)
                                : c.add(PlRole::Bloom, {228, 176, 30}, &r, 6);
        const uint8_t st = pink ? c.add(PlRole::Bloom, {184, 64, 118}, &r, 6)
                                : c.add(PlRole::Bloom, {186, 84, 42}, &r, 6);
        const uint8_t dk = pink ? c.add(PlRole::Bloom, {236, 192, 64}, &r, 6)
                                : c.add(PlRole::Bloom, {204, 176, 58}, &r, 6);
        // On the leaf, off the sinus: pick a centre within one voxel of the
        // middle whose 3x3 is fully carried by the pad.
        int fx = int(std::floor(cx)), fy = int(std::floor(cy));
        for (int tries = 0; tries < 12; ++tries) {
            const int qx = int(std::floor(cx)) + r.irange(-1, 1), qy = int(std::floor(cy)) + r.irange(-1, 1);
            bool ok = true;
            for (int dy = -1; dy <= 1 && ok; ++dy)
                for (int dx = -1; dx <= 1 && ok; ++dx) ok = c.get(qx + dx, qy + dy, 0) != 0;
            if (ok) {
                fx = qx;
                fy = qy;
                break;
            }
        }
        const bool bud = !full && r.chance(0.3f);
        if (bud) {
            c.set(fx, fy, 1, y2);
            for (int k = 0; k < 4; ++k) c.set(fx + kCard[k][0], fy + kCard[k][1], 1, y2);
            c.set(fx, fy, 2, y1);
            if (r.chance(0.5f)) {
                const int q = r.irange(0, 3);
                c.set(fx + kCard[q][0], fy + kCard[q][1], 2, y1);
            }
        } else {
            c.set(fx, fy, 1, dk);
            for (int k = 0; k < 4; ++k) {
                c.set(fx + kCard[k][0], fy + kCard[k][1], 1, r.chance(0.35f) ? st : y2);
                c.set(fx + kDiag[k][0], fy + kDiag[k][1], 1, y2);
            }
            // The rim of the cup: the four sepals up, and the corners between.
            for (int k = 0; k < 4; ++k) {
                c.set(fx + kCard[k][0], fy + kCard[k][1], 2, y1);
                if (full || r.chance(0.5f)) c.set(fx + kDiag[k][0], fy + kDiag[k][1], 2, y1);
            }
        }
    }
    return c.mo;
}

// =============================================================================
// THE NEW MUSHROOMS -- three shapes that are not a dome on a stalk.
//
// NO LONGER GROWN (user 2026-09-27, later: "remake the mushroom again. make
// them red") -- plMushroomRaw grows the fly agaric above. Kept, unreferenced.
//
// (user 2026-09-27: "I want completely new shapes. your still currently just
//  using the round mushroom and modifying it.")
//
//   0  CHANTERELLES   8x8x7   golden trumpets: a thin stem flaring into a wavy,
//                              cupped funnel, blunt false gills running down it
//   1  CORAL FUNGUS   12x12x11 a bushy clump of upright forking branches with
//                              blunt, paler tips, from one fleshy base
//   2  MORELS         23x24x21 tall conical caps with a real HONEYCOMB -- pits
//                              carved in, ridges standing proud -- on stout,
//                              granular pale stems
//
// Same boxes as the three they replace, so the scatter's size draw, sink and
// spacing hold. Caps and branches are the BLOOM band (the cherry copy pinks
// them), stems and the base PALE. `full` is the last-resort draw: every
// ornament that can pull a shape in off a face of its box is off, and the
// pieces are placed to touch all six.
// =============================================================================

// -- 0: CHANTERELLES --------------------------------------------------------------
struct PlFunnel {
    float bx, by;   // foot
    float tx, ty;   // centre of the cup
    int zTop;
    float R;        // rim radius
    float ph;       // phase of the wavy rim
};
inline void plStampFunnel(PlCanvas &c, const PlFunnel &f, bool full, uint8_t stem, const uint8_t *cap, uint8_t gill,
                          uint32_t tex) {
    const int zs = std::max(1, int(float(f.zTop) * 0.38f));   // where the flare begins
    for (int z = 0; z <= f.zTop; ++z) {
        const float t = float(z) / float(std::max(1, f.zTop));
        const float cx = f.bx + (f.tx - f.bx) * t, cy = f.by + (f.ty - f.by) * t;
        const bool flare = z >= zs;
        const float u = flare ? float(z - zs) / float(std::max(1, f.zTop - zs)) : 0.0f;
        const float rBase = flare ? 0.8f + (f.R - 0.8f) * std::pow(u, 1.25f) : 0.55f + 0.25f * t;
        for (int y = 0; y < c.mo.sy; ++y)
            for (int x = 0; x < c.mo.sx; ++x) {
                const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
                const float a = std::atan2(dy, dx);
                // a wavy, lobed margin -- a funnel is never a turned cup
                const float wob = full ? 0.0f : 0.16f * std::sin(5.0f * a + f.ph) + 0.08f * std::sin(9.0f * a + 2.0f * f.ph);
                const float rad = rBase * (1.0f + (flare ? wob * u : 0.0f));
                const float d = std::sqrt(dx * dx + dy * dy);
                if (d > rad) continue;
                if (!flare) {
                    c.set(x, y, z, stem);
                    continue;
                }
                // the top is CUPPED: the middle of the last two layers is the
                // hollow of the funnel; the rim dips and rises round it
                if (z >= f.zTop - 1 && d < rad * 0.5f) continue;
                if (!full && z == f.zTop && std::sin(3.0f * a + f.ph * 1.7f) < -0.35f) continue;
                // FALSE GILLS: blunt ridges running down the outside of the flare
                const bool outer = d > rad - 1.05f;
                const bool ridge = outer && z < f.zTop && std::sin(a * 11.0f + f.ph) > 0.35f;
                const float n = plHashUnit(x, y, z, tex);
                c.set(x, y, z, ridge ? gill : cap[std::clamp(int((u * 0.7f + 0.3f * n) * 3.0f), 0, 2)]);
            }
    }
}
inline VoxModel plChanterelles(PlRng &r, bool full) {
    const int SX = 8, SY = 8, SZ = 7;
    PlCanvas c(SX, SY, SZ);
    const uint8_t cap[3] = {c.add(PlRole::Bloom, {214, 142, 36}, &r, 8), c.add(PlRole::Bloom, {232, 166, 48}, &r, 8),
                            c.add(PlRole::Bloom, {244, 188, 70}, &r, 6)};
    const uint8_t gill = c.add(PlRole::Bloom, {236, 178, 84}, &r, 6);
    const uint8_t stem = c.add(PlRole::Pale, {226, 212, 178}, &r, 4);
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f;
    std::vector<PlFunnel> fs;
    // the tall one in the middle, leaning a little; two or three shorter ones
    // splaying out toward the corners (all four in the last-resort draw, so
    // every face is reached)
    fs.push_back({cx, cy, cx + r.range(-0.4f, 0.4f), cy + r.range(-0.4f, 0.4f), SZ - 1, r.range(2.0f, 2.5f),
                  r.range(0.0f, 6.28f)});
    const int n = full ? 4 : r.irange(2, 3);
    const int k0 = r.irange(0, 3);
    for (int i = 0; i < n; ++i) {
        const int k = (k0 + i * (full ? 1 : 2)) & 3;
        const float R = full ? 2.0f : r.range(1.5f, 2.1f);
        PlFunnel f;
        f.bx = cx + float(kDiag[k][0]) * 0.8f, f.by = cy + float(kDiag[k][1]) * 0.8f;
        f.tx = kDiag[k][0] > 0 ? SX - R : R, f.ty = kDiag[k][1] > 0 ? SY - R : R;
        f.zTop = full ? 4 : r.irange(3, 5);
        f.R = R, f.ph = r.range(0.0f, 6.28f);
        fs.push_back(f);
    }
    for (const PlFunnel &f : fs) plStampFunnel(c, f, full, stem, cap, gill, tex);
    for (int y = 3; y <= 4; ++y)
        for (int x = 3; x <= 4; ++x) c.set(x, y, 0, stem);
    return c.mo;
}

// -- 1: CORAL FUNGUS ----------------------------------------------------------------
inline void plCoralBranch(PlCanvas &c, PlRng &r, float x, float y, float z, float dx, float dy, float dz, float len,
                          float rad, int depth, uint8_t body, uint8_t tip, bool full) {
    const float nl = std::max(1e-3f, std::sqrt(dx * dx + dy * dy + dz * dz));
    dx /= nl, dy /= nl, dz /= nl;
    const float ex = x + dx * len, ey = y + dy * len, ez = z + dz * len;
    plLine(c, x, y, z, ex, ey, ez, rad, body, body, -1);
    if (depth <= 0) {
        // a blunt, paler tip -- a little knob, sometimes forked into two prongs
        c.set(int(std::floor(ex)), int(std::floor(ey)), int(std::floor(ez)), tip);
        c.set(int(std::floor(ex)), int(std::floor(ey)), int(std::floor(ez)) + 1, tip);
        if (!full && r.chance(0.5f)) {
            const int q = r.irange(0, 3);
            c.set(int(std::floor(ex)) + kCard[q][0], int(std::floor(ey)) + kCard[q][1], int(std::floor(ez)) + 1, tip);
        }
        return;
    }
    const int kids = r.irange(2, 3);
    for (int k = 0; k < kids; ++k) {
        const float spread = 0.55f;
        plCoralBranch(c, r, ex, ey, ez, dx + r.range(-spread, spread), dy + r.range(-spread, spread),
                      dz + r.range(0.1f, 0.5f), len * r.range(0.6f, 0.8f), std::max(0.35f, rad * 0.72f), depth - 1,
                      body, tip, full);
    }
}
inline VoxModel plCoral(PlRng &r, bool full) {
    const int SX = 12, SY = 12, SZ = 11;
    PlCanvas c(SX, SY, SZ);
    const uint8_t body = c.add(PlRole::Bloom, {226, 186, 104}, &r, 8);
    const uint8_t tip = c.add(PlRole::Bloom, {246, 214, 138}, &r, 6);
    const uint8_t base = c.add(PlRole::Pale, {228, 220, 202}, &r, 4);
    const float cx = SX * 0.5f, cy = SY * 0.5f;
    // the fleshy base
    for (int z = 0; z <= 2; ++z) plDisc(c, cx, cy, 2.2f - 0.3f * float(z), z, [&](int, int, int, float) { return base; });
    // primary branches off the top of the base, spreading up and out
    const int n = full ? 4 : r.irange(5, 7);
    const float a0 = r.range(0.0f, 6.28f);
    for (int i = 0; i < n; ++i) {
        const float a = full ? float(i) * 1.5708f : a0 + 6.28318f * float(i) / float(n) + r.range(-0.3f, 0.3f);
        const float up = full ? 0.9f : r.range(0.7f, 1.6f);
        plCoralBranch(c, r, cx + std::cos(a) * 0.8f, cy + std::sin(a) * 0.8f, 2.5f, std::cos(a), std::sin(a), up,
                      full ? 3.4f : r.range(2.6f, 3.4f), 0.9f, 2, body, tip, full);
    }
    // the last-resort draw reaches every face on purpose: four level arms and
    // one straight up
    if (full) {
        for (int k = 0; k < 4; ++k)
            plLine(c, cx, cy, 3.5f, cx + float(kCard[k][0]) * (SX * 0.5f - 0.3f), cy + float(kCard[k][1]) * (SY * 0.5f - 0.3f),
                   5.5f, 0.5f, tip, tip, -1);
        plLine(c, cx, cy, 3.0f, cx, cy, float(SZ) - 0.5f, 0.6f, body, tip, SZ - 3);
    }
    return c.mo;
}

// -- 2: MORELS --------------------------------------------------------------------
struct PlMorel {
    float cx, cy;
    int h;          // total height, voxels
    float R;        // cap radius at its widest
    float ph;       // the honeycomb's phase
};
inline void plStampMorel(PlCanvas &c, const PlMorel &m, bool full, uint8_t stem0, uint8_t stem1, uint8_t ridge,
                         uint8_t ridge2, uint8_t pit, uint32_t tex) {
    const int zc = std::max(2, int(float(m.h) * 0.4f));   // where the cap begins
    const int nV = std::max(5, int(m.R * 1.6f));            // vertical ridges round the cap
    for (int z = 0; z < m.h; ++z) {
        for (int y = 0; y < c.mo.sy; ++y)
            for (int x = 0; x < c.mo.sx; ++x) {
                const float dx = float(x) + 0.5f - m.cx, dy = float(y) + 0.5f - m.cy;
                const float d = std::sqrt(dx * dx + dy * dy);
                if (z < zc) {
                    // THE STEM: stout, a little swollen at the foot, granular
                    const float t = float(z) / float(zc);
                    const float rs = m.R * (0.62f - 0.12f * t) + (z == 0 ? 0.4f : 0.0f);
                    if (d > rs) continue;
                    c.set(x, y, z, plHashUnit(x, y, z, tex) < 0.3f ? stem1 : stem0);
                    continue;
                }
                // THE CAP: conical, blunt at the tip -- widest where it joins
                // the stem, narrowing to a rounded point
                const float t = float(z - zc) / float(std::max(1, m.h - 1 - zc));
                const float rad = m.R * std::pow(std::max(0.0f, 1.0f - std::pow(t, 1.9f)), 0.55f) * (1.0f - 0.25f * t);
                if (d > rad + 0.25f) continue;
                // THE HONEYCOMB: meandering vertical ridges, and cross-ridges at
                // heights that differ from one gap between ridges to the next
                const float a = std::atan2(dy, dx) + 0.35f * std::sin(float(z) * 0.45f + m.ph);
                const float sector = (a + kPi) / (2.0f * kPi) * float(nV);
                const int si = int(std::floor(sector));
                const float fs = sector - float(si);
                const float rowH = 2.2f + 1.3f * plHashUnit(si, 0, 0, tex ^ 0x3A1u);
                const float off = 3.0f * plHashUnit(si, 1, 0, tex ^ 0x3A2u);
                const float fr = std::fmod(float(z - zc) + off, rowH) / rowH;
                const bool onRidge = fs < 0.22f || fs > 0.9f || fr < 0.28f || z == m.h - 1;
                const bool surface = d > rad - 1.1f;
                if (surface && !onRidge) {
                    // a PIT: carved one voxel in -- the relief is the morel
                    if (!full && d > rad - 0.6f) continue;
                    c.set(x, y, z, pit);
                    continue;
                }
                c.set(x, y, z, onRidge && surface ? (plHashUnit(x, y, z, tex) < 0.35f ? ridge2 : ridge) : pit);
            }
    }
    // the blunt tip: the cone closes on a voxel, not on nothing
    const int tx = int(std::floor(m.cx)), ty = int(std::floor(m.cy));
    c.set(tx, ty, m.h - 1, ridge);
    c.set(tx, ty, m.h - 2, ridge);
}
inline VoxModel plMorels(PlRng &r, bool full) {
    const int SX = 23, SY = 24, SZ = 21;
    PlCanvas c(SX, SY, SZ);
    const uint8_t ridge = c.add(PlRole::Bloom, {196, 162, 108}, &r, 8);
    const uint8_t ridge2 = c.add(PlRole::Bloom, {214, 184, 128}, &r, 8);
    const uint8_t pit = c.add(PlRole::Bloom, {98, 66, 40}, &r, 6);
    const uint8_t stem0 = c.add(PlRole::Pale, {228, 218, 196}, &r, 4);
    const uint8_t stem1 = c.add(PlRole::Pale, {208, 198, 176}, &r, 4);
    const uint32_t tex = uint32_t(r.next());
    std::vector<PlMorel> ms;
    // the tall one near the middle...
    ms.push_back({SX * 0.5f + r.range(-1.5f, 1.5f), SY * 0.5f + r.range(-1.5f, 1.5f), SZ, r.range(4.2f, 4.8f),
                  r.range(0.0f, 6.28f)});
    // ...and one against each face, shorter, so the cluster fills its box
    for (int k = 0; k < 4; ++k) {
        PlMorel m;
        m.R = full ? 3.5f : r.range(3.2f, 3.9f);
        m.h = full ? 12 : r.irange(10, 16);
        const float along = full ? 0.5f : r.range(0.3f, 0.7f);
        switch (k) {
            case 0: m.cx = m.R - 0.3f, m.cy = SY * along; break;
            case 1: m.cx = SX - m.R + 0.3f, m.cy = SY * (1.0f - along); break;
            case 2: m.cx = SX * along, m.cy = m.R - 0.3f; break;
            default: m.cx = SX * (1.0f - along), m.cy = SY - m.R + 0.3f; break;
        }
        m.ph = r.range(0.0f, 6.28f);
        ms.push_back(m);
    }
    for (const PlMorel &m : ms) plStampMorel(c, m, full, stem0, stem1, ridge, ridge2, pit, tex);
    // a patch of pale mycelium ties the foot of the cluster together
    for (int y = 0; y < SY; ++y)
        for (int x = 0; x < SX; ++x) {
            const float dx = float(x) + 0.5f - SX * 0.5f, dy = float(y) + 0.5f - SY * 0.5f;
            if (dx * dx + dy * dy <= 3.2f * 3.2f && !c.get(x, y, 0)) c.set(x, y, 0, stem1);
        }
    return c.mo;
}

// =============================================================================
// THE SWAMP'S BROWN MUSHROOM -- A BOLETE, AT THREE AGES (2026-09-28).
//
// (user: "double the rate of the mushrooms in the swamp. also generate a brown
//  mushroom in the swamp.")
//
// The bottomland's common brown mushroom is a BOLETE: oaks line the ridges of
// the Atchafalaya and the boletes are mycorrhizal with them. What reads at
// this scale: a chestnut-brown cap, paler toward the rim; no gills but a
// cream-to-olive PORE face under it; a fat pale STEM, swollen at the foot,
// with a darker net (the reticulation) on its upper part.
//
//   0  BUTTON  8x8x7     a near-round cap on a club of a stem
//   1  MATURE  12x12x11  a convex cap, the pore face flat under it
//   2  OLD     23x24x21  broad and flattening, the rim cracked and paler
//
// The fly agaric's three boxes exactly, so the scatter's size draw, sink and
// spacing hold for it unchanged. Cap = BLOOM band (brown is chromatic), pores
// and stem = PALE.
// =============================================================================
inline VoxModel plBolete(PlRng &r, bool full, int age) {
    const int SX = age == 0 ? 8 : age == 1 ? 12 : 23;
    const int SY = age == 0 ? 8 : age == 1 ? 12 : 24;
    const int SZ = age == 0 ? 7 : age == 1 ? 11 : 21;
    PlCanvas c(SX, SY, SZ);
    const uint8_t cap[3] = {c.add(PlRole::Bloom, {112, 70, 40}, &r, 8), c.add(PlRole::Bloom, {132, 84, 50}, &r, 8),
                            c.add(PlRole::Bloom, {96, 60, 34}, &r, 6)};
    const uint8_t rim = c.add(PlRole::Bloom, {160, 114, 72}, &r, 6);
    const uint8_t pore = c.add(PlRole::Pale, {222, 210, 170}, &r, 4);
    const uint8_t stem = c.add(PlRole::Pale, {214, 198, 164}, &r, 4);
    const uint8_t net = c.add(PlRole::Pale, {184, 168, 134}, &r, 4);
    const float cx = SX * 0.5f, cy = SY * 0.5f;
    // THE STEM: swollen at the foot, a club on the button
    const int capBase = age == 0 ? 2 : age == 1 ? 5 : 10;
    const float stemR = age == 0 ? 1.6f : age == 1 ? 1.8f : 3.2f;
    const float bulbR = stemR * (age == 0 ? 1.35f : 1.5f);
    for (int z = 0; z <= capBase; ++z) {
        const float t = float(z) / float(std::max(1, capBase));
        const float R = bulbR + (stemR - bulbR) * t;
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - cy;
                if (dx * dx + dy * dy > R * R) continue;
                const bool reticle = t > 0.4f && ((x + y + z) % 3 == 0) && dx * dx + dy * dy > (R - 1.0f) * (R - 1.0f);
                c.set(x, y, z, reticle ? net : stem);
            }
    }
    // THE CAP: a dome over the full box, the pore face flat underneath
    const int capH = SZ - 1 - capBase;
    const uint32_t tex = uint32_t(r.next());
    for (int z = capBase; z < SZ; ++z) {
        const float t = float(z - capBase) / float(std::max(1, capH));
        // round on the button, flattening with age
        const float shape = age == 0 ? 0.92f : age == 1 ? 0.88f : 0.8f;
        const float f = std::sqrt(std::max(0.0f, 1.0f - t * t * shape));
        const float rx = SX * 0.5f * f, ry = SY * 0.5f * f;
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const float dx = (float(x) + 0.5f - cx) / std::max(0.5f, rx), dy = (float(y) + 0.5f - cy) / std::max(0.5f, ry);
                const float d2 = dx * dx + dy * dy;
                if (d2 > 1.0f) continue;
                // the old cap's rim cracks: a few voxels missing at the edge
                if (age == 2 && !full && d2 > 0.82f && t < 0.2f && ((plMix(tex, uint32_t(x * 31 + y), 7u) & 7u) == 0u)) continue;
                uint8_t v;
                if (z == capBase && d2 < 0.9f) v = pore;             // the pore face
                else if (d2 > 0.7f && t < 0.35f) v = rim;            // the paler rim
                else v = cap[int(plMix(tex, uint32_t(x + y * 64 + z * 4096), 3u) % 3u)];
                c.set(x, y, z, v);
            }
    }
    return c.mo;
}

// =============================================================================
// THE FOREST FLOOR'S MUSHROOMS, MANY OF EACH (2026-10-11).
//
// (user: "could you actually just procedurally generate organic red mushroom
//  with lots of variety between them" + "also generate brown mushrooms as well"
//  -- in place of the Salt Point scan, which stays behind V2_MUSHROOM_SCAN=1.)
//
// Four species that fruit under the Sierra's conifers (all mycorrhizal with the
// pines and firs, but the honey mushroom, which lives ON them):
//
//   FLY AGARIC  Amanita muscaria var. flavivolvata -- red; see plFlyAgaric for
//               the anatomy. Here at ANY age (t 0..1: globose button -> convex
//               -> upturned plate), any size, with its own lean, wave, warts
//               (crowded/scattered/washed off; white or the variety's yellowish
//               cream), ring (whole, slack, torn, gone), ruffs, splits and bites.
//   SPRING KING Boletus rex-veris -- "pinkish to brownish, with an orange-red
//               tinge", convex; a large SWOLLEN stem; pores white going yellow
//               then olive; under pines and firs, 3,000-7,000 ft, May-June
//               (Wikipedia). A bun on a club; old caps crack (areolate).
//   SLIPPERY    Suillus brevipes, "stubby-stalk" -- cap 5-10 cm, deep brown to
//   JACK        reddish-brown fading to tan, sticky; stipe 2-6 cm x 1-2 cm, short
//               for the cap, white to pale yellow; pores pale yellow going olive;
//               with lodgepole and ponderosa pines (Wikipedia). A wide cap low
//               over a stub, a wet shine on it.
//   HONEY TUFT  Armillaria -- honey-brown caps darker and scaly at the middle,
//               cream gills, a ring, in TUFTS of several from one base at the foot
//               of a living or dead conifer.
//
// At the game's scale, as the fly agaric's three boxes were: a cap from about
// half a metre to two metres across. Every model tight in its box, standing on
// its middle, nothing floating (plantGenSelfCheck) -- drawn on a roomy canvas
// and cropped. Caps BLOOM, whites PALE, as every mushroom here.
// =============================================================================
enum PlShroom { kShFlyAgaric = 0, kShKingBolete, kShSlipperyJack, kShHoneyTuft, kShKinds };
inline constexpr int kShVariants[kShKinds] = {24, 12, 12, 10};
// THE STEM RINGS (the fly agaric's skirt, the honey tuft's annulus): OFF (user 2026-10-11, "can you remove that")
inline constexpr bool kShroomRings = false;
inline const char *plShroomName(int k) {
    static const char *n[kShKinds] = {"fly agaric", "spring king", "slippery jack", "honey tuft"};
    return (k >= 0 && k < kShKinds) ? n[k] : "?";
}

// A colour into the band its own hue puts it in (no greens here).
inline uint8_t plAddAuto(PlCanvas &c, PlRgb rgb, PlRng *jit = nullptr, int amt = 0) {
    return c.add(plIsChromatic(rgb.r, rgb.g, rgb.b) ? PlRole::Bloom : PlRole::Pale, rgb, jit, amt);
}
inline PlRgb plMixRgb(PlRgb a, PlRgb b, float t) {
    return {int(std::lround(a.r + (b.r - a.r) * t)), int(std::lround(a.g + (b.g - a.g) * t)), int(std::lround(a.b + (b.b - a.b) * t))};
}
// Trim the canvas to what is drawn (plantGenSelfCheck wants every face touched).
inline VoxModel plCropModel(const VoxModel &m) {
    int x0 = m.sx, y0 = m.sy, z0 = m.sz, x1 = -1, y1 = -1, z1 = -1;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (m.at(x, y, z)) x0 = std::min(x0, x), y0 = std::min(y0, y), z0 = std::min(z0, z), x1 = std::max(x1, x), y1 = std::max(y1, y), z1 = std::max(z1, z);
    if (x1 < 0) return m;
    VoxModel o;
    o.sx = x1 - x0 + 1, o.sy = y1 - y0 + 1, o.sz = z1 - z0 + 1;
    o.pal = m.pal;
    o.m.assign(size_t(o.sx) * size_t(o.sy) * size_t(o.sz), 0);
    for (int z = 0; z < o.sz; ++z)
        for (int y = 0; y < o.sy; ++y)
            for (int x = 0; x < o.sx; ++x) o.m[size_t(x) + size_t(y) * o.sx + size_t(z) * o.sx * o.sy] = m.at(x + x0, y + y0, z + z0);
    return o;
}
// A BITE out of a cap's margin (a slug's, a squirrel's): a ball of air at the rim.
inline void plBite(PlCanvas &c, float bx, float by, float bz, float br) {
    for (int z = int(bz - br) - 1; z <= int(bz + br) + 1; ++z)
        for (int y = int(by - br) - 1; y <= int(by + br) + 1; ++y)
            for (int x = int(bx - br) - 1; x <= int(bx + br) + 1; ++x) {
                const float dx = float(x) + 0.5f - bx, dy = float(y) + 0.5f - by, dz = float(z) + 0.5f - bz;
                if (dx * dx + dy * dy + dz * dz < br * br) c.set(x, y, z, 0);
            }
}
inline float plLerp(float a, float b, float t) { return a + (b - a) * t; }
inline float plSmooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// -- THE FLY AGARIC AT ANY AGE ------------------------------------------------
// THE LOOK PICKED (user 2026-10-11: "use this image 0_forest_mushrooms_generated over the other one"):
// these stems -- stout, a big ruffed bulb -- and this ramp; a slimmer-stemmed, redder pass was tried
// (recordings/1_forest_mushrooms_generated_v2) and not taken.
// t: 0 the button just out of its egg .. 1 the old upturned plate. size 0..1.
inline VoxModel plFlyAgaricAny(PlRng &r, bool full, float t, float size) {
    const float sm = plSmooth(t);
    // the cap: a button ~4-7 across, a grown cap ~11-22
    const float capD = std::max(4.0f, plLerp(plLerp(4.0f, 7.0f, size), plLerp(11.0f, 22.0f, size), sm) * r.range(0.9f, 1.1f));
    const int zb = std::max(2, int(std::lround(plLerp(plLerp(2.0f, 3.0f, size), plLerp(8.0f, 16.0f, size), sm) * r.range(0.8f, 1.25f))));
    // thickness: globose, convex, then a lens
    const float capH = std::max(2.0f, capD * (t < 0.3f ? plLerp(0.72f, 0.5f, t / 0.3f) : plLerp(0.5f, 0.24f, (t - 0.3f) / 0.7f)));
    const float dish = full ? 0.0f : t < 0.25f ? -plLerp(1.3f, 0.4f, t / 0.25f) * r.range(0.8f, 1.1f) : t < 0.6f ? r.range(-0.4f, 0.4f) : plLerp(0.6f, 2.2f, (t - 0.6f) / 0.4f) * r.range(0.8f, 1.15f);
    const int pad = 4;
    const int SX = int(std::ceil(capD)) + 2 * pad, SY = SX;
    const int zt = zb + int(std::lround(capH));
    const int SZ = zt + 4 + int(std::ceil(std::fabs(dish) * 1.5f));
    PlCanvas c(SX, SY, SZ);
    // THE REDS: a ramp crown -> margin, its start deeper on the young, washed on the old, and
    // each model's own cast (a crimson one, a scarlet one, an orange-red one in the sun)
    const float cast = r.range(-1.0f, 1.0f);
    const float wash = t > 0.65f ? r.range(0.0f, 1.0f) * (t - 0.65f) / 0.35f : 0.0f;
    const int nRed = 5;
    uint8_t red[5] = {};
    bool isRed[256] = {};
    for (int i = 0; i < nRed; ++i) {
        const float f = std::clamp(float(i) / 4.0f * 0.85f + 0.1f * cast + 0.4f * wash - (t < 0.2f ? 0.15f : 0.0f), 0.0f, 1.0f) * 5.0f;
        const int a = std::min(4, int(f));
        red[i] = c.add(PlRole::Bloom, plMixRgb(kAgRed[a], kAgRed[a + 1], f - float(a)), &r, 6);
        isRed[red[i]] = true;
    }
    const uint8_t wt = c.add(PlRole::Pale, kAgWhite), sh = c.add(PlRole::Pale, kAgShade), gp = c.add(PlRole::Pale, kAgGap),
                  cr = c.add(PlRole::Pale, kAgCream), so = c.add(PlRole::Pale, kAgSoil);
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f;

    // THE STEM: tapering up from a bulb ringed with the veil's ruffs; a grown one curves
    const float rs = std::max(1.0f, capD * r.range(0.09f, 0.13f) + 0.4f);
    const float leanAmt = full ? 0.0f : sm * r.range(0.3f, 1.6f) * (capD / 14.0f);
    const float la = r.range(0.0f, 2.0f * kPi);
    const float lx = std::cos(la) * leanAmt, ly = std::sin(la) * leanAmt;
    auto stemAt = [&](int z, float *sxo, float *syo) {
        const float bend = std::sin(0.5f * kPi * float(z) / float(zb));   // the foot stays put, the top swings out
        *sxo = cx + lx * bend, *syo = cy + ly * bend;
    };
    const int nBulb = std::min(zb - 1, std::max(1, int(std::lround(plLerp(2.0f, 6.0f, sm) * (capD / 16.0f) + 1.0f))));
    const float bulbAdd = rs * r.range(0.45f, 0.9f);
    for (int z = 0; z < zb; ++z) {
        const float tz = float(z) / float(zb);
        float rad = rs * (1.0f + 0.18f * (1.0f - tz));
        const bool bulb = z < nBulb, ruff = bulb && (z & 1) == 1;
        if (bulb) rad += bulbAdd * (1.0f - 0.5f * float(z) / float(nBulb)) + (ruff ? 0.35f : 0.0f);
        if (z == zb - 1 && t > 0.2f) rad += 0.3f;
        float scx, scy;
        stemAt(z, &scx, &scy);
        plDisc(c, scx, scy, rad, z, [&](int x, int y, int zz, float u) -> uint8_t {
            const float n = plHashUnit(x, y, zz, tex ^ 0x57E3u);
            if (bulb) {
                if (zz == 0 && u > 0.6f && n < 0.45f) return so;
                if (ruff && u > 0.7f) return n < 0.6f ? cr : wt;
                return n < 0.15f ? sh : wt;
            }
            return plHashUnit(x, y, zz / 3, tex ^ 0xF1B3u) < 0.16f ? sh : wt;
        });
    }
    // THE RING: on a grown stem most of the time -- tight, slack, torn, or rained off.
    // NOT DRAWN (user 2026-10-11: "these mushroom have a ring in the middle of the stem? can you remove
    // that"): kShroomRings false. Its draws are still taken, so every other part of each model stays
    // exactly the look picked (recordings/0_forest_mushrooms_generated).
    if (t > 0.22f && (full || r.chance(0.85f)) && zb >= 4) {
        const int zr = zb - 1 - (t > 0.6f ? r.irange(1, std::max(1, zb / 4)) : 0);
        const int nHang = t > 0.6f ? 2 : 1;
        const float ringW = rs * r.range(0.7f, 1.3f) + (t > 0.6f ? 0.8f : 0.2f);
        const float ringPh = r.range(0.0f, 2.0f * kPi);
        const float torn = (!full && t > 0.6f) ? r.range(0.0f, 0.5f) : 0.0f;
        for (int j = 0; j <= nHang; ++j) {
            const int z = zr - j;
            if (z < nBulb) break;
            float scx, scy;
            stemAt(z, &scx, &scy);
            const float outer = rs + ringW + (t > 0.6f ? 0.25f * float(j) : -0.1f * float(j));
            for (int y = 0; y < SY; ++y)
                for (int x = 0; x < SX; ++x) {
                    const float dx = float(x) + 0.5f - scx, dy = float(y) + 0.5f - scy;
                    const float d = std::sqrt(dx * dx + dy * dy), a = std::atan2(dy, dx);
                    const float o = outer + 0.35f * std::sin(3.0f * a + ringPh + float(j));
                    if (d > o || (j > 0 && d < o - 1.1f) || (j > 0 && c.get(x, y, z))) continue;
                    if (j == nHang && plHashUnit(x, y, z, tex ^ 0x7EA2u) < torn) continue;
                    if (kShroomRings) c.set(x, y, z, d > o - 1.0f && (j == nHang || plHashUnit(x, y, z, tex ^ 0x21u) < 0.3f) ? cr : wt);
                }
        }
    }
    // THE CAP, over the stem's top
    float tcx, tcy;
    stemAt(zb, &tcx, &tcy);
    PlCap k{tcx, tcy, capD * 0.5f, capD * 0.5f * r.range(0.9f, 1.1f), zb, zt, 2.0f, 0.0f, r.range(0.0f, 2.0f * kPi)};
    k.seed = uint32_t(r.next());
    k.pw = t < 0.25f ? r.range(1.6f, 1.9f) : t < 0.6f ? r.range(2.1f, 2.9f) : r.range(1.8f, 2.3f);
    k.dish = dish;
    if (!full) {
        const float ta = r.range(0.0f, 2.0f * kPi), lean = r.range(0.0f, 0.9f) * (0.4f + sm);
        k.tiltX = std::cos(ta) * lean, k.tiltY = std::sin(ta) * lean;
        k.wave = r.range(0.1f, 0.9f) * (0.3f + sm), k.wavePh = r.range(0.0f, 2.0f * kPi);
        k.bump = r.range(0.3f, 1.0f), k.lump = r.range(0.03f, 0.11f);
    }
    const int nGill = std::max(12, int(capD * 1.5f));
    const int nSplit = (full || t < 0.6f) ? 0 : r.irange(0, 3);
    float splitA[3];
    for (float &s : splitA) s = r.range(-kPi, kPi);
    const float fadeCut = r.range(0.55f, 0.75f);
    plStampCap(c, k, [&](int x, int y, int z, float, float, bool under) -> uint8_t {
        const float dx = float(x) + 0.5f - k.cx, dy = float(y) + 0.5f - k.cy, a = std::atan2(dy, dx);
        const float rr = plCapU(k, x, y);
        const float n = plHashUnit(x, y, z, tex ^ 0xA6A6u);
        for (int s = 0; s < nSplit; ++s) {
            float da = std::fabs(a - splitA[s]);
            if (da > kPi) da = 2.0f * kPi - da;
            if (rr > 0.78f && da * rr * k.rx < 0.35f + 3.0f * (rr - 0.78f)) return 0;
        }
        if (under) {
            if (t < 0.18f) return rr > 0.86f ? red[nRed - 1] : (n < 0.2f ? sh : wt);   // the veil, still whole
            if (rr < 0.26f) return gp;
            const float per = float(rr > 0.6f ? 2 * nGill : nGill) * (a + kPi) / (2.0f * kPi);
            return per - std::floor(per) < 0.55f ? (n < 0.12f ? cr : wt) : (n < 0.5f ? gp : sh);
        }
        float tt = rr + 0.2f * (n - 0.5f);
        if (wash > 0.0f && plHashUnit(x / 3, y / 3, 7, tex ^ 0x2A1Du) > fadeCut) tt += 0.25f * wash + 0.1f;
        tt = std::pow(std::clamp(tt, 0.0f, 1.2f), 1.8f);
        int i = std::clamp(int(std::floor(tt * (float(nRed) - 0.4f))), 0, nRed - 1);
        if (t > 0.3f && rr > 0.84f && std::sin(a * float(nGill)) > 0.55f) i = std::min(i + 1, nRed - 1);
        return red[i];
    }, full);
    // THE WARTS: crowded on the young, scattered, then rained off from the margin in; white or
    // the western variety's cream; some standing up a voxel. One in five is washed nearly clean.
    const bool washed = !full && t > 0.4f && r.chance(0.2f);
    const float wg = plLerp(1.6f, 2.9f, sm) * r.range(0.9f, 1.2f);
    const float wr = plLerp(0.85f, 1.0f, sm);
    const float wp = (washed ? 0.12f : 1.0f) * plLerp(0.92f, 0.45f, sm) * r.range(0.8f, 1.1f);
    const float wTall = t < 0.15f ? 0.0f : r.range(0.15f, 0.5f);
    const float wCream = r.range(0.1f, 0.7f) * (1.0f - 0.5f * sm);
    struct Raise {
        int x, y, z;
        uint8_t e;
    };
    std::vector<Raise> proud;
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const uint8_t here = c.get(x, y, z);
                if (!here || !isRed[here]) continue;
                const bool top = !c.get(x, y, z + 1);
                if (!(top || !c.get(x + 1, y, z) || !c.get(x - 1, y, z) || !c.get(x, y + 1, z) || !c.get(x, y - 1, z))) continue;
                const float rr = plCapU(k, x, y);
                if (t > 0.2f && rr > 0.92f) continue;
                uint32_t cell = 0;
                const float d = plWorley(float(x) + 0.5f, float(y) + 0.5f, float(z) + 0.5f, wg, tex ^ 0xBA75u, &cell);
                const float pick = float(cell >> 8) * (1.0f / 16777216.0f);
                const float p = t > 0.6f ? wp * std::clamp(1.3f - rr, 0.0f, 1.0f) : wp;
                if (pick >= p || d >= wr * (1.0f - 0.3f * rr)) continue;
                const uint8_t e = float(cell & 255u) / 255.0f < wCream ? cr : wt;
                c.set(x, y, z, e);
                if (top && d < 0.62f && z + 1 < SZ && pick < p * wTall) proud.push_back({x, y, z + 1, e});
            }
    for (const Raise &w : proud) c.set(w.x, w.y, w.z, w.e);
    // A BITE or two out of the margin, now and then
    if (!full && t > 0.3f && r.chance(0.3f)) {
        const int nb = r.irange(1, 2);
        for (int b = 0; b < nb; ++b) {
            const float a = r.range(0.0f, 2.0f * kPi), br = r.range(1.0f, 1.8f) * std::max(1.0f, capD / 12.0f);
            plBite(c, k.cx + std::cos(a) * k.rx * 0.95f, k.cy + std::sin(a) * k.ry * 0.95f, float(zb) + 0.5f * capH, br);
        }
    }
    return plCropModel(c.mo);
}

// -- THE SPRING KING (Boletus rex-veris) and THE SLIPPERY JACK (Suillus brevipes) --
// One grower, two species: a bun of a cap on a stem, a PORE face under it (no gills).
// king: the stem a fat swollen club with a pale net, the cap reddish-brown, cracking when old.
// jack: the stem a short stub, the cap wide, low and dark, wet-shining.
inline VoxModel plBoleteAny(PlRng &r, bool full, bool king, float t, float size) {
    const float sm = plSmooth(t);
    const float capD = std::max(4.0f, (king ? plLerp(plLerp(4.0f, 6.0f, size), plLerp(10.0f, 18.0f, size), sm)
                                            : plLerp(plLerp(5.0f, 7.0f, size), plLerp(9.0f, 15.0f, size), sm)) * r.range(0.9f, 1.1f));
    const int zb = king ? std::max(2, int(std::lround(plLerp(plLerp(2.0f, 4.0f, size), plLerp(5.0f, 10.0f, size), sm) * r.range(0.85f, 1.2f))))
                        : std::max(1, int(std::lround(plLerp(1.0f, plLerp(2.0f, 4.0f, size), sm) * r.range(0.8f, 1.3f))));
    const float capH = std::max(2.0f, capD * (king ? plLerp(0.62f, 0.4f, sm) : plLerp(0.5f, 0.28f, sm)));
    const int pad = 4;
    const int SX = int(std::ceil(capD)) + 2 * pad, SY = SX;
    const int zt = zb + int(std::lround(capH));
    const float dish = full ? 0.0f : t > 0.6f ? r.range(0.0f, 1.2f) : r.range(-0.6f, 0.2f);
    const int SZ = zt + 4 + int(std::ceil(std::fabs(dish) * 1.5f));
    PlCanvas c(SX, SY, SZ);
    // THE COLOURS, crown to margin; the jack fades to tan with age, the king's old cap goes paler
    PlRgb a0, a1, a2;
    if (king) {
        a0 = {136, 70, 46}, a1 = {164, 92, 60}, a2 = {190, 128, 92};   // reddish brown, pinkish-tan margin
        if (r.chance(0.4f)) a0 = {150, 62, 40}, a1 = {178, 86, 52};     // the orange-red tinge
    } else {
        a0 = {84, 46, 28}, a1 = {104, 60, 34}, a2 = {130, 82, 46};      // deep chocolate brown
        if (r.chance(0.35f)) a0 = {104, 48, 30}, a1 = {126, 62, 38};    // reddish-brown
    }
    const PlRgb faded = king ? PlRgb{196, 150, 112} : PlRgb{176, 136, 86};
    const float fade = t > 0.55f ? r.range(0.0f, 0.6f) * (t - 0.55f) / 0.45f : 0.0f;
    const uint8_t cap0 = c.add(PlRole::Bloom, plMixRgb(a0, faded, fade), &r, 8), cap1 = c.add(PlRole::Bloom, plMixRgb(a1, faded, fade), &r, 8),
                  cap2 = c.add(PlRole::Bloom, plMixRgb(a2, faded, fade * 0.6f), &r, 6);
    const uint8_t shine = c.add(PlRole::Bloom, plMixRgb(a1, PlRgb{214, 170, 130}, 0.45f));
    const uint8_t crack = plAddAuto(c, {222, 206, 180});
    // pores: white young, yellow, then olive-yellow (never green-dominant)
    const PlRgb poreYoung = king ? PlRgb{234, 228, 214} : PlRgb{232, 214, 140};
    const PlRgb poreOld = king ? PlRgb{196, 178, 92} : PlRgb{186, 166, 74};
    const uint8_t pore = plAddAuto(c, plMixRgb(poreYoung, poreOld, std::clamp(sm * r.range(0.6f, 1.2f), 0.0f, 1.0f)), &r, 4);
    const uint8_t poreDk = plAddAuto(c, plMixRgb(poreYoung, poreOld, std::clamp(sm + 0.3f, 0.0f, 1.0f)), &r, 4);
    const uint8_t stem = king ? plAddAuto(c, {222, 208, 182}, &r, 4) : plAddAuto(c, {230, 218, 176}, &r, 4);
    const uint8_t net = king ? plAddAuto(c, {244, 238, 226}) : plAddAuto(c, {150, 104, 62});   // the king's white net; the jack's dots
    const uint8_t dirt = plAddAuto(c, {150, 122, 92});
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f;
    // THE STEM
    const float stemR = std::max(1.0f, capD * (king ? r.range(0.17f, 0.24f) : r.range(0.1f, 0.14f)) + 0.3f);
    const float club = king ? stemR * plLerp(0.9f, 0.45f, sm) * r.range(0.8f, 1.2f) : 0.0f;   // a young king is mostly stem
    const float leanAmt = full ? 0.0f : sm * r.range(0.0f, 0.9f) * (capD / 14.0f);
    const float la = r.range(0.0f, 2.0f * kPi);
    const float lx = std::cos(la) * leanAmt, ly = std::sin(la) * leanAmt;
    for (int z = 0; z <= zb; ++z) {
        const float tz = float(z) / float(std::max(1, zb));
        const float rad = stemR + club * std::sin(kPi * std::min(1.0f, 0.25f + 0.75f * tz)) * (1.0f - 0.6f * tz) + (z == 0 ? 0.3f : 0.0f);
        const float bend = std::sin(0.5f * kPi * tz);
        plDisc(c, cx + lx * bend, cy + ly * bend, rad, z, [&](int x, int y, int zz, float u) -> uint8_t {
            const float n = plHashUnit(x, y, zz, tex ^ 0x5B1Eu);
            if (zz == 0 && u > 0.55f && n < 0.5f) return dirt;
            if (u > 0.7f && tz > 0.35f && (king ? ((x + y + zz) % 3 == 0) : n < 0.18f)) return net;
            return stem;
        });
    }
    // THE CAP
    PlCap k{cx + lx, cy + ly, capD * 0.5f, capD * 0.5f * r.range(0.88f, 1.1f), zb, zt, king ? r.range(2.3f, 3.2f) : r.range(2.4f, 3.4f), 0.0f,
            r.range(0.0f, 2.0f * kPi)};
    k.seed = uint32_t(r.next());
    k.dish = dish;
    if (!full) {
        const float ta = r.range(0.0f, 2.0f * kPi), lean = r.range(0.0f, 0.8f);
        k.tiltX = std::cos(ta) * lean, k.tiltY = std::sin(ta) * lean;
        k.wave = r.range(0.0f, 0.6f) * (0.3f + sm), k.wavePh = r.range(0.0f, 2.0f * kPi);
        k.bump = r.range(0.2f, 0.8f), k.lump = r.range(0.02f, 0.08f);
    }
    const bool cracked = king && !full && t > 0.65f && r.chance(0.6f);
    const float shineAmt = king ? 0.0f : r.range(0.05f, 0.16f);
    plStampCap(c, k, [&](int x, int y, int z, float, float h, bool under) -> uint8_t {
        const float rr = plCapU(k, x, y);
        const float n = plHashUnit(x, y, z, tex ^ 0xB07Eu);
        if (under) return rr > 0.93f ? cap2 : (n < 0.3f ? poreDk : pore);
        // ARE0LATE: an old king's top cracks into a pale net of fissures
        if (cracked && h > 0.5f) {
            uint32_t cell = 0;
            const float d1 = plWorley(float(x) + 0.5f, float(y) + 0.5f, 0.5f, 2.2f, tex ^ 0xC4Au, &cell);
            uint32_t cell2 = 0;
            const float d2 = plWorley(float(x) + 1.6f, float(y) + 0.9f, 0.5f, 2.2f, tex ^ 0xC4Au, &cell2);
            if (std::fabs(d1 - d2) < 0.25f && rr < 0.85f) return crack;
        }
        // the JACK's slime catches the light in a few soft patches on the top
        if (shineAmt > 0.0f && h > 0.6f && plHashUnit(x / 2, y / 2, 3, tex ^ 0x5417u) < shineAmt) return shine;
        const float tt = rr + 0.25f * (n - 0.5f);
        return tt < 0.45f ? cap0 : tt < 0.85f ? cap1 : cap2;
    }, full);
    if (!full && t > 0.3f && r.chance(0.35f)) {   // a slug's bite
        const float a = r.range(0.0f, 2.0f * kPi), br = r.range(1.0f, 1.7f) * std::max(1.0f, capD / 12.0f);
        plBite(c, k.cx + std::cos(a) * k.rx * 0.95f, k.cy + std::sin(a) * k.ry * 0.95f, float(zb) + 0.4f * capH, br);
    }
    return plCropModel(c.mo);
}

// -- THE HONEY TUFT (Armillaria): several from one base, curving out ------------
inline VoxModel plHoneyTuft(PlRng &r, bool full, float t, float size) {
    const int n = full ? 3 : r.irange(3, 3 + int(std::lround(4.0f * size)));
    const float spread = plLerp(2.0f, 5.0f, size);
    const float capMax = plLerp(plLerp(3.0f, 4.0f, size), plLerp(5.0f, 8.0f, size), plSmooth(t));
    const int pad = int(std::ceil(spread + capMax)) + 3;
    const int SX = 2 * pad, SY = SX, SZ = int(std::ceil(plLerp(6.0f, 13.0f, size))) + 8;
    PlCanvas c(SX, SY, SZ);
    const PlRgb hon0 = {190, 138, 66}, hon1 = {170, 116, 52}, hon2 = {206, 162, 92}, scale = {112, 74, 40};
    const uint8_t h0 = c.add(PlRole::Bloom, hon0, &r, 10), h1 = c.add(PlRole::Bloom, hon1, &r, 10), h2 = c.add(PlRole::Bloom, hon2, &r, 8),
                  sc = c.add(PlRole::Bloom, scale, &r, 6);
    const uint8_t gill = plAddAuto(c, {232, 220, 194}, &r, 4), gillDk = plAddAuto(c, {204, 186, 150}, &r, 4);
    const uint8_t stem = plAddAuto(c, {214, 196, 160}, &r, 4), stemDk = plAddAuto(c, {150, 116, 80}, &r, 4);
    const uint8_t ring = plAddAuto(c, {240, 232, 214});
    const uint32_t tex = uint32_t(r.next());
    const float cx = SX * 0.5f, cy = SY * 0.5f;
    // THE BASE: one knot of stems in the ground
    for (int z = 0; z < 2; ++z) plDisc(c, cx, cy, 1.6f - 0.3f * float(z), z, [&](int, int, int, float) { return stemDk; });
    const float a0 = r.range(0.0f, 2.0f * kPi);
    for (int i = 0; i < n; ++i) {
        // the middle ones tallest, the outer ones leaning out further and lower
        const float a = a0 + 2.0f * kPi * (float(i) + r.range(-0.25f, 0.25f)) / float(n);
        const float out = (full ? 0.6f : r.range(0.35f, 1.0f)) * spread;
        const float h = plLerp(plLerp(5.0f, 7.0f, size), plLerp(9.0f, 13.0f, size), 1.0f - out / (spread + 1e-3f)) * r.range(0.8f, 1.1f);
        const float ex = cx + std::cos(a) * out, ey = cy + std::sin(a) * out;
        const float capD = std::max(3.0f, capMax * r.range(0.6f, 1.0f));
        const float sr = std::max(0.75f, capD * 0.14f + 0.35f);
        // the stem: out from the knot and up, curving (a quarter sine out, straight up at the top)
        const int top = int(std::lround(h));
        for (int z = 0; z <= top; ++z) {
            const float tz = float(z) / float(top);
            const float o = std::sin(0.5f * kPi * std::min(1.0f, tz * 1.3f));
            const float px = cx + (ex - cx) * o, py = cy + (ey - cy) * o;
            plDisc(c, px, py, sr, z, [&](int x, int y, int zz, float) -> uint8_t {
                return tz < 0.3f ? stemDk : plHashUnit(x, y, zz / 2, tex ^ uint32_t(i)) < 0.15f ? stemDk : stem;
            });
            if (z == top - 2 && (full || r.chance(0.75f)) && top >= 4 && kShroomRings)   // the ring (off: see kShroomRings)
                plDisc(c, px, py, sr + 0.9f, z, [&](int, int, int, float) { return ring; });
        }
        PlCap k{ex, ey, capD * 0.5f, capD * 0.5f, top, top + std::max(1, int(std::lround(capD * plLerp(0.45f, 0.28f, t)))), r.range(1.8f, 2.6f), 0.0f,
                r.range(0.0f, 2.0f * kPi)};
        k.seed = uint32_t(r.next());
        if (!full) {
            const float lean = r.range(0.2f, 0.7f);
            k.tiltX = std::cos(a) * lean, k.tiltY = std::sin(a) * lean;   // they tip outward
            k.wave = r.range(0.0f, 0.5f) * t, k.lump = r.range(0.02f, 0.08f), k.bump = r.range(0.0f, 0.5f);
            k.dish = t > 0.6f ? r.range(0.0f, 0.8f) : r.range(-0.6f, 0.0f);
        }
        plStampCap(c, k, [&](int x, int y, int z, float, float, bool under) -> uint8_t {
            const float rr = plCapU(k, x, y);
            const float nn = plHashUnit(x, y, z, tex ^ 0x40E7u ^ uint32_t(i * 977));
            if (under) return nn < 0.35f ? gillDk : gill;
            if (rr < 0.4f && nn < 0.55f) return sc;   // dark scales at the middle
            return rr > 0.8f ? h2 : nn < 0.5f ? h0 : h1;
        }, full);
    }
    return plCropModel(c.mo);
}

// THE VARIANTS OF ONE SPECIES, kShVariants[kind] of them: variant i is at age (i + 0.5) / n, so a
// troop's pick by index is a pick by age; each its own size and its own draw.
inline VoxModel plShroomRaw(int kind, int i, PlRng &r, bool full) {
    const float t = (float(i) + 0.5f) / float(kShVariants[kind]);
    const float size = full ? 0.5f : r.unit();
    switch (kind) {
    case kShFlyAgaric: return plFlyAgaricAny(r, full, t, size);
    case kShKingBolete: return plBoleteAny(r, full, true, t, size);
    case kShSlipperyJack: return plBoleteAny(r, full, false, t, size);
    default: return plHoneyTuft(r, full, t, size);
    }
}

inline const char *plFlowerName(int i) {
    static const char *k[6] = {"shooting star", "pussypaws", "penstemon",
                               "lupine", "mule's ears", "paintbrush"};
    return (i >= 0 && i < 6) ? k[i] : "?";
}
inline const char *plMushroomName(int i) {
    static const char *k[3] = {"fly agaric button", "fly agaric", "old fly agaric"};
    return (i >= 0 && i < 3) ? k[i] : "?";
}
inline const char *plLilyName(int i) {
    static const char *k[4] = {"small pad", "medium pad", "large pad + flower", "large pad + pink flower"};
    return (i >= 0 && i < 4) ? k[i] : "?";
}

// One slot, unchecked -- `full` switches every optional part on. The probe
// uses this to prove the last-resort draw passes; the engine wants the
// generate* functions below.
inline VoxModel plFlowerRaw(int slot, PlRng &r, bool full) {
    switch (slot) {
    case 0: return plShootingStar(r, full);
    case 1: return plPussypaws(r, full);
    case 2: return plPenstemon(r, full);
    case 3: return plLupine(r, full);
    case 4: return plMulesEars(r, full);
    default: return plPaintbrush(r, full);
    }
}
inline VoxModel plMushroomRaw(int slot, PlRng &r, bool full) {
    switch (slot) {
    // RED (user 2026-09-27: "remake the mushroom again. make them red") --
    // the fly agaric at three ages, see "THE FLY AGARIC". The chanterelles,
    // coral and morels below are kept but no longer grown.
    case 0: return plFlyAgaric(r, full, 0);
    case 1: return plFlyAgaric(r, full, 1);
    default: return plFlyAgaric(r, full, 2);
    }
}
inline VoxModel plLilyRaw(int slot, PlRng &r, bool full) {
    switch (slot) {
    case 0: return plLilyPad(r, full, 5, 4, 1);
    case 1: return plLilyPad(r, full, 7, 6, 1);
    case 2: return plLilyPad(r, full, 9, 9, 3);
    default: return plLilyPad(r, full, 9, 9, 3, /*pink=*/true);
    }
}

}  // namespace plantgen

// =============================================================================
// THE API
// =============================================================================

namespace plantgen {
// -- WHEAT, THE HELD SHEAF (user 2026-09-29: "can you replace my wheat and
//    procedural generate wheat instead. make the tips at the top bent") ------
// Replaces decoration/wheat.vox (5x5x6, straight stalks). Four stalks from one
// foot, leaning out to the four sides: green at the base drying to straw, a
// three-grain golden ear, and the HEAD BENT OVER -- it turns out one more
// voxel at the top and the tip hangs down, the way a ripe ear nods. A pale awn
// stands off an ear now and then. 5x5x8.
inline VoxModel plWheat(PlRng &r, bool full) {
    PlCanvas c(5, 5, 9);   // (9 tall since the awns, 2026-09-30)
    const uint8_t g1 = c.add(PlRole::Green, {96, 132, 58}, &r, 6);
    const uint8_t g2 = c.add(PlRole::Green, {116, 144, 68}, &r, 6);
    const uint8_t s1 = c.add(PlRole::Bloom, {192, 172, 100}, &r, 6);
    const uint8_t k1 = c.add(PlRole::Bloom, {224, 180, 86}, &r, 6);
    const uint8_t k2 = c.add(PlRole::Bloom, {206, 158, 70}, &r, 6);
    const uint8_t aw = c.add(PlRole::Pale, {236, 226, 188}, &r, 4);
    int tallest = r.irange(0, 3);
    for (int k = 0; k < 4; ++k) {
        const int dx = kCard[k][0], dy = kCard[k][1];
        const int H = (k == tallest || full) ? 7 : r.irange(6, 7);
        for (int z = 0; z <= H - 3; ++z) {   // the stem, leaning out from z 2
            const int o = z >= 2 ? 1 : 0;
            c.set(2 + dx * o, 2 + dy * o, z, z <= 2 ? (r.chance(0.5f) ? g1 : g2) : s1);
        }
        for (int z = H - 2; z <= H; ++z)     // the ear
            c.set(2 + dx, 2 + dy, z, (z & 1) ? k1 : k2);
        c.set(2 + 2 * dx, 2 + 2 * dy, H, k1);       // ...bent over
        c.set(2 + 2 * dx, 2 + 2 * dy, H - 1, k2);   // ...and nodding down
        if (full || r.chance(0.5f)) {               // an awn off the side of the ear
            const int px = dy, py = -dx;             // perpendicular
            c.set(2 + dx + px, 2 + dy + py, H - 1, aw);
        }
        // THE BEARD (user 2026-09-30: "I want stalks at the tips"): pale awns
        // standing up out of the ear -- one over the nodding tip, and over the
        // top of the ear on most stalks, the way bearded wheat bristles.
        c.set(2 + 2 * dx, 2 + 2 * dy, H + 1, aw);
        if (full || r.chance(0.7f)) c.set(2 + dx, 2 + dy, H + 1, aw);
    }
    return c.mo;
}

// -- SEAWEED, ON A LAKE'S BED (user 2026-10-14: "can you also add seaweed to the water" -> "make the seaweed start on
//    the floor of the lakes and grow upwards. give it foilage sway") --------------------------------------------------
// A Sierra lake's weed is pondweed and stonewort, not kelp: a clump of two to four fronds from one holdfast on the bed,
// each rising `H` voxels with a slow wave in it (a voxel or two off the middle, 26-connected), small leaflets standing
// off it on alternate sides, olive at the foot greening toward the light, a paler tip. 5x5xH, the holdfast at (2, 2, 0).
// TreeStream::weedUpdate stands them on the bed and sways them from the foot.
// -- CATTAIL AND REED, AT THE WATER'S EDGE (user 2026-10-14: "add reeds and cattails") --------------------------------
// Typha latifolia: a fan of flat blades from one foot, taller than the stalk, and the stalk's brown cigar head with a
// spike over it. 5x5xH (H ~16..22, 1.6-2.2 m). Common reed / tule: a few thin stems, tan-green, a soft brown plume at
// the top. 3x3xH. Both stand on the bed under shallow water and rise out of it.
inline VoxModel plCattail(PlRng &r, int H) {
    H = std::max(H, 10);
    PlCanvas c(5, 5, H);
    const uint8_t g1 = c.add(PlRole::Green, {84, 116, 52}, &r, 6);
    const uint8_t g2 = c.add(PlRole::Green, {100, 128, 58}, &r, 6);
    const uint8_t gd = c.add(PlRole::Green, {120, 132, 70}, &r, 6);   // a dry blade's tip
    const uint8_t hd = c.add(PlRole::Bloom, {96, 60, 34}, &r, 6);     // the brown head
    const uint8_t hk = c.add(PlRole::Bloom, {120, 84, 48}, &r, 6);
    const uint8_t sp = c.add(PlRole::Pale, {196, 184, 150}, &r, 4);   // the spike over it
    const int stalk = H - 3 - r.irange(0, 2);
    for (int z = 0; z < stalk - 4; ++z) c.set(2, 2, z, z & 1 ? g1 : g2);
    for (int z = stalk - 4; z < stalk; ++z) c.set(2, 2, z, (z & 1) ? hd : hk);   // the cigar
    c.set(2, 2, stalk, sp);
    for (int b = 0; b < 4; ++b) {   // the blades: out a voxel and up, some past the head
        const int k = (b + r.irange(0, 3)) & 3;
        const int top = r.irange(stalk - 4, H - 1);
        for (int z = 0; z <= top; ++z) {
            const int o = z >= top / 2 ? 2 : 1;
            c.set(2 + kCard[k][0] * (z == 0 ? 0 : o == 2 && z > (3 * top) / 4 ? 2 : 1),
                  2 + kCard[k][1] * (z == 0 ? 0 : o == 2 && z > (3 * top) / 4 ? 2 : 1), z, z >= top - 1 ? gd : (z & 1 ? g2 : g1));
        }
    }
    return c.mo;
}
inline VoxModel plReed(PlRng &r, int H) {
    H = std::max(H, 8);
    PlCanvas c(3, 3, H);
    const uint8_t g1 = c.add(PlRole::Green, {110, 126, 66}, &r, 6);
    const uint8_t g2 = c.add(PlRole::Green, {128, 136, 76}, &r, 6);
    const uint8_t pl = c.add(PlRole::Bloom, {128, 96, 70}, &r, 8);   // the plume
    const int stems = r.irange(2, 4);
    for (int s = 0; s < stems; ++s) {
        const int x = r.irange(0, 2), y = r.irange(0, 2);
        const int top = s == 0 ? H - 1 : r.irange(H / 2, H - 1);
        for (int z = 0; z <= top; ++z) c.set(x, y, z, z >= top - 1 ? pl : (z & 1 ? g1 : g2));
    }
    return c.mo;
}

// -- A REED BED, FOR THE FAR SHALLOWS (user 2026-10-14: "render the reeds as far as the trees ... you made them more
//    sparse") -- 20 x 20 voxels (2 x 2 m) of stems at the near reeds' own density: every 4 x 4 voxels (a near reed's
//    0.4 m lattice cell) holds a stem with chance `fill` (0.45 a dense bed, 0.2 its thinning edge), standing H/2..H
//    tall -- a cattail's stalk, brown cigar and a blade or two, or a reed's thin stem and plume. Tiled edge to edge on a
//    2 m lattice they make one continuous bed, as the near reeds do.
inline VoxModel plReedBed(PlRng &r, bool cattail, int H, float fill) {
    H = std::max(H, 10);
    PlCanvas c(20, 20, H);
    const uint8_t g1 = c.add(PlRole::Green, cattail ? PlRgb{84, 116, 52} : PlRgb{110, 126, 66}, &r, 6);
    const uint8_t g2 = c.add(PlRole::Green, cattail ? PlRgb{100, 128, 58} : PlRgb{128, 136, 76}, &r, 6);
    const uint8_t hd = c.add(PlRole::Bloom, cattail ? PlRgb{96, 60, 34} : PlRgb{128, 96, 70}, &r, 6);
    const uint8_t sp = c.add(PlRole::Pale, {196, 184, 150}, &r, 4);
    for (int cy = 0; cy < 5; ++cy)
        for (int cx = 0; cx < 5; ++cx) {
            if (!r.chance(fill)) continue;
            const int x = cx * 4 + r.irange(0, 3), y = cy * 4 + r.irange(0, 3);
            const int top = r.irange(H / 2, H - 1);
            if (cattail) {
                const int head = std::max(2, top - 3);
                for (int z = 0; z < head; ++z) c.set(x, y, z, z & 1 ? g1 : g2);
                for (int z = head; z < top; ++z) c.set(x, y, z, hd);
                c.set(x, y, top, sp);
                const int k = r.irange(0, 3);   // a blade off the foot
                for (int z = 0; z < std::min(top, head + 1); ++z)
                    c.set(x + kCard[k][0] * (z > head / 2 ? 1 : 0), y + kCard[k][1] * (z > head / 2 ? 1 : 0), z, g2);
            } else {
                for (int z = 0; z <= top; ++z) c.set(x, y, z, z >= top - 1 ? hd : (z & 1 ? g1 : g2));
            }
        }
    return c.mo;
}

// -- A FRESHWATER CLAM'S SHELL, ON THE SAND (user 2026-10-14: "add clams") -- the Asian clam Tahoe's beds are strewn
// with: ridged, olive-tan to pale, 2x2x1 or 3x2x1 at the 10 cm rule (drawn bigger than life, as the small life is)
inline VoxModel plClam(PlRng &r, int variant) {
    const int sx = variant == 0 ? 2 : 3;
    PlCanvas c(sx, 2, 1);
    const uint8_t a = c.add(PlRole::Pale, variant == 2 ? PlRgb{214, 206, 186} : PlRgb{176, 158, 112}, &r, 8);
    const uint8_t b = c.add(PlRole::Pale, variant == 2 ? PlRgb{232, 226, 210} : PlRgb{150, 132, 92}, &r, 8);
    for (int x = 0; x < sx; ++x)
        for (int y = 0; y < 2; ++y) c.set(x, y, 0, ((x + y) & 1) ? a : b);
    return c.mo;
}

// -- THE SIGNAL CRAYFISH (user 2026-10-14: "add crayfish") -- Pacifastacus leniusculus, abundant on Tahoe's rocks: a
// red-brown body, the big claws held out in front, their white-and-turquoise "signal" patch at the hinge. Drawn at the
// small life's scale (~0.7 m long), +x is its front. 7x5x2.
inline VoxModel plCrayfish(PlRng &r) {
    PlCanvas c(7, 5, 2);
    const uint8_t b1 = c.add(PlRole::Bloom, {120, 52, 34}, &r, 6);
    const uint8_t b2 = c.add(PlRole::Bloom, {92, 40, 28}, &r, 6);
    const uint8_t cl = c.add(PlRole::Bloom, {150, 64, 40}, &r, 6);
    const uint8_t sg = c.add(PlRole::Pale, {214, 236, 230}, &r, 4);   // the signal patch
    const uint8_t ey = c.add(PlRole::Bloom, {20, 16, 14});
    for (int x = 0; x <= 4; ++x) c.set(x, 2, 0, x & 1 ? b1 : b2);       // tail to head along the middle
    for (int x = 1; x <= 4; ++x) c.set(x, 2, 1, b1);
    c.set(3, 1, 0, b2), c.set(3, 3, 0, b2), c.set(2, 1, 0, b2), c.set(2, 3, 0, b2);   // the legs
    c.set(0, 1, 0, b1), c.set(0, 3, 0, b1);                             // the tail fan
    c.set(5, 1, 0, cl), c.set(6, 1, 0, cl), c.set(5, 3, 0, cl), c.set(6, 3, 0, cl);   // the claws
    c.set(6, 0, 0, cl), c.set(6, 4, 0, cl);
    c.set(5, 1, 1, sg), c.set(5, 3, 1, sg);
    c.set(4, 1, 1, ey), c.set(4, 3, 1, ey);
    return c.mo;
}

inline VoxModel plSeaweed(PlRng &r, int H) {
    H = std::max(H, 4);
    PlCanvas c(5, 5, H);
    const uint8_t o1 = c.add(PlRole::Green, {66, 84, 34}, &r, 6);     // olive, low
    const uint8_t o2 = c.add(PlRole::Green, {58, 92, 40}, &r, 6);
    const uint8_t g1 = c.add(PlRole::Green, {64, 112, 46}, &r, 6);    // greener toward the light
    const uint8_t g2 = c.add(PlRole::Green, {78, 126, 52}, &r, 6);
    const uint8_t tp = c.add(PlRole::Green, {110, 150, 70}, &r, 6);   // the tip
    (void)o1, (void)o2, (void)g1, (void)g2, (void)tp;
    // THE SAME GREENS, BLENDED (user 2026-12-01: "retexture the seaweed... keep the same color, but blend the colors better. more textured"):
    // nine tones from the olive foot to the tip, the old five at their places along it -- each voxel takes the tone its
    // height asks for, dithered a tone or so either way by its own hash (so the bands melt into each other instead of
    // switching), a faint band every other voxel up the frond, and the leaflets a shade under their stem. The draws on
    // `r` are the old ones, in the old order: every frond keeps the shape it had
    uint8_t ramp[9];
    {
        static const PlRgb kKey[5] = {{66, 84, 34}, {58, 92, 40}, {64, 112, 46}, {78, 126, 52}, {110, 150, 70}};
        for (int i = 0; i < 9; ++i) {
            const float t = float(i) * 0.5f;
            const int k = std::min(3, int(t));
            const float f = t - float(k);
            ramp[i] = c.add(PlRole::Green, {int(std::lround(kKey[k].r + (kKey[k + 1].r - kKey[k].r) * f)),
                                            int(std::lround(kKey[k].g + (kKey[k + 1].g - kKey[k].g) * f)),
                                            int(std::lround(kKey[k].b + (kKey[k + 1].b - kKey[k].b) * f))});
        }
    }
    auto tone = [&](float up, int x, int y, int z, int f, float bias) {
        const float n = float(plMix(uint32_t(x * 7 + y * 31 + f * 131), uint32_t(z), 0x5EAu) & 1023u) / 1023.0f;   // 0..1
        const float band = (z & 1) ? 0.0f : -0.45f;
        const int i = int(std::lround(up * 7.0f + (n - 0.5f) * 2.2f + band + bias));
        return ramp[std::clamp(i, 0, 7)];
    };
    c.set(2, 2, 0, ramp[0]);
    const int fronds = r.irange(2, 4);
    for (int f = 0; f < fronds; ++f) {
        const int top = f == 0 ? H - 1 : r.irange(std::max(3, H / 2), H - 1);
        const float ph = r.range(0.0f, 2.0f * kPi), wl = r.range(5.0f, 9.0f);
        const int k = r.irange(0, 3);
        const float ax = float(kCard[k][0]), ay = float(kCard[k][1]);   // the side its wave swings to
        int px = 2, py = 2;
        for (int z = 1; z <= top; ++z) {
            const float w = std::sin(ph + float(z) / wl * 2.0f * kPi) * std::min(1.0f, float(z) / 3.0f);
            int nx = std::clamp(int(std::lround(2.0f + ax * w * 1.4f + (f ? ax * 0.6f : 0.0f))), 0, 4);
            int ny = std::clamp(int(std::lround(2.0f + ay * w * 1.4f + (f ? ay * 0.6f : 0.0f))), 0, 4);
            nx = std::clamp(nx, px - 1, px + 1);
            ny = std::clamp(ny, py - 1, py + 1);
            px = nx, py = ny;
            const float up = float(z) / float(std::max(top, 1));
            if (z != top) (void)r.chance(0.5f);   // (the old shade's draw, kept so the shapes do not move)
            const uint8_t e = z == top ? ramp[8] : z == top - 1 ? ramp[7] : tone(up, px, py, z, f, 0.0f);
            c.set(px, py, z, e);
            if (z > 1 && z < top && (z & 1) == (f & 1) && r.chance(0.55f)) {   // a leaflet, alternate sides
                const int q = (k + 1 + 2 * (z & 2 ? 1 : 0)) & 3;
                c.set(px + kCard[q][0], py + kCard[q][1], z, tone(up, px + kCard[q][0], py + kCard[q][1], z, f + 7, -0.8f));
            }
        }
    }
    return c.mo;
}
}   // namespace plantgen

// One, 5x5x8 -- see plWheat.
inline VoxModel generateWheat(uint32_t seed) {
    return plantgen::plBuildChecked(seed, 0x57EA7u, [](plantgen::PlRng &r, bool full) { return plantgen::plWheat(r, full); });
}

// Exactly 6, in flowers.vox's slot order -- see the table at the top.
inline std::vector<VoxModel> generateFlowers(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int i = 0; i < 6; ++i)
        out.push_back(plantgen::plBuildChecked(seed, 0xF10u + uint32_t(i), [i](plantgen::PlRng &r, bool full) {
            return plantgen::plFlowerRaw(i, r, full);
        }));
    return out;
}

// Exactly 3: small (8x8x7), medium (12x12x11), large (23x24x21).
inline std::vector<VoxModel> generateMushrooms(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int i = 0; i < 3; ++i)
        out.push_back(plantgen::plBuildChecked(seed, 0x3A5u + uint32_t(i), [i](plantgen::PlRng &r, bool full) {
            return plantgen::plMushroomRaw(i, r, full);
        }));
    return out;
}

// Exactly 3, the fly agaric's boxes -- the swamp's brown bolete, see plBolete.
inline std::vector<VoxModel> generateBrownMushrooms(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int i = 0; i < 3; ++i)
        out.push_back(plantgen::plBuildChecked(seed, 0xB01Eu + uint32_t(i), [i](plantgen::PlRng &r, bool full) {
            return plantgen::plBolete(r, full, i);
        }));
    return out;
}

// Exactly 3: small (5x4x1), medium (7x6x1), large (9x9x3, with the flower).
inline std::vector<VoxModel> generateLilyPads(uint32_t seed) {
    std::vector<VoxModel> out;
    for (int i = 0; i < 4; ++i)   // small, medium, large + yellow flower, large + pink flower
        out.push_back(plantgen::plBuildChecked(seed, 0x11Du + uint32_t(i), [i](plantgen::PlRng &r, bool full) {
            return plantgen::plLilyRaw(i, r, full);
        }));
    return out;
}

// Everything the engine relies on, checked -- see the list at the top. `why`
// says which rule failed, and where.
inline bool plantGenSelfCheck(const VoxModel &m, std::string *why) {
    auto fail = [&](const std::string &s) {
        if (why) *why = s;
        return false;
    };
    if (m.sx <= 0 || m.sy <= 0 || m.sz <= 0) return fail("empty box");
    if (m.m.size() != size_t(m.sx) * size_t(m.sy) * size_t(m.sz)) return fail("voxel count != sx*sy*sz");

    bool used[256] = {};
    int total = 0;
    int minX = m.sx, minY = m.sy, minZ = m.sz, maxX = -1, maxY = -1, maxZ = -1;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const uint8_t v = m.at(x, y, z);
                if (!v) continue;
                used[v] = true;
                ++total;
                minX = std::min(minX, x); maxX = std::max(maxX, x);
                minY = std::min(minY, y); maxY = std::max(maxY, y);
                minZ = std::min(minZ, z); maxZ = std::max(maxZ, z);
            }
    if (!total) return fail("no voxels");

    // THE CLASSIFICATION loadModelSet will make, per entry.
    for (int e = 1; e < 256; ++e) {
        if (!used[e]) continue;
        const auto &p = m.pal[size_t(e - 1)];
        const plantgen::PlRole role = plantgen::plRoleOfIndex(e);
        const std::string at = "entry " + std::to_string(e) + " (" + std::to_string(p[0]) + "," +
                               std::to_string(p[1]) + "," + std::to_string(p[2]) + ")";
        if (role == plantgen::PlRole::None) return fail(at + " is outside the three bands");
        if (p[3] == 0) return fail(at + " has zero alpha");
        if (!plantgen::plFitsRole({p[0], p[1], p[2]}, role))
            return fail(at + (role == plantgen::PlRole::Green   ? " is in the GREEN band but not green-dominant"
                              : role == plantgen::PlRole::Bloom ? " is in the BLOOM band but not chromatic-and-not-green"
                                                                : " is in the PALE band but is green or chromatic"));
    }

    // TIGHT: toWorld trims, so the box is only the box if every face is touched.
    if (minX != 0 || minY != 0 || minZ != 0 || maxX != m.sx - 1 || maxY != m.sy - 1 || maxZ != m.sz - 1)
        return fail("occupied " + std::to_string(maxX - minX + 1) + "x" + std::to_string(maxY - minY + 1) + "x" +
                    std::to_string(maxZ - minZ + 1) + " != box " + std::to_string(m.sx) + "x" +
                    std::to_string(m.sy) + "x" + std::to_string(m.sz));

    // CENTRED: the centre column (or the central 2x2) stands on z = 0.
    {
        bool base = false;
        for (int y = (m.sy - 1) / 2; y <= m.sy / 2; ++y)
            for (int x = (m.sx - 1) / 2; x <= m.sx / 2; ++x) base = base || m.at(x, y, 0) != 0;
        if (!base) return fail("nothing on the centre column at z = 0");
    }

    // NOTHING FLOATS: 26-connected to the ground layer.
    {
        std::vector<uint8_t> seen(m.m.size(), 0);
        std::vector<int> stack;
        auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy; };
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (m.at(x, y, 0)) {
                    seen[idx(x, y, 0)] = 1;
                    stack.push_back(int(idx(x, y, 0)));
                }
        int reached = int(stack.size());
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            const int x = k % m.sx, y = (k / m.sx) % m.sy, z = k / (m.sx * m.sy);
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx, ny = y + dy, nz = z + dz;
                        if (!m.at(nx, ny, nz)) continue;
                        const size_t q = idx(nx, ny, nz);
                        if (seen[q]) continue;
                        seen[q] = 1;
                        ++reached;
                        stack.push_back(int(q));
                    }
        }
        if (reached != total)
            return fail(std::to_string(total - reached) + " voxel(s) float -- not 26-connected to z = 0");
    }
    return true;
}

}  // namespace v2
