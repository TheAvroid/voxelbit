// ---------------------------------------------------------------------------
// understorygen.h -- THE FOREST'S UNDERSTORY, grown from a seed.
//
// (user 2026-11-17: "we need better terrain then just simply green and brown patches" -> the ecological floor, phase 3,
//  "continue with the understory plants"): the plants that stand on a mountain forest's floor between the trees, the
// same on every map, placed by TreeStream::genFlowers from the floor's own wetness and the lidar crowns' cover
// (ClipGround::floorWetAt / crownCoverAt). 10 cm voxels, z up, the model's z = 0 row on the ground.
//   SWORD FERN   a rosette of arching fronds, 0.6-1.0 m, ladder-cut leaflets -- the damp shade
//   HUCKLEBERRY  a twiggy shrub 0.5-1.1 m, small leaves, the odd red one, blue-black berries -- the woods' middle
//   BEARGRASS    a tussock of wiry grey-green leaves, some with a tall stalk and its cream club of flowers -- dry, open woods
//   KINNIKINNICK a low glossy mat with red berries -- the dry rises and the sunny edges
//   SEDGE        a tuft of thin arching blue-green blades -- the wet hollows, in the woods and the meadows
//   PINECONES    fallen cones lying on their sides, one at a time since 2026-11-21 (was two to five strewn together) (user, the same day: "add pinecones to
//                the forest floor") -- under the crowns; since 2026-11-20 the user's own pinecone.vox ("use my pinecone.vox")
//   STICKS       the user's stick_1.vox / stick_2.vox, alone or crossed (2026-11-20: "add sticks under the trees")
// ...AND THE MEADOWS' (user 2026-11-20, an open subalpine meadow drawn one flat green: "heather, huckleberry and
// wildflower patches (lupine, paintbrush) in clumps"):
//   HEATHER      pink mountain heather (Phyllodoce empetriformis): a dense low mound of needle leaves, magenta bells
//   LUPINE       subalpine lupine (Lupinus arcticus): a clump of palmate leaves, three to six blue-violet spikes
//   PAINTBRUSH   scarlet / magenta paintbrush (Castilleja miniata / parviflora): a few stems, their tops bright bracts
// Header-only, deterministic: model i of kCount is always the same.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <filesystem>
#include <string>

#include "voxel/vox.h"
#include "world/uservox.h"   // (the user's pinecone.vox and sticks -- 2026-11-20)

