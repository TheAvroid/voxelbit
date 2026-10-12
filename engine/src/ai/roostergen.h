// ---------------------------------------------------------------------------
// roostergen.h -- THE ROOSTER, GROWN FROM THE HEN (2026-10-11, user: "create a procedural
// generated rooster based off the chicken").
//
// Every frame of every clip of the chicken (life/chicken, WildMesh's hen baked at 10 cm --
// ~5 x 9 x 9 voxels, white, facing -y, z up) is read and turned into a cock: a red COMB on
// the crown, a red WATTLE under the beak, the head and neck golden HACKLES, a red-brown
// SADDLE and wings, a dark BREAST, and a tall dark-green SICKLE TAIL arched over the back.
// Decided per frame from where each voxel sits, so it follows the hen's own walk, peck and
// look-about exactly. The beak and legs keep the hen's orange.
//
// A strip is a rooster by its folder: life/rooster_gen/<clip> reads life/chicken/<clip>
// (roosterPath) and grows each frame (roosterize).
// ---------------------------------------------------------------------------
#pragma once

#include "voxel/vox.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace v2 {

// life/rooster_gen/... -> life/chicken/...; true if it was a rooster's
inline bool roosterPath(std::string *p) {
    const size_t at = p->find("/rooster_gen");
    if (at == std::string::npos) return false;
    p->replace(at, 12, "/chicken");
    return true;
}

inline void roosterize(VoxModel &m) {
    struct V { int x, y, z; uint8_t c; };
    std::vector<V> vs;
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x)
                if (const uint8_t c = m.at(x, y, z)) vs.push_back({x, y, z, c});
    if (vs.size() < 8) return;
    int xmin = 1 << 20, xmax = -1, ymin = 1 << 20, ymax = -1, zmin = 1 << 20, zmax = -1;
    for (const V &v : vs) {
        xmin = std::min(xmin, v.x), xmax = std::max(xmax, v.x);
        ymin = std::min(ymin, v.y), ymax = std::max(ymax, v.y);
        zmin = std::min(zmin, v.z), zmax = std::max(zmax, v.z);
    }
    const int zmid = (zmin + zmax) / 2, ymid = (ymin + ymax) / 2;
    // the hen's own orange (beak, legs) stays: warm and saturated
    auto keep = [&](uint8_t c) {
        const auto &p = m.pal[size_t(c) - 1];
        return int(p[0]) - int(p[2]) > 90 && int(p[0]) > 150;
    };
    // the cock's colours, in palette entries the hen does not use (from the top down)
    std::array<bool, 256> used{};
    for (const V &v : vs) used[v.c] = true;
    int nextFree = 255;
    auto add = [&](uint8_t r, uint8_t g, uint8_t b) -> uint8_t {
        while (nextFree > 0 && used[size_t(nextFree)]) --nextFree;
        if (nextFree <= 0) return 1;
        used[size_t(nextFree)] = true;
        m.pal[size_t(nextFree) - 1] = {r, g, b, 255};
        return uint8_t(nextFree--);
    };
    const uint8_t COMB = add(196, 28, 26), HACKLE = add(222, 132, 38), HACKLE2 = add(200, 104, 30), SADDLE = add(168, 66, 28),
                  WING = add(128, 50, 26), BREAST = add(34, 38, 32), TAIL = add(22, 48, 38), TAIL2 = add(44, 78, 58);
    // the crown: the head's top voxel (the hen's own little comb, when she has one)
    const V *crown = nullptr;
    for (const V &v : vs)
        if (v.y <= ymin + 3 && v.z >= zmid && (!crown || v.z > crown->z || (v.z == crown->z && v.y < crown->y))) crown = &v;
    const V top = crown ? *crown : V{0, 0, -1, 0};
    // -- THE PLUMAGE, by where each voxel sits
    for (V &v : vs) {
        if (keep(v.c)) {
            // the hen's pink wattle and comb go the cock's red; her orange beak and legs stay
            if (v.y <= ymin + 3 && v.z >= zmid && m.pal[size_t(v.c) - 1][2] >= 90) v.c = COMB;
            continue;
        }
        uint8_t c;
        if (v.y >= ymax - 1 && v.z >= zmid - 1) c = (v.z & 1) ? TAIL : TAIL2;               // the tail
        else if (v.y <= ymin + 3 && v.z >= zmid) c = (v.z + v.x) & 1 ? HACKLE : HACKLE2;    // head and neck hackles
        else if (v.z < zmid && v.y <= ymid) c = BREAST;                                     // the breast
        else if (v.x == xmin || v.x == xmax) c = WING;                                      // the wings
        else c = v.z >= zmid ? SADDLE : BREAST;                                             // back / belly
        v.c = c;
    }
    // -- THE COMB, THE WATTLE, THE SICKLES: voxels added (the grid grows to hold them)
    std::vector<V> extra;
    if (top.z >= 0)   // the comb: a red crest three long front to back, a point at each end
        for (int dy = 0; dy < 3; ++dy)
            for (int dz = 0; dz <= (dy == 1 ? 0 : 1); ++dz) extra.push_back({top.x, top.y + dy, top.z + dz, COMB});
    {   // the wattle: under the front-most beak voxel
        const V *beak = nullptr;
        for (const V &v : vs)
            if (v.c != COMB && keep(v.c) && v.z >= zmid && (!beak || v.y < beak->y)) beak = &v;
        if (beak && beak->z > 0) extra.push_back({beak->x, beak->y + 1, beak->z - 1, COMB});
    }
    {   // the sickle tail: up from the tail's top, arching back
        int tz = -1, tx = (xmin + xmax) / 2;
        for (const V &v : vs)
            if (v.y >= ymax - 1 && v.z > tz) tz = v.z, tx = v.x;
        if (tz >= 0) {
            extra.push_back({tx, ymax - 1, tz + 1, TAIL});
            extra.push_back({tx, ymax, tz + 1, TAIL2});
            extra.push_back({tx, ymax, tz + 2, TAIL});
            extra.push_back({tx, ymax + 1, tz + 2, TAIL2});
            extra.push_back({tx, ymax + 1, tz + 1, TAIL});
        }
    }
    int nx = m.sx, ny = m.sy, nz = m.sz;
    for (const V &e : extra) nx = std::max(nx, e.x + 1), ny = std::max(ny, e.y + 1), nz = std::max(nz, e.z + 1);
    std::vector<uint8_t> grid(size_t(nx) * size_t(ny) * size_t(nz), 0);
    auto put = [&](const V &v) {
        if (v.x < 0 || v.y < 0 || v.z < 0) return;
        uint8_t &g = grid[size_t(v.x) + size_t(v.y) * size_t(nx) + size_t(v.z) * size_t(nx) * size_t(ny)];
        if (!g) g = v.c;
    };
    for (const V &v : vs) put(v);
    for (const V &e : extra) put(e);
    m.sx = nx, m.sy = ny, m.sz = nz;
    m.m.swap(grid);
}

}  // namespace v2
