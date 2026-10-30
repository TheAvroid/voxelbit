#pragma once
// THE CAVE KIT (user 2026-10-28: "Caves could get closer to how trees work by building them from shared pieces: a set of
// ready-made chunks like rooms, tunnels and entrances, fitted together and placed like trees ... implement this" -> "Placed
// like trees (instanced)"). A few dozen PIECES -- tunnels, bends, junctions, rooms, ramps down a level, dead ends -- each a
// kKitCell-square block of rock with its passages in it, grown ONCE by cave::build (the same moss, plants, ore and lights)
// at three depths (the ore goes by depth). Every opening is the same bore at the same height on the middle of a side, the
// walls' noise faded to nothing there (Shape::quiet), so any two pieces meet. A site's cave is a LAYOUT of them on a
// kKitCell grid in the hill (kitLayout: every piece under 2 m of the hill at least), turned a quarter at a time, and only
// its WAY IN grown for its own hillside (cave::build: the shelter at the mouth, a passage down to the first piece).
// kitAssemble writes it all as one cave::Out -- what ForestApp grows a cave from -- and names, for every 32-column tile
// of it, the piece's own tile that IS it: ForestApp draws those as the kit's shared models (World instances, turned), as
// the woods draw their trees
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

#include "world/cavegen.h"