namespace v2 {
namespace understorygen {

enum Plant : int { kFern = 0, kHuckle = 1, kBeargrass = 2, kKinnik = 3, kSedge = 4, kCones = 5, kHeather = 6, kLupine = 7,
                   kPaintbrush = 8, kSticks = 9, kApples = 10, kPlants = 11 };
// the models, in order: a plant's variants together (species index = the model's index)
// (THE FERNS ARE THE EIGHT SCANS -- user 2026-12-03: "I want you to replace the current ferns with the 8 ferns in the asset
//  editor. keep the bushes and other plants": kFern 3 -> 8 variants, Poly Haven's Fern 02 a..d at real size and grown 2.5x --
//  scanFern. The later plants' indices move up by 5; nothing keeps them -- the floor's rows are made again at each load)
inline constexpr int kVariants[kPlants] = {8, 3, 3, 2, 2, 3, 3, 3, 3, 4, 3};   // (the meadows' three after the cones)
inline constexpr int kCount = 8 + 3 + 3 + 2 + 2 + 3 + 3 + 3 + 3 + 4 + 3;   // (the sticks, then the apples, last)
inline int firstOf(int plant) {
    int f = 0;
    for (int p = 0; p < plant; ++p) f += kVariants[p];
    return f;
}
inline const char *name(int plant) {
    static const char *kN[kPlants] = {"sword fern", "huckleberry", "beargrass", "kinnikinnick", "sedge", "pinecones",
                                      "heather", "lupine", "paintbrush", "sticks", "apples"};
    return plant >= 0 && plant < kPlants ? kN[plant] : "?";
}

namespace detail {
inline uint32_t hash(uint32_t a, uint32_t b) {
    uint32_t h = a * 374761393u + b * 668265263u + 0x5EEDu;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
struct Rng {
    uint32_t s;
    float next() {
        s = s * 1664525u + 1013904223u;
        return float((s >> 8) & 0xFFFFu) / 65535.0f;
    }
};
// a model with room for a plant `half` metres round its middle and `tall` metres up
struct Grid {
    VoxModel m;
    int cx = 0, cy = 0;
    Grid(float half, float tall) {
        m.sx = m.sy = 2 * int(std::ceil(half / 0.1f)) + 1;
        m.sz = int(std::ceil(tall / 0.1f)) + 1;
        m.m.assign(size_t(m.sx) * size_t(m.sy) * size_t(m.sz), 0);
        cx = m.sx / 2, cy = m.sy / 2;
    }
    // at metres (x, y) from the middle, z up from the ground; keep: don't overwrite a voxel already set
    void put(float x, float y, float z, uint8_t c, bool keep = false) {
        const int i = cx + int(std::lround(x / 0.1f)), j = cy + int(std::lround(y / 0.1f)), k = int(std::floor(z / 0.1f));
        if (i < 0 || j < 0 || k < 0 || i >= m.sx || j >= m.sy || k >= m.sz) return;
        uint8_t &v = m.m[size_t(i) + size_t(j) * size_t(m.sx) + size_t(k) * size_t(m.sx) * size_t(m.sy)];
        if (keep && v) return;
        v = c;
    }
};
inline void pal(VoxModel &m, int i, uint8_t r, uint8_t g, uint8_t b) { m.pal[size_t(i - 1)] = {r, g, b, 255}; }

// SWORD FERN: 7..11 fronds out of a crown, each rising and arching over (its rachis), the leaflets either side a ladder
// (every other step, so the frond reads cut, not a ribbon), widest a third along and narrowing to the tip
inline VoxModel fern(int v) {
    const float H = 0.55f + 0.2f * float(v), L = 0.6f + 0.18f * float(v);
    Grid g(L + 0.2f, H + 0.2f);
    pal(g.m, 1, 44, 74, 28);    // rachis
    pal(g.m, 2, 38, 88, 30);    // leaflet, dark
    pal(g.m, 3, 56, 114, 38);   // leaflet
    pal(g.m, 4, 86, 142, 50);   // leaflet, light
    pal(g.m, 5, 118, 160, 60);  // the new growth at a tip
    Rng r{hash(0xFE70u, uint32_t(v))};
    const int n = 7 + int(r.next() * 4.99f);
    for (int f = 0; f < n; ++f) {
        const float a = 6.2831853f * (float(f) + 0.6f * r.next()) / float(n);
        const float len = L * (0.75f + 0.25f * r.next()), up = H * (0.8f + 0.2f * r.next());
        const float dx = std::cos(a), dy = std::sin(a);
        const uint8_t leaf = uint8_t(2 + int(r.next() * 2.99f));
        const int steps = int(len / 0.05f);
        for (int s = 0; s <= steps; ++s) {
            const float t = float(s) / float(steps);
            const float out = len * t;
            const float z = up * std::sin(t * 3.14159f * 0.8f);   // (up to its top 0.6 along, then over: the tip at 0.6 up)
            const float x = dx * out, y = dy * out;
            g.put(x, y, z, t > 0.88f ? 5 : 1);
            if (t < 0.08f || (s % 2) == 1) continue;   // (the ladder)
            const float w = 0.24f * std::sin(3.14159f * std::min(1.0f, t * 1.25f)) * (1.0f - 0.35f * t);
            for (float o = 0.06f; o <= w; o += 0.06f)
                for (int side = -1; side <= 1; side += 2) {
                    const float px = x - dy * o * float(side), py = y + dx * o * float(side);
                    const float pz = std::max(0.0f, z - 0.25f * o);   // (the leaflets droop a little)
                    g.put(px, py, pz, t > 0.88f ? 5 : leaf, true);
                }
        }
    }
    return g.m;
}

// HUCKLEBERRY: 4..7 thin stems from the root, leaning out and branching once; leaves in loose clumps along their upper
// two thirds (about half the voxels of each clump), the odd one turned red; a few blue-black berries on the outside
inline VoxModel huckle(int v) {
    const float H = 0.5f + 0.3f * float(v);
    Grid g(0.5f + 0.25f * float(v), H + 0.3f);
    pal(g.m, 1, 104, 58, 38);   // stem
    pal(g.m, 2, 72, 120, 38);   // leaf
    pal(g.m, 3, 98, 146, 48);   // leaf, light
    pal(g.m, 4, 150, 64, 40);   // a red leaf
    pal(g.m, 5, 46, 36, 84);    // berry
    pal(g.m, 6, 74, 44, 104);   // berry, bloom
    Rng r{hash(0x4CC1Eu, uint32_t(v))};
    const int n = 4 + int(r.next() * 3.99f);
    for (int s = 0; s < n; ++s) {
        const float a = 6.2831853f * r.next(), lean = 0.25f + 0.45f * r.next();
        const float h = H * (0.7f + 0.3f * r.next());
        const float dx = std::cos(a) * lean, dy = std::sin(a) * lean;
        const int steps = int(h / 0.05f);
        for (int k = 0; k <= steps; ++k) {
            const float t = float(k) / float(steps);
            const float x = dx * h * t, y = dy * h * t, z = h * t;
            g.put(x, y, z, 1);
            if (t > 0.3f && (k % 3) == 0) {   // a clump
                const float rad = 0.12f + 0.1f * r.next();
                for (float ox = -rad; ox <= rad; ox += 0.1f)
                    for (float oy = -rad; oy <= rad; oy += 0.1f)
                        for (float oz = -rad * 0.7f; oz <= rad * 0.7f; oz += 0.1f) {
                            if (ox * ox + oy * oy + oz * oz > rad * rad || r.next() > 0.55f) continue;
                            const float q = r.next();
                            const bool outer = ox * ox + oy * oy > 0.5f * rad * rad;
                            const uint8_t c = outer && q < 0.07f ? uint8_t(5 + (q < 0.03f ? 1 : 0)) : q < 0.12f ? 4 : q < 0.55f ? 2 : 3;
                            g.put(x + ox, y + oy, z + oz, c, true);
                        }
            }
        }
    }
    return g.m;
}

// BEARGRASS: a tussock of 30..45 wiry leaves fanning up and out from one crown, grey-green, the outer ones dried tan;
// variants 1 and 2 hold one or two stalks up out of it, each topped with the cream club of its flowers (a tapered dome)
inline VoxModel beargrass(int v) {
    const float T = 0.45f, stalk = 1.15f + 0.15f * float(v);
    Grid g(0.55f, v ? stalk + 0.15f : T + 0.15f);
    pal(g.m, 1, 96, 110, 58);    // leaf
    pal(g.m, 2, 118, 128, 70);   // leaf, light
    pal(g.m, 3, 142, 136, 88);   // leaf, dried
    pal(g.m, 4, 112, 126, 74);   // stalk
    pal(g.m, 5, 236, 230, 204);  // flowers
    pal(g.m, 6, 214, 206, 172);  // flowers, shaded
    Rng r{hash(0xBEA6u, uint32_t(v))};
    const int n = 30 + int(r.next() * 15.99f);
    for (int l = 0; l < n; ++l) {
        const float a = 6.2831853f * r.next(), spread = 0.15f + 0.35f * r.next();
        const float len = T * (0.7f + 0.3f * r.next());
        const uint8_t c = spread > 0.42f ? 3 : r.next() < 0.5f ? 1 : 2;
        for (float t = 0.0f; t <= 1.0f; t += 0.1f) {
            const float out = spread * len * t * (1.0f + 0.8f * t);   // (curving over as it goes)
            const float z = len * (t - 0.35f * t * t * spread / 0.5f);
            g.put(std::cos(a) * out, std::sin(a) * out, std::max(0.0f, z), c, true);
        }
    }
    for (int s = 0; s < v; ++s) {
        const float ox = s ? 0.12f : -0.05f, oy = s ? -0.08f : 0.06f, top = stalk - 0.12f * float(s);
        for (float z = 0.0f; z < top - 0.35f; z += 0.1f) g.put(ox, oy, z, 4);
        for (float z = top - 0.35f; z <= top; z += 0.1f) {
            const float w = 0.14f * std::sqrt(std::max(0.0f, (top - z) / 0.35f));
            for (float x = -w; x <= w + 1e-3f; x += 0.1f)
                for (float y = -w; y <= w + 1e-3f; y += 0.1f)
                    if (x * x + y * y <= w * w + 1e-3f) g.put(ox + x, oy + y, z, r.next() < 0.3f ? 6 : 5);
        }
    }
    return g.m;
}

// KINNIKINNICK: a low mat, one or two voxels deep, its outline a lobed blob; glossy dark leaves, a bronze patch where
// the sun has turned them, and red berries sitting on top
inline VoxModel kinnik(int v) {
    const float R = 0.5f + 0.3f * float(v);
    Grid g(R + 0.1f, 0.3f);
    pal(g.m, 1, 34, 66, 28);    // leaf, dark
    pal(g.m, 2, 50, 88, 36);    // leaf
    pal(g.m, 3, 108, 70, 40);   // bronze
    pal(g.m, 4, 186, 30, 28);   // berry
    Rng r{hash(0x4144Eu, uint32_t(v))};
    const float ph1 = 6.28f * r.next(), ph2 = 6.28f * r.next();
    for (float x = -R; x <= R; x += 0.1f)
        for (float y = -R; y <= R; y += 0.1f) {
            const float a = std::atan2(y, x), d = std::sqrt(x * x + y * y);
            const float edge = R * (0.75f + 0.15f * std::sin(3.0f * a + ph1) + 0.1f * std::sin(5.0f * a + ph2));
            if (d > edge || r.next() < 0.08f) continue;
            const float q = r.next();
            g.put(x, y, 0.0f, q < 0.12f ? 3 : q < 0.6f ? 1 : 2);
            if (d < edge * 0.7f && r.next() < 0.45f) g.put(x, y, 0.1f, r.next() < 0.1f ? 4 : 2);
        }
    return g.m;
}

// SEDGE: 16..26 thin blades from one tuft, rising and arching out, blue-green with paler straw tips
inline VoxModel sedge(int v) {
    const float T = 0.32f + 0.14f * float(v);
    Grid g(0.4f, T + 0.15f);
    pal(g.m, 1, 72, 108, 70);    // blade, blue-green
    pal(g.m, 2, 96, 128, 64);    // blade
    pal(g.m, 3, 148, 146, 92);   // tip
    Rng r{hash(0x5ED6Eu, uint32_t(v))};
    const int n = 16 + int(r.next() * 10.99f);
    for (int b = 0; b < n; ++b) {
        const float a = 6.2831853f * r.next(), spread = 0.1f + 0.5f * r.next(), len = T * (0.75f + 0.25f * r.next());
        const uint8_t c = r.next() < 0.6f ? 1 : 2;
        for (float t = 0.0f; t <= 1.0f; t += 0.08f) {
            const float out = spread * len * t * (1.0f + t);
            const float z = len * (t - 0.4f * t * t * spread);
            g.put(std::cos(a) * out, std::sin(a) * out, std::max(0.0f, z), t > 0.85f ? 3 : c, true);
        }
    }
    return g.m;
}
// THE USER'S MODELS ON THE FLOOR (uservox.h): `src` stamped into the grid at (ox, oy) metres from its middle, turned
// `rot` quarter turns about the vertical; `lie`: laid on its side first (its z becomes the grid's x -- a cone's tip to
// its stalk along the ground, its y up). Colours by value: each distinct one of the model's gets a slot of the grid's
// own palette (shared with what is already stamped), so two models with clashing indices keep their own browns
inline void stampUser(Grid &g, const VoxModel &src, int rot, bool lie, float ox, float oy, int *nPal) {
    const int lx = lie ? src.sz : src.sx, ly = src.sy, lz = lie ? src.sx : src.sz;
    for (int z = 0; z < lz; ++z)
        for (int y = 0; y < ly; ++y)
            for (int x = 0; x < lx; ++x) {
                const uint8_t c = lie ? src.at(z, y, x) : src.at(x, y, z);
                if (!c) continue;
                const auto &rgb = src.pal[size_t(c - 1)];
                int slot = 0;
                for (int k = 1; k <= *nPal; ++k) {
                    const auto &q = g.m.pal[size_t(k - 1)];
                    if (q[0] == rgb[0] && q[1] == rgb[1] && q[2] == rgb[2]) { slot = k; break; }
                }
                if (!slot) {
                    if (*nPal >= 254) continue;
                    slot = ++*nPal;
                    pal(g.m, slot, rgb[0], rgb[1], rgb[2]);
                }
                // (centred on its own middle -- a WHOLE voxel's offset, then turned: an even-sized model's half-voxel
                //  offsets, +-0.5, both rounded AWAY from the middle in Grid::put, so its middle column stayed empty and
                //  the apple came out split in two -- user 2026-11-21: "the apples are being split apart")
                float px = (float(x) - float(lx / 2)) * 0.1f, py = (float(y) - float(ly / 2)) * 0.1f;
                for (int t = 0; t < (rot & 3); ++t) { const float q = px; px = -py, py = q; }
                g.put(ox + px, oy + py, float(z) * 0.1f + 0.001f, uint8_t(slot), true);
            }
}
// PINECONES (user 2026-11-20: "use my pinecone.vox ... the forest floor under trees"): the user's own cone
// (game/assets/decoration/pinecone.vox, 3 x 3 x 5) lying on its side -- its seven browns as drawn. ALWAYS ONE
// (user 2026-11-21: "it looks like your grouping pine cones together... prevent that from happening. just one
// pinecone"): was 2, 3 or 5 strewn within ~0.6 m; now a lone cone, the three variants only its heading
inline VoxModel cones(int v) {
    Grid g(0.9f, 0.4f);
    int nPal = 0;
    stampUser(g, uservox::get(uservox::kPinecone), v % 3, /*lie=*/true, 0.0f, 0.0f, &nPal);
    return g.m;
}
// STICKS (user 2026-11-20: "add sticks under the trees"): the user's two twigs (stick_1.vox, stick_2.vox) as they lie --
// one alone, the other alone, one turned, and the two crossed
// APPLES (user 2026-11-20: "scatter the apple.vox around the pine forest... make it somewhat rare though" + "put them on
// the ground... not in trees"): the user's apple (apple.vox's frame 0 -- the whole apple, its stalk and leaf) sitting on
// the floor -- ALWAYS UPRIGHT (user, same evening: "have the apples sit upright, never on their side") and ALWAYS ONE
// ("dont group apples together" -- the pair overlapped into a lump): a lone apple, its leaf turned three ways
inline VoxModel apples(int v) {
    Grid g(0.3f, 0.6f);
    int nPal = 0;
    stampUser(g, uservox::get(uservox::kApple), v % 4, false, 0.0f, 0.0f, &nPal);
    return g.m;
}
inline VoxModel sticks(int v) {
    Grid g(0.8f, 0.4f);
    int nPal = 0;
    const VoxModel &s1 = uservox::get(uservox::kStick1), &s2 = uservox::get(uservox::kStick2);
    switch (v) {
    case 0: stampUser(g, s1, 0, false, 0.0f, 0.0f, &nPal); break;
    case 1: stampUser(g, s2, 0, false, 0.0f, 0.0f, &nPal); break;
    case 2: stampUser(g, s1, 1, false, 0.0f, 0.0f, &nPal); break;
    default:
        stampUser(g, s2, 0, false, 0.0f, 0.0f, &nPal);
        stampUser(g, s1, 1, false, 0.15f, 0.1f, &nPal);
        break;
    }
    return g.m;
}
// HEATHER: a dense mound 0.2-0.3 m, 0.6-1.0 m across, its outline lobed; dark needle-leaved green, the bells -- magenta
// pink, a few paler -- dotted over its top
inline VoxModel heather(int v) {
    const float R = 0.3f + 0.12f * float(v), T = 0.2f + 0.05f * float(v);
    Grid g(R + 0.1f, T + 0.2f);
    pal(g.m, 1, 38, 74, 40);     // leaf, dark
    pal(g.m, 2, 54, 96, 48);     // leaf
    pal(g.m, 3, 196, 64, 138);   // bell
    pal(g.m, 4, 228, 118, 176);  // bell, pale
    Rng r{hash(0x4EA7u, uint32_t(v))};
    const float ph = 6.28f * r.next();
    for (float x = -R; x <= R; x += 0.1f)
        for (float y = -R; y <= R; y += 0.1f) {
            const float a = std::atan2(y, x), d = std::sqrt(x * x + y * y);
            const float edge = R * (0.8f + 0.2f * std::sin(3.0f * a + ph));
            if (d > edge) continue;
            const float top = T * std::sqrt(std::max(0.0f, 1.0f - (d * d) / (edge * edge)));
            for (float z = 0.0f; z <= top; z += 0.1f) g.put(x, y, z, r.next() < 0.45f ? 1 : 2);
            if (r.next() < 0.22f) g.put(x, y, top + 0.1f, r.next() < 0.3f ? 4 : 3);
        }
    return g.m;
}

// LUPINE: a clump of palmate leaves (a low dome, 0.25 m) and 3..6 spikes up out of it to 0.5-0.8 m, their upper 45%
// the flowers -- blue-violet, whorled (a voxel either side every other step), paler at the tip
inline VoxModel lupine(int v) {
    const float H = 0.5f + 0.15f * float(v);
    Grid g(0.4f, H + 0.15f);
    pal(g.m, 1, 64, 112, 56);    // leaf
    pal(g.m, 2, 88, 136, 66);    // leaf, light
    pal(g.m, 3, 82, 86, 196);    // flower
    pal(g.m, 4, 112, 104, 220);  // flower, violet
    pal(g.m, 5, 182, 186, 236);  // the tip, pale
    pal(g.m, 6, 70, 104, 52);    // stem
    Rng r{hash(0x1A9Eu, uint32_t(v))};
    for (float x = -0.3f; x <= 0.3f; x += 0.1f)
        for (float y = -0.3f; y <= 0.3f; y += 0.1f) {
            const float d = std::sqrt(x * x + y * y);
            if (d > 0.3f || r.next() < 0.2f) continue;
            g.put(x, y, 0.0f, 1);
            if (d < 0.2f) g.put(x, y, 0.1f, r.next() < 0.5f ? 1 : 2);
            if (d < 0.1f) g.put(x, y, 0.2f, 2);
        }
    const int n = 3 + int(r.next() * 3.99f);
    for (int s = 0; s < n; ++s) {
        const float a = 6.2831853f * r.next(), off = 0.05f + 0.15f * r.next();
        const float bx = std::cos(a) * off, by = std::sin(a) * off, h = H * (0.75f + 0.25f * r.next());
        for (float z = 0.2f; z <= h; z += 0.1f) {
            const float t = (z - 0.2f) / std::max(0.1f, h - 0.2f);
            const bool fl = t > 0.55f;
            g.put(bx, by, z, z >= h - 0.05f ? 5 : fl ? (r.next() < 0.5f ? 3 : 4) : 6);
            if (fl && int(std::lround(z / 0.1f)) % 2 == 0 && z < h - 0.1f) {
                const float q = 6.2831853f * r.next();
                g.put(bx + 0.1f * std::cos(q), by + 0.1f * std::sin(q), z, r.next() < 0.5f ? 3 : 4, true);
            }
        }
    }
    return g.m;
}

// PAINTBRUSH: 3..7 stems 0.3-0.5 m, leaning a little, grey-green leaves along them, the top two or three voxels the
// bracts -- scarlet (variants 0, 1) or the subalpine's magenta (variant 2)
inline VoxModel paintbrush(int v) {
    const float H = 0.3f + 0.08f * float(v);
    Grid g(0.3f, H + 0.25f);
    pal(g.m, 1, 92, 118, 70);    // leaf
    pal(g.m, 2, 70, 98, 54);     // stem
    if (v == 2) pal(g.m, 3, 196, 54, 118), pal(g.m, 4, 224, 96, 152);   // magenta
    else pal(g.m, 3, 206, 46, 38), pal(g.m, 4, 236, 96, 52);            // scarlet, orange-red
    Rng r{hash(0xB205u, uint32_t(v))};
    const int n = 3 + int(r.next() * 4.99f);
    for (int s = 0; s < n; ++s) {
        const float a = 6.2831853f * r.next(), lean = 0.05f + 0.25f * r.next(), h = H * (0.8f + 0.4f * r.next());
        const float dx = std::cos(a) * lean, dy = std::sin(a) * lean;
        const int top = 2 + int(r.next() * 1.99f);
        const int steps = int(h / 0.1f);
        for (int k = 0; k <= steps; ++k) {
            const float t = float(k) / float(std::max(1, steps));
            const float x = dx * h * t, y = dy * h * t, z = h * t;
            g.put(x, y, z, k > steps - top ? (r.next() < 0.6f ? 3 : 4) : 2);
            if (k > 0 && k <= steps - top && r.next() < 0.5f) {
                const float q = 6.2831853f * r.next();
                g.put(x + 0.1f * std::cos(q), y + 0.1f * std::sin(q), z, 1, true);
            }
        }
    }
    return g.m;
}
}  // namespace detail

// THE SCANNED FERN v (0..7): C:/voxelbit/library/ferns/*.vox sorted by name (tools/fern_scan.py -- fern_scan_<a..d>_<w>m and
// fern_scan_<a..d>_x2.5_<w>m, the deck's eight, TreeStream::scanFernFiles); the old grown sword fern if one will not read
inline VoxModel scanFern(int v) {
    std::vector<std::string> f;
    std::error_code ec;
    for (const auto &e : std::filesystem::directory_iterator("C:/voxelbit/library/ferns", ec))
        if (e.path().extension() == ".vox") f.push_back(e.path().string());
    std::sort(f.begin(), f.end());
    VoxModel m;
    std::string err;
    if (v >= 0 && size_t(v) < f.size() && voxLoad(f[size_t(v)], &m, &err) && m.sx > 0) return m;
    std::printf("v2: understory -- scanned fern %d did not read (%zu files%s%s): the grown one in its place%c", v, f.size(),
                err.empty() ? "" : ", ", err.c_str(), 10);
    return detail::fern(v % 3);
}

// model i (0..kCount-1): the plant's own grower and its variant
inline VoxModel model(int i) {
    int p = 0, v = i;
    while (p < kPlants - 1 && v >= kVariants[p]) v -= kVariants[p], ++p;
    switch (p) {
    case kFern: return scanFern(v);
    case kHuckle: return detail::huckle(v);
    case kBeargrass: return detail::beargrass(v);
    case kKinnik: return detail::kinnik(v);
    case kSedge: return detail::sedge(v);
    case kHeather: return detail::heather(v);
    case kLupine: return detail::lupine(v);
    case kPaintbrush: return detail::paintbrush(v);
    case kSticks: return detail::sticks(v);
    case kApples: return detail::apples(v);
    default: return detail::cones(v);
    }
}
inline int plantOf(int i) {
    int p = 0, v = i;
    while (p < kPlants - 1 && v >= kVariants[p]) v -= kVariants[p], ++p;
    return p;
}

}  // namespace understorygen
}  // namespace v2