namespace v2 {
namespace cave {

constexpr int kKitCell = 128;   // a piece's square, voxels (12.8 m): 4 x 4 of the live cave's 32-column tiles
constexpr int kKitFloor = 32;   // its floor over its bottom at an opening (a ramp's: at its low end)
constexpr int kKitStep = 64;    // a ramp's drop between its ends (6.4 m)
constexpr int kKitTop = 96;     // a level piece's top over its floor (its bottom + kKitCell)
constexpr int kKitBands = 3;    // grown at three depths -- the ore by depth (gold past 30 m, diamonds past 55 m)
constexpr int kKitCover = 20;   // rock over a piece's top, at least, under the hill's ground (voxels)
enum KitKind : uint8_t { kKitStraight, kKitBend, kKitTee, kKitCross, kKitEnd, kKitRoomEnd, kKitRoomThrough, kKitRoomTee, kKitRamp, kKitKinds };
// THE SIDES (a piece's own frame, x along u, z along v; a world one the same on the world's x, z): 0 W (-x), 1 N (+z),
// 2 E (+x), 3 S (-z). A piece turned r quarters has its side d on the world's side (d + 4 - r) & 3
constexpr int kDirX[4] = {-1, 0, 1, 0}, kDirZ[4] = {0, 1, 0, -1};
inline uint8_t kitOpen(int k) {
    switch (k) {
    case kKitStraight: case kKitRoomThrough: case kKitRamp: return 1 | 4;
    case kKitBend: return 1 | 2;
    case kKitTee: case kKitRoomTee: return 1 | 2 | 4;
    case kKitCross: return 15;
    default: return 1;   // (an end, a room at an end: its way in only)
    }
}
inline int kitH(int k) { return k == kKitRamp ? kKitCell + kKitStep : kKitCell; }
inline float kitBandDown(int b) { return b == 0 ? 12.0f : b == 1 ? 40.0f : 70.0f; }   // its floor under the made-up mouth, m
inline int kitBandOf(float downM) { return downM < 26.0f ? 0 : downM < 55.0f ? 1 : 2; }
inline const char *kitName(int k) {
    static const char *n[kKitKinds] = {"tunnel", "bend", "tee", "cross", "dead end", "room (end)", "room", "room (tee)", "ramp"};
    return k >= 0 && k < kKitKinds ? n[k] : "?";
}
// a piece voxel (x, z) turned r quarters, in its own square
inline void kitRot(int r, int x, int z, int *X, int *Z) {
    constexpr int M = kKitCell - 1;
    switch (r & 3) {
    case 0: *X = x, *Z = z; break;
    case 1: *X = M - z, *Z = x; break;
    case 2: *X = M - x, *Z = M - z; break;
    default: *X = z, *Z = M - x; break;
    }
}
inline void kitRotF(int r, double x, double z, double *X, double *Z) {   // (a point: voxel corners at whole numbers)
    constexpr double M = kKitCell;
    switch (r & 3) {
    case 0: *X = x, *Z = z; break;
    case 1: *X = M - z, *Z = x; break;
    case 2: *X = M - x, *Z = M - z; break;
    default: *X = z, *Z = M - x; break;
    }
}
inline void kitRotDir(int r, int dx, int dz, int *X, int *Z) {
    switch (r & 3) {
    case 0: *X = dx, *Z = dz; break;
    case 1: *X = -dz, *Z = dx; break;
    case 2: *X = -dx, *Z = -dz; break;
    default: *X = dz, *Z = -dx; break;
    }
}

// A PIECE'S SHAPE, in a made-up frame: its square from u kKitU0 (v -6.4 .. 6.4), its floor kitBandDown under the mouth --
// far in and deep, so cave::build dresses all of it as the cave's dark heart (no mouth light, no seal, no rocky mouth)
constexpr float kKitU0 = 100.0f;
inline Shape kitShape(int kind, int band) {
    constexpr float C = kKitCell * 0.1f, H = 0.5f * C, rh = 2.0f, rv = 1.75f, out = 1.0f;
    const float F = -kitBandDown(band);   // (the floor at an opening; a ramp's low end)
    const float cu = kKitU0 + H;
    Shape s;
    const uint8_t op = kitOpen(kind);
    if (kind == kKitRamp) {   // (W the high end, E the low: half a metre down a metre)
        const float up = kKitStep * 0.1f, slope = up / C;
        s.tubes.push_back({kKitU0 - out, 0.0f, F + up + slope * out, kKitU0 + C + out, 0.0f, F - slope * out, rh, rv});
        s.rooms.push_back({cu, 0.0f, F + 0.5f * up + 1.6f, 1.9f, 1.9f, 1.7f, F + 0.5f * up});
    } else {
        for (int d = 0; d < 4; ++d)
            if (op & (1u << d)) s.tubes.push_back({cu + float(kDirX[d]) * (H + out), float(kDirZ[d]) * (H + out), F, cu, 0.0f, F, rh, rv});
        if (kind == kKitRoomEnd || kind == kKitRoomThrough || kind == kKitRoomTee) s.rooms.push_back({cu, 0.0f, F + 2.2f, 4.0f, 3.8f, 3.6f, F});
        else if (kind == kKitEnd) s.rooms.push_back({cu - 0.8f, 0.0f, F + 1.6f, 2.6f, 2.4f, 2.0f, F});
        else s.rooms.push_back({cu, 0.0f, F + 1.6f, 2.1f, 2.1f, 1.9f, F});   // (a junction's bulge)
    }
    s.u0 = kKitU0 - 3.0f, s.u1 = kKitU0 + C + 3.0f, s.v0 = -H - 3.0f, s.v1 = H + 3.0f;
    s.hallU = 10.0f;   // (all of it past the heart: the dark's dressing)
    s.quiet = 1, s.qu0 = kKitU0, s.qu1 = kKitU0 + C, s.qv0 = -H, s.qv1 = H;
    return s;
}

// A PIECE, GROWN: its voxels (x + z*kKitCell + y*kKitCell^2, the cave's palette entries, 0 air) -- every voxel of its block
// that is not the cave's air is rock -- and everything else cave::build laid in it, in its own voxels
struct KitPiece {
    uint8_t kind = 0, band = 0;
    int h = 0;
    std::vector<uint8_t> vox, walk;
    std::vector<Out::Flora> flora;
    std::vector<std::array<double, 3>> lights;   // x, y, z (voxel units, corners whole)
    std::vector<std::array<int, 7>> deposits;
    std::vector<std::array<int, 3>> roosts, runs, drips;
    std::vector<Out::Shroom> shrooms;
    long carved = 0;
};

inline bool kitBuild(int kind, int band, const uint8_t surface[kSurfaceN][3], const std::vector<VoxModel> *shrooms, const VoxModel *web,
                     KitPiece *P, decltype(VoxModel::pal) *pal) {
    const Shape S = kitShape(kind, band);
    constexpr int G = 3000;   // (the made-up hill: flat, 300 m over its datum)
    const std::function<int(int64_t, int64_t)> topVox = [](int64_t, int64_t) { return 3000; };
    const std::function<int(int64_t, int64_t)> look = [](int64_t, int64_t) { return 0; };
    Out o;
    if (!build(0.0, 0.0, 1.0f, 0.0f, topVox, look, surface, &o, S, shrooms, web)) return false;
    if (pal) *pal = o.model.pal;
    const int N = kKitCell, Hh = kitH(kind);
    const int64_t X0 = int64_t(std::lround(kKitU0 / 0.1)), Z0 = -kKitCell / 2;
    const int Y0 = G + int(std::lround(-double(kitBandDown(band)) / 0.1)) - kKitFloor;   // (its bottom, voxels over the datum)
    P->kind = uint8_t(kind), P->band = uint8_t(band), P->h = Hh, P->carved = o.carved;
    P->vox.assign(size_t(N) * N * Hh, kGraniteC);
    P->walk.assign(size_t(N) * N * Hh, 1);
    const size_t OP = size_t(o.sx) * size_t(o.sz);
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int64_t ox = X0 + x - o.ci0, oz = Z0 + z - o.cj0;
            if (ox < 0 || oz < 0 || ox >= o.sx || oz >= o.sz) continue;
            const size_t oc = size_t(ox) + size_t(oz) * size_t(o.sx);
            int lo = INT_MAX, hi = -1;   // (the model's rows in this column: the rock round the air -- out of them, the hill's)
            for (int y = 0; y < o.sy; ++y)
                if (o.model.m[oc + size_t(y) * OP]) lo = std::min(lo, y), hi = y;
            if (hi < lo) continue;
            for (int y = 0; y < Hh; ++y) {
                const int oy = Y0 + y - o.baseVox;
                if (oy < lo || oy > hi) continue;
                const size_t pi = size_t(x) + size_t(z) * N + size_t(y) * N * N;
                P->vox[pi] = o.model.m[oc + size_t(oy) * OP];
                P->walk[pi] = o.walk[oc + size_t(oy) * OP];
            }
        }
    // (the rest in the piece's voxels: off its block, dropped)
    const int dx = int(o.ci0 - X0), dz = int(o.cj0 - Z0), dy = o.baseVox - Y0;
    auto inP = [&](int x, int y, int z) { return x >= 0 && z >= 0 && y >= 0 && x < N && z < N && y < Hh; };
    for (const Out::Flora &f : o.flora) {
        Out::Flora g = f;
        g.px += dx, g.py += dy, g.pz += dz;
        g.cells.clear();
        for (const auto &c : f.cells)
            if (inP(c[0] + dx, c[1] + dy, c[2] + dz)) g.cells.push_back({c[0] + dx, c[1] + dy, c[2] + dz, c[3]});
        if (!g.cells.empty()) P->flora.push_back(std::move(g));
    }
    for (const auto &l : o.lights) {
        const double x = l[0] / 0.1 - double(X0), y = l[1] - double(Y0), z = l[2] / 0.1 - double(Z0);
        if (x >= 0 && z >= 0 && y >= 0 && x < N && z < N && y < Hh) P->lights.push_back({x, y, z});
    }
    for (const auto &d : o.deposits)
        if (inP(d[0] + dx, d[1] + dy, d[2] + dz)) P->deposits.push_back({d[0] + dx, d[1] + dy, d[2] + dz, d[3], d[4], d[5], d[6]});
    auto move3 = [&](const std::vector<std::array<int, 3>> &a, std::vector<std::array<int, 3>> *b) {
        for (const auto &p : a)
            if (inP(p[0] + dx, p[1] + dy, p[2] + dz)) b->push_back({p[0] + dx, p[1] + dy, p[2] + dz});
    };
    move3(o.roosts, &P->roosts), move3(o.runs, &P->runs), move3(o.drips, &P->drips);
    for (const Out::Shroom &sh : o.shrooms) {
        Out::Shroom t = sh;
        t.x0 += dx, t.z0 += dz, t.y0 += dy;
        if (inP(t.x0, t.y0, t.z0) && inP(t.x0 + t.w - 1, t.y0, t.z0 + t.d - 1)) P->shrooms.push_back(std::move(t));
    }
    return true;
}

// A SITE'S LAYOUT: its pieces on the world-square grid, cell (cx, cz) the world columns [gx0 + cx*kKitCell, ...) and the
// same on z; a cell's level L has its floor at floor0 - L*kKitStep voxels over the datum (a ramp entered at L goes to L+1)
struct KitPlace { int piece = -1, kind = 0, band = 0, rot = 0, cx = 0, cz = 0, level = 0, bottom = 0; };
struct KitLayout {
    std::vector<KitPlace> cells;
    int64_t gx0 = 0, gz0 = 0;
    int floor0 = 0;
    int inDir = 2;                      // the world side the way in comes from into the first cell (its opening faces the mouth)
    double openX = 0.0, openZ = 0.0;    // ...that opening's middle, world metres, on its floor
};
inline int kitPieceIndex(int kind, int band) { return kind * kKitBands + band; }

// topVox: the snapshot of the hill's ground (INT_MIN water or off it); (bi0, bj0, bw, bd) the columns it covers
template <class TopF>
inline bool kitLayout(int seed, double wx, double wz, float ux, float uz, int mouthTop, const TopF &topVox, int64_t bi0, int64_t bj0,
                      int bw, int bd, KitLayout *K) {
    std::mt19937 rng(uint32_t(seed) * 2654435761u + 7u);
    auto uni = [&]() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng); };
    // INTO THE HILL, a world side: the way in squared
    const int d0 = std::fabs(ux) >= std::fabs(uz) ? (ux > 0 ? 2 : 0) : (uz > 0 ? 1 : 3);
    K->inDir = (d0 + 2) & 3;
    // a cell's rock top (voxels over the datum) fits under the hill: every 8th column and its edges, 2 m of rock over it
    auto fits = [&](int64_t cx0, int64_t cz0, int topV) {
        if (cx0 < bi0 || cz0 < bj0 || cx0 + kKitCell > bi0 + bw || cz0 + kKitCell > bj0 + bd) return false;
        for (int a = 0; a <= kKitCell; a += 8)
            for (int b = 0; b <= kKitCell; b += 8) {
                const int T = topVox(cx0 + std::min(a, kKitCell - 1), cz0 + std::min(b, kKitCell - 1));
                if (T == INT_MIN || T < topV + kKitCover) return false;
            }
        return true;
    };
    // THE FIRST CELL: along the way in, its middle D + 6.4 m from the mouth, its floor as high as the hill over it lets it
    // be and never steeper than 0.45 down from the shelter's floor (-0.6 m at 8 m in)
    bool found = false;
    for (float D = 8.0f; D <= 48.0f && !found; D += 1.6f) {
        const double cxm = wx + double(kDirX[d0]) * (D + 6.4), czm = wz + double(kDirZ[d0]) * (D + 6.4);
        const int64_t cx0 = int64_t(std::floor(cxm / 0.1)) - kKitCell / 2, cz0 = int64_t(std::floor(czm / 0.1)) - kKitCell / 2;
        int minT = INT_MAX;
        for (int a = 0; a <= kKitCell; a += 8)
            for (int b = 0; b <= kKitCell; b += 8) {
                const int T = topVox(cx0 + std::min(a, kKitCell - 1), cz0 + std::min(b, kKitCell - 1));
                minT = std::min(minT, T == INT_MIN ? INT_MIN / 2 : T);
            }
        const int fl = std::min(minT - kKitTop - kKitCover, mouthTop - 6);
        const int lowest = mouthTop - 6 - int(0.45f * (D - 8.0f) * 10.0f) - 10;
        if (fl < lowest || !fits(cx0, cz0, fl + kKitTop)) continue;
        K->gx0 = cx0, K->gz0 = cz0, K->floor0 = fl;
        K->openX = (double(cx0) + kKitCell / 2 + kDirX[K->inDir] * kKitCell / 2) * 0.1;
        K->openZ = (double(cz0) + kKitCell / 2 + kDirZ[K->inDir] * kKitCell / 2) * 0.1;
        found = true;
    }
    if (!found) return false;
    // THE WAY IN'S ROOM: no piece but the first within 4 m of the line from the mouth to its opening, nor within 14 m of the
    // mouth (the shelter) -- its columns are the way in's (kitAssemble lets a piece's take them: the passage was cut off)
    auto clearOfWayIn = [&](int cx, int cz) {
        if (cx == 0 && cz == 0) return true;
        const double x0 = double(K->gx0 + int64_t(cx) * kKitCell) * 0.1, z0 = double(K->gz0 + int64_t(cz) * kKitCell) * 0.1;
        const double x1 = x0 + kKitCell * 0.1, z1 = z0 + kKitCell * 0.1;
        for (int i = 0; i <= 40; ++i) {   // (the line, every half metre or so)
            const double t = double(i) / 40.0, px = wx + (K->openX - wx) * t, pz = wz + (K->openZ - wz) * t;
            const double dx = std::max({x0 - px, 0.0, px - x1}), dz = std::max({z0 - pz, 0.0, pz - z1});
            if (dx * dx + dz * dz < (i == 0 ? 14.0 * 14.0 : 4.0 * 4.0)) return false;
        }
        return true;
    };
    // THE GROWTH: ports (a cell to fill, the side it is entered from, its level), first in first out
    struct Port { int cx, cz, from, level; };
    std::vector<Port> q{{0, 0, K->inDir, 0}};
    std::vector<std::array<int, 2>> taken{{0, 0}};   // (every cell placed or promised a piece)
    auto isTaken = [&](int cx, int cz) {
        for (const auto &t : taken)
            if (t[0] == cx && t[1] == cz) return true;
        return false;
    };
    const int maxCells = 10 + int(uni() * 14.0f), kR = 5;
    auto floorOf = [&](int L) { return K->floor0 - L * kKitStep; };
    for (size_t qi = 0; qi < q.size(); ++qi) {
        const Port p = q[qi];
        const int64_t cx0 = K->gx0 + int64_t(p.cx) * kKitCell, cz0 = K->gz0 + int64_t(p.cz) * kKitCell;
        const bool room = int(K->cells.size() + (q.size() - qi)) < maxCells;   // (room for more than this one)
        // the candidates: a kind and a quarter-turn whose way in is p.from; each other side to a free cell that fits
        static const float kW[kKitKinds] = {3.0f, 2.2f, 1.1f, 0.5f, 0.3f, 0.6f, 1.3f, 0.8f, 2.2f};
        struct Cand { int kind, rot; float w; };
        std::vector<Cand> cands;
        for (int k = 0; k < kKitKinds; ++k) {
            const uint8_t op = kitOpen(k);
            const int nOpen = (op & 1) + (op >> 1 & 1) + (op >> 2 & 1) + (op >> 3 & 1);
            if (!room && nOpen > 1) continue;
            if (room && nOpen == 1 && K->cells.size() < 3) continue;   // (never a stub of a cave)
            for (int r = 0; r < 4; ++r) {
                // its way in: local side W (a ramp's high end) on the world side p.from
                if (((0 + 4 - r) & 3) != p.from) continue;
                const int L1 = k == kKitRamp ? p.level + 1 : p.level;   // (the level its other sides open at)
                const int bottom = (k == kKitRamp ? floorOf(p.level + 1) : floorOf(p.level)) - kKitFloor;
                if (!fits(cx0, cz0, bottom + kitH(k))) continue;
                bool ok = true;
                for (int d = 1; d < 4 && ok; ++d) {
                    if (!(op & (1u << d))) continue;
                    const int wd = (d + 4 - r) & 3, nx = p.cx + kDirX[wd], nz = p.cz + kDirZ[wd];
                    if (std::abs(nx) > kR || std::abs(nz) > kR || isTaken(nx, nz) || !clearOfWayIn(nx, nz)) { ok = false; break; }
                    // (the cell it opens to must hold at least a dead end at that level)
                    const int nb = floorOf(L1) - kKitFloor;
                    if (!fits(K->gx0 + int64_t(nx) * kKitCell, K->gz0 + int64_t(nz) * kKitCell, nb + kKitCell)) ok = false;
                }
                // (back toward the mouth past the first cell: never -- a piece out under the face)
                // (a ramp the likelier the shallower the cave still is: it goes DOWN, as the noise cave did)
                if (ok) cands.push_back({k, r, kW[k] * (k == kKitRamp && p.level < 4 ? 2.5f : 1.0f)});
            }
        }
        Cand pick{kKitEnd, 0, 1.0f};
        for (int r = 0; r < 4; ++r)
            if (((0 + 4 - r) & 3) == p.from) pick.rot = r;
        if (!cands.empty()) {
            float sum = 0.0f;
            for (const Cand &c : cands) sum += c.w;
            float t = uni() * sum;
            for (const Cand &c : cands)
                if ((t -= c.w) <= 0.0f) { pick = c; break; }
        }
        KitPlace pl;
        pl.kind = pick.kind, pl.rot = pick.rot, pl.cx = p.cx, pl.cz = p.cz, pl.level = p.level;
        pl.bottom = (pick.kind == kKitRamp ? floorOf(p.level + 1) : floorOf(p.level)) - kKitFloor;
        pl.band = kitBandOf(float(mouthTop - (pl.bottom + kKitFloor)) * 0.1f);
        pl.piece = kitPieceIndex(pl.kind, pl.band);
        K->cells.push_back(pl);
        const uint8_t op = kitOpen(pick.kind);
        for (int d = 1; d < 4; ++d) {
            if (!(op & (1u << d))) continue;
            const int wd = (d + 4 - pick.rot) & 3, nx = p.cx + kDirX[wd], nz = p.cz + kDirZ[wd];
            taken.push_back({nx, nz});
            q.push_back({nx, nz, (wd + 2) & 3, pick.kind == kKitRamp ? p.level + 1 : p.level});
        }
    }
    return true;
}

// THE WAY IN, for the site's own hillside: the first cave's rock shelter at the mouth (twice its first size, as the noise
// cave's) and one passage from its back down to the first piece's opening -- the same bore, the noise faded out as it
// comes to it -- running on a metre into the piece (cut off there by kitAssemble)
inline Shape kitMouthShape(const KitLayout &K, double wx, double wz, float ux, float uz, int mouthTop) {
    Shape s;
    s.rooms = {{5.2f, 0.0f, 1.8f, 7.2f, 6.8f, 5.0f, -1.2f}};   // (firstShape's shelter, k = 2)
    const double ox = K.openX - wx, oz = K.openZ - wz;
    const float uo = float(ox * ux + oz * uz), vo = float(ox * -uz + oz * ux), fo = float(K.floor0 - mouthTop) * 0.1f;
    const int d0 = (K.inDir + 2) & 3;   // (on into the piece)
    const float iu = float(kDirX[d0]) * ux + float(kDirZ[d0]) * uz, iv = float(kDirX[d0]) * -uz + float(kDirZ[d0]) * ux;
    s.tubes.push_back({8.0f, 0.0f, -1.4f, uo, vo, fo, 2.0f, 1.75f});
    s.tubes.push_back({uo, vo, fo, uo + iu, vo + iv, fo, 2.0f, 1.75f});
    s.u0 = -12.0f, s.u1 = std::max(uo + 4.0f, 20.0f), s.v0 = std::min(-12.0f, vo - 6.0f), s.v1 = std::max(12.0f, vo + 6.0f);
    s.hallU = std::max(10.0f, uo);
    s.quiet = 2, s.qu0 = s.qu1 = uo, s.qv0 = s.qv1 = vo;
    return s;
}

// THE CAVE AS ONE Out: the way in (mouth, grown for its hillside -- dropped wherever a piece's columns are) and every
// piece turned and set in its cell. tileKit: per 32-column tile of the result, -1 or the kit tile that is it
// (piece * 16 + its own tile row * 4 + column) | rot << 16
inline void kitAssemble(const KitLayout &K, const std::vector<KitPiece> &kit, const Out &mouth, Out *o, std::vector<int> *tileKit,
                        std::vector<int> *tileY0, const std::function<int(int64_t, int64_t)> &topVox) {
    constexpr int N = kKitCell, kTile = 32;
    // THE BOX: the mouth's and every cell's, its corner on the cells' 32-column grid
    int64_t x0 = mouth.ci0, z0 = mouth.cj0, x1 = mouth.ci0 + mouth.sx, z1 = mouth.cj0 + mouth.sz;
    int y0 = mouth.baseVox, y1 = mouth.baseVox + mouth.sy;
    for (const KitPlace &c : K.cells) {
        const int64_t cx0 = K.gx0 + int64_t(c.cx) * N, cz0 = K.gz0 + int64_t(c.cz) * N;
        x0 = std::min(x0, cx0), z0 = std::min(z0, cz0), x1 = std::max(x1, cx0 + N), z1 = std::max(z1, cz0 + N);
        y0 = std::min(y0, c.bottom), y1 = std::max(y1, c.bottom + kit[size_t(c.piece)].h);
    }
    auto floorDiv = [](int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    x0 = K.gx0 + floorDiv(x0 - K.gx0, kTile) * kTile, z0 = K.gz0 + floorDiv(z0 - K.gz0, kTile) * kTile;
    const int SX = int(x1 - x0), SZ = int(z1 - z0), SY = y1 - y0;
    o->ci0 = x0, o->cj0 = z0, o->sx = SX, o->sz = SZ, o->sy = SY, o->baseVox = y0;
    o->model.pal = mouth.model.pal;
    const size_t cols = size_t(SX) * size_t(SZ), plane = cols;
    o->model.m.assign(cols * size_t(SY), 0);
    o->walk.assign(cols * size_t(SY), 0);
    // which cell each column is in (-1 none)
    std::vector<int> cellOf(cols, -1);
    for (int ci = 0; ci < int(K.cells.size()); ++ci) {
        const KitPlace &c = K.cells[size_t(ci)];
        const int ox = int(K.gx0 + int64_t(c.cx) * N - x0), oz = int(K.gz0 + int64_t(c.cz) * N - z0);
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) cellOf[size_t(ox + x) + size_t(oz + z) * size_t(SX)] = ci;
    }
    // THE MOUTH'S, off the cells
    const int mdx = int(mouth.ci0 - x0), mdz = int(mouth.cj0 - z0), mdy = mouth.baseVox - y0;
    const size_t mplane = size_t(mouth.sx) * size_t(mouth.sz);
    for (int z = 0; z < mouth.sz; ++z)
        for (int x = 0; x < mouth.sx; ++x) {
            const size_t c = size_t(x + mdx) + size_t(z + mdz) * size_t(SX);
            if (cellOf[c] >= 0) continue;
            for (int y = 0; y < mouth.sy; ++y) {
                const size_t mi = size_t(x) + size_t(z) * size_t(mouth.sx) + size_t(y) * mplane;
                o->model.m[c + size_t(y + mdy) * plane] = mouth.model.m[mi];
                o->walk[c + size_t(y + mdy) * plane] = mouth.walk[mi];
            }
        }
    // THE CELLS', turned
    for (const KitPlace &c : K.cells) {
        const KitPiece &P = kit[size_t(c.piece)];
        const int ox = int(K.gx0 + int64_t(c.cx) * N - x0), oz = int(K.gz0 + int64_t(c.cz) * N - z0), oy = c.bottom - y0;
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                int X = 0, Z = 0;
                kitRot(c.rot, x, z, &X, &Z);
                const size_t dc = size_t(ox + X) + size_t(oz + Z) * size_t(SX);
                for (int y = 0; y < P.h; ++y) {
                    const size_t si = size_t(x) + size_t(z) * N + size_t(y) * N * N;
                    o->model.m[dc + size_t(y + oy) * plane] = P.vox[si];
                    o->walk[dc + size_t(y + oy) * plane] = P.walk[si];
                }
            }
    }
    // THE GROUND'S PART: every column the mouth owned off the cells and every cell's; the mouth's dug and rocky; the
    // hollow (the mouth's, and a cell's whole block but its outer 2 voxels)
    o->hollow.assign(cols, 0u);
    o->surf.assign(cols, INT_MIN);
    for (const auto &p : mouth.owned) {
        const int64_t x = p.first - x0, z = p.second - z0;
        if (x < 0 || z < 0 || x >= SX || z >= SZ || cellOf[size_t(x) + size_t(z) * size_t(SX)] >= 0) continue;
        o->owned.push_back(p);
    }
    for (const auto &p : mouth.dug) {
        const int64_t x = p.first - x0, z = p.second - z0;
        if (x >= 0 && z >= 0 && x < SX && z < SZ && cellOf[size_t(x) + size_t(z) * size_t(SX)] < 0) o->dug.push_back(p);
    }
    o->rocky = mouth.rocky;
    for (int z = 0; z < mouth.sz; ++z)
        for (int x = 0; x < mouth.sx; ++x) {
            const size_t c = size_t(x + mdx) + size_t(z + mdz) * size_t(SX), mc = size_t(x) + size_t(z) * size_t(mouth.sx);
            if (cellOf[c] >= 0) continue;
            o->hollow[c] = mouth.hollow[mc];
            o->surf[c] = mouth.surf[mc];
        }
    for (size_t c = 0; c < cols; ++c) {
        if (cellOf[c] < 0) continue;
        const KitPlace &k = K.cells[size_t(cellOf[c])];
        const int64_t wx = x0 + int64_t(c % size_t(SX)), wz = z0 + int64_t(c / size_t(SX));
        o->owned.push_back({wx, wz});
        o->hollow[c] = uint32_t(k.bottom + 2) | uint32_t(k.bottom + kit[size_t(k.piece)].h - 2) << 16;
        o->surf[c] = topVox(wx, wz);
    }
    // each column's highest walk voxel + 1
    o->colTop.assign(cols, 0);
    for (int y = 0; y < SY; ++y)
        for (size_t c = 0; c < cols; ++c)
            if (o->walk[c + size_t(y) * plane]) o->colTop[c] = int16_t(y + 1);
    // THE REST: the mouth's moved, every cell's turned and moved
    auto mv = [&](int x, int y, int z) { return std::array<int, 3>{x + mdx, y + mdy, z + mdz}; };
    for (const Out::Flora &f : mouth.flora) {
        bool keep = true;
        Out::Flora g = f;
        g.px += mdx, g.py += mdy, g.pz += mdz;
        for (auto &c : g.cells) {
            c[0] += mdx, c[1] += mdy, c[2] += mdz;
            if (cellOf[size_t(c[0]) + size_t(c[2]) * size_t(SX)] >= 0) keep = false;
        }
        if (keep) o->flora.push_back(std::move(g));
    }
    auto offCells = [&](int x, int z) { return x >= 0 && z >= 0 && x < SX && z < SZ && cellOf[size_t(x) + size_t(z) * size_t(SX)] < 0; };
    for (const auto &l : mouth.lights) {
        const int x = int(std::floor(l[0] / 0.1)) - int(x0), z = int(std::floor(l[2] / 0.1)) - int(z0);
        if (offCells(x, z)) o->lights.push_back(l);
    }
    for (const auto &d : mouth.deposits)
        if (offCells(d[0] + mdx, d[2] + mdz)) o->deposits.push_back({d[0] + mdx, d[1] + mdy, d[2] + mdz, d[3], d[4], d[5], d[6]});
    auto mv3 = [&](const std::vector<std::array<int, 3>> &a, std::vector<std::array<int, 3>> *b) {
        for (const auto &p : a) {
            const auto q = mv(p[0], p[1], p[2]);
            if (offCells(q[0], q[2])) b->push_back(q);
        }
    };
    mv3(mouth.roosts, &o->roosts), mv3(mouth.runs, &o->runs), mv3(mouth.drips, &o->drips);
    for (const Out::Shroom &sh : mouth.shrooms) {
        Out::Shroom t = sh;
        t.x0 += mdx, t.z0 += mdz, t.y0 += mdy;
        if (offCells(t.x0, t.z0)) o->shrooms.push_back(std::move(t));
    }
    for (const KitPlace &c : K.cells) {
        const KitPiece &P = kit[size_t(c.piece)];
        const int ox = int(K.gx0 + int64_t(c.cx) * N - x0), oz = int(K.gz0 + int64_t(c.cz) * N - z0), oy = c.bottom - y0;
        auto at = [&](int x, int y, int z) {
            int X = 0, Z = 0;
            kitRot(c.rot, x, z, &X, &Z);
            return std::array<int, 3>{ox + X, oy + y, oz + Z};
        };
        for (const Out::Flora &f : P.flora) {
            Out::Flora g;
            g.kind = f.kind;
            const auto pp = at(f.px, f.py, f.pz);
            g.px = pp[0], g.py = pp[1], g.pz = pp[2];
            for (const auto &q : f.cells) {
                const auto w = at(q[0], q[1], q[2]);
                g.cells.push_back({w[0], w[1], w[2], q[3]});
            }
            o->flora.push_back(std::move(g));
        }
        for (const auto &l : P.lights) {
            double X = 0.0, Z = 0.0;
            kitRotF(c.rot, l[0], l[2], &X, &Z);
            o->lights.push_back({(double(x0) + ox + X) * 0.1, double(y0) + oy + l[1], (double(z0) + oz + Z) * 0.1});
        }
        for (const auto &d : P.deposits) {
            const auto w = at(d[0], d[1], d[2]);
            int ax = 0, az = 0;
            kitRotDir(c.rot, d[4], d[6], &ax, &az);
            o->deposits.push_back({w[0], w[1], w[2], d[3], ax, d[5], az});
        }
        auto put3 = [&](const std::vector<std::array<int, 3>> &a, std::vector<std::array<int, 3>> *b) {
            for (const auto &p : a) b->push_back(at(p[0], p[1], p[2]));
        };
        put3(P.roosts, &o->roosts), put3(P.runs, &o->runs), put3(P.drips, &o->drips);
        for (const Out::Shroom &sh : P.shrooms) {   // (its footprint, column tops and voxels turned)
            int ax = 0, az = 0, bx = 0, bz = 0;
            kitRot(c.rot, sh.x0, sh.z0, &ax, &az), kitRot(c.rot, sh.x0 + sh.w - 1, sh.z0 + sh.d - 1, &bx, &bz);
            Out::Shroom t;
            t.x0 = ox + std::min(ax, bx), t.z0 = oz + std::min(az, bz), t.y0 = oy + sh.y0, t.h = sh.h;
            t.w = std::abs(bx - ax) + 1, t.d = std::abs(bz - az) + 1;
            t.top.assign(size_t(t.w) * size_t(t.d), int16_t(0));
            t.vol.assign(size_t(t.w) * size_t(t.d) * size_t(std::max(1, t.h)), 0);
            for (int b = 0; b < sh.d; ++b)
                for (int a = 0; a < sh.w; ++a) {
                    int X = 0, Z = 0;
                    kitRot(c.rot, sh.x0 + a, sh.z0 + b, &X, &Z);
                    const int na = ox + X - t.x0, nb = oz + Z - t.z0;
                    const size_t sc = size_t(a) + size_t(b) * size_t(sh.w), nc = size_t(na) + size_t(nb) * size_t(t.w);
                    if (sc < sh.top.size()) t.top[nc] = sh.top[sc];
                    for (int y = 0; y < sh.h; ++y) {
                        const size_t si = sc + size_t(y) * size_t(sh.w) * size_t(sh.d);
                        if (si < sh.vol.size()) t.vol[nc + size_t(y) * size_t(t.w) * size_t(t.d)] = sh.vol[si];
                    }
                }
            o->shrooms.push_back(std::move(t));
        }
        o->carved += P.carved;
    }
    o->carved += mouth.carved;
    o->dugShort = mouth.dugShort, o->dugShortMax = mouth.dugShortMax, o->rocky = mouth.rocky;
    o->mouthBoulders = mouth.mouthBoulders, o->mouthRock = mouth.mouthRock, o->mouthLoose = mouth.mouthLoose;
    for (const auto &d : o->deposits) (d[3] == 0 ? o->coal : d[3] == 1 ? o->iron : d[3] == 2 ? o->amethyst : d[3] == 3 ? o->gold : o->diamonds)++;
    // THE TILES THAT ARE THE KIT'S: a 32-column tile wholly in a cell is that piece's own tile, turned
    const int tX = (SX + kTile - 1) / kTile, tZ = (SZ + kTile - 1) / kTile;
    tileKit->assign(size_t(tX) * size_t(tZ), -1);
    tileY0->assign(size_t(tX) * size_t(tZ), 0);
    for (int tz = 0; tz < tZ; ++tz)
        for (int tx = 0; tx < tX; ++tx) {
            const int X = tx * kTile, Z = tz * kTile;
            if (X + kTile > SX || Z + kTile > SZ) continue;
            const int ci = cellOf[size_t(X) + size_t(Z) * size_t(SX)];
            if (ci < 0) continue;
            const KitPlace &c = K.cells[size_t(ci)];
            const int ox = int(K.gx0 + int64_t(c.cx) * N - x0), oz = int(K.gz0 + int64_t(c.cz) * N - z0);
            // the world tile's quarter of the cell -> the piece's own (the turn undone on the tile's middle)
            const int mx = X - ox + kTile / 2, mz = Z - oz + kTile / 2;
            int lx = 0, lz = 0;   // (the piece's own tile whose middle the turn puts on this one's)
            for (int ly = 0; ly < 4; ++ly)
                for (int lxq = 0; lxq < 4; ++lxq) {
                    int RX = 0, RZ = 0;
                    kitRot(c.rot, lxq * kTile + kTile / 2, ly * kTile + kTile / 2, &RX, &RZ);
                    if (RX / kTile == mx / kTile && RZ / kTile == mz / kTile) lx = lxq, lz = ly;
                }
            (*tileKit)[size_t(tx) + size_t(tz) * size_t(tX)] = (c.piece * 16 + lz * 4 + lx) | (c.rot << 16);
            (*tileY0)[size_t(tx) + size_t(tz) * size_t(tX)] = c.bottom - o->baseVox;
        }
}

}   // namespace cave
}   // namespace v2
