// ---------------------------------------------------------------------------
// vox.h -- a MagicaVoxel .vox reader, ported from voxelbit's rust/src/vox.rs.
//
// TWO COORDINATE SYSTEMS, AND THE ONE PLACE THEY MEET
// MagicaVoxel is Z-UP: a model's sz is its height and sx/sy are the ground
// plane. This renderer is Y-UP. The swap happens exactly once, in toWorld(),
// which emits the layout the stamper wants -- so nothing downstream has to
// remember which convention it is holding. Getting this wrong does not crash;
// it lays the tree on its side.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cstdlib>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/assetpak.h"   // the shipped archive -- see voxReadFile

namespace v2 {

// A parsed model in the file's own Z-up layout, indexed x + y*sx + z*sx*sy.
struct VoxModel {
    int sx = 0, sy = 0, sz = 0;
    std::vector<uint8_t> m;                    // palette indices; 0 is empty
    std::array<std::array<uint8_t, 4>, 255> pal{};  // entry i (1-based) is pal[i-1]

    uint8_t at(int x, int y, int z) const {
        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) return 0;
        return m[size_t(x) + size_t(y) * sx + size_t(z) * sx * sy];
    }
};

// -- HOW BIG A .vox IS ALLOWED TO CLAIM TO BE --------------------------------
//
// A SANITY CHECK ON A FILE, NOT A BUDGET. Nothing structural in this parser
// cares how large a model is -- every index is long long or size_t and the
// storage is one flat vector -- so this exists purely so that a truncated or
// hand-edited header claiming a few billion cells allocates nothing and is
// reported as a bad file instead.
//
// IT WAS 64 M AND NUKETOWN AT 3x DOES NOT FIT (user 2026-09-17: "revoxelize
// the nuketown scene and make it 3x bigger"). That map is 489 x 285 x 977 =
// 136 M cells, which is 130 MB as the uint8 grid this fills -- entirely
// ordinary, and it was being refused as "implausible model dimensions", which
// is the least helpful message it could have produced.
//
// ...AND 256 M DOES NOT FIT THE ARCADE (user 2026-09-18: "put it next to the
// depot map. move the maps 100 meters from one another"). Several maps in ONE
// grid is mostly AIR: a hundred metres of gap between two of them, across a
// 68 m frontage and 28 m of headroom, is 193 M cells of nothing on its own --
// more than the maps either side of it. The arcade as it stands is 677 x 285 x
// 2918 = 563 M.
//
// ...AND 768 M DOES NOT FIT IT EITHER, ONCE A MAP DOUBLES (user 2026-09-18:
// "revoxelize the canyons map. make it twice as large"). A dense grid is a
// BOX, so doubling one map costs eight times the cells AND doubles the
// frontage the gap has to span AND pads every other map out to the new width.
// Measured, the whole of it:
//
//     canyon at 2x   1355 x 473 x 1884   1207 M
//     the 100 m gap  1355 x 473 x 1000    641 M
//     nuketown       1355 x 473 x  977    626 M   (489 wide, padded to 1355)
//                                        -------
//                                        2475 M
//
// 3 G IS THE LINE NOW. What it costs is worth stating plainly, because the
// count is the smallest of the three numbers: the engine holds the level TWICE
// -- levelVol_ and the dressed levelDisplay_ -- so a grid this size is about
// **5 GB of host memory**, and the meshed result is tens of millions of
// triangles in the block BLAS. The .vox FILE does not grow with it (empty
// pieces are never written) and neither does VRAM per empty cell, so the thing
// to watch when this next moves is the TRIANGLE count the voxelizer prints,
// not this constant.
//
// GAP_M IN THE VOXELIZER IS THE CHEAPEST THING TO TURN DOWN if it ever has to
// come back: a quarter of this budget is a hundred metres of nothing.
inline constexpr long long kVoxMaxCells = 3072LL << 20;

// A model in WORLD layout: x and z horizontal, y vertical, indexed
// x + z*sx + y*sx*sz -- the same indexing the voxel grid uses.
struct VoxAsset {
    int sx = 0, sy = 0, sz = 0;  // sy is the height
    std::vector<uint8_t> a;

    uint8_t at(int x, int y, int z) const {
        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) return 0;
        return a[size_t(x) + size_t(z) * sx + size_t(y) * sx * sz];
    }
    int voxelCount() const {
        int n = 0;
        for (uint8_t v : a)
            if (v) ++n;
        return n;
    }
};

// MagicaVoxel's built-in palette, for files carrying no RGBA chunk. Generated
// from the documented 6x6x6 ramp rather than pasted as 255 literals.
inline std::array<std::array<uint8_t, 4>, 255> defaultPalette() {
    std::array<std::array<uint8_t, 4>, 255> p{};
    const uint8_t lv[6] = {255, 204, 153, 102, 51, 0};
    size_t i = 0;
    for (int r = 0; r < 6; ++r)
        for (int g = 0; g < 6; ++g)
            for (int b = 0; b < 6; ++b)
                if (i < 255) p[i++] = {lv[r], lv[g], lv[b], 255};
    return p;
}

inline int32_t i32le(const uint8_t *b, size_t o) {
    int32_t v;
    std::memcpy(&v, b + o, 4);
    return v;
}

// ---------------------------------------------------------------------------
// THE SCENE GRAPH, AND WHY A TREE NEEDS ONE
//
// A .vox XYZI record packs each coordinate in a single byte, so no one model
// can be more than 256 voxels on a side -- 25.6 m on this 10 cm grid. The 100 ft
// pines and birches are 305 voxels tall and do not fit in one.
//
// MagicaVoxel's own answer to that is the scene graph: a file may hold SEVERAL
// models, each placed by an nTRN transform, so a 30 m tree is two stacked
// objects rather than one illegal model. That is what tools/revoxel_trees_tall.py
// writes and what the code below composes back into the single grid the stamper
// wants. The files stay ordinary MagicaVoxel documents -- open one and you get
// pieces you can edit -- and the 256 ceiling applies to each PIECE, not to the
// tree.
//
// ONLY TRANSLATION IS HONOURED. Every sub-model shipped here is axis-aligned,
// and a rotated one would need the 3x3 basis packed into _r that this
// deliberately does not carry. A rotated file composes as though it were
// identity, which is visibly wrong rather than quietly wrong.
// ---------------------------------------------------------------------------

// One SIZE/XYZI pair, still pointing into the caller's buffer.
struct VoxChunkModel {
    int sx = 0, sy = 0, sz = 0;
    const uint8_t *voxels = nullptr;
    size_t voxelBytes = 0;
};

// A scene-graph node. nTRN carries one child and a translation, nGRP a list of
// children, nSHP a list of model indices -- one struct holds all three because
// the traversal treats them almost identically.
struct VoxNode {
    enum Kind { Trn, Grp, Shp };
    int id = -1;
    Kind kind = Trn;
    int tx = 0, ty = 0, tz = 0;
    std::vector<int> kids;  // child node ids, or model indices when kind is Shp
    std::string name;       // an nTRN's "_name" (MagicaVoxel's object name), else empty
    std::vector<int> kidFrame;   // a Shp's models' "_f" keys (-1: none) -- see voxShapeByFrame
};

// A SHAPE THAT SWAPS ITS MODEL BY FRAME (2026-10-26, flint_steel.vox: the spark's shape is an empty model at frame 0 and
// the spark at 1): with this set, a shape whose models carry "_f" keys places only the one keyed at or last before
// voxWantFrame(). Off by default -- the campfire's and the bow's frames share a shape and are read all at once.
inline bool &voxShapeByFrame() {
    thread_local bool on = false;
    return on;
}

// Walk a MagicaVoxel DICT: an int32 count, then that many (STRING key, STRING
// value) pairs, each STRING an int32 length followed by its bytes. Returns the
// offset just past the dict, or 0 if it runs off the end of the chunk -- so
// every caller can treat 0 as "malformed, stop". When wantKey is set the
// matching value is copied out.
inline size_t voxSkipDict(const std::vector<uint8_t> &raw, size_t o, size_t end,
                          const char *wantKey, std::string *value) {
    if (o + 4 > end) return 0;
    const int32_t n = i32le(raw.data(), o);
    o += 4;
    if (n < 0) return 0;
    for (int i = 0; i < n; ++i) {
        std::string kv[2];
        for (int half = 0; half < 2; ++half) {
            if (o + 4 > end) return 0;
            const int32_t len = i32le(raw.data(), o);
            o += 4;
            if (len < 0 || o + size_t(len) > end) return 0;
            kv[half].assign(reinterpret_cast<const char *>(raw.data()) + o, size_t(len));
            o += size_t(len);
        }
        if (wantKey && value && kv[0] == wantKey) *value = kv[1];
    }
    return o;
}

// WHICH ANIMATION FRAME a keyframed scene is composed at, and the highest
// frame the last parse saw. Thread-local, 0 by default, so every caller that
// never asks gets exactly what it always got.
inline int &voxWantFrame() {
    thread_local int f = 0;
    return f;
}
inline int &voxMaxFrame() {
    thread_local int f = 0;
    return f;
}

// "_t" is three space-separated integers. A malformed one leaves the
// translation at zero, which stacks that piece at the origin -- wrong, but in
// bounds.
inline void voxTranslation(const std::string &s, VoxNode *node) {
    int v[3] = {0, 0, 0};
    if (std::sscanf(s.c_str(), "%d %d %d", &v[0], &v[1], &v[2]) == 3) {
        node->tx = v[0];
        node->ty = v[1];
        node->tz = v[2];
    }
}

// One nTRN, nGRP or nSHP chunk. Anything that does not parse cleanly is dropped
// by the caller rather than failing the file: a graph we cannot read falls back
// to the single-model path, which is what this reader did before the graph
// existed.
inline bool voxParseNode(const std::vector<uint8_t> &raw, const uint8_t *id, size_t body,
                         size_t end, VoxNode *node) {
    size_t o = body;
    if (o + 4 > end) return false;
    node->id = i32le(raw.data(), o);
    o += 4;

    if (std::memcmp(id, "nTRN", 4) == 0) {
        node->kind = VoxNode::Trn;
        voxSkipDict(raw, o, end, "_name", &node->name);
        o = voxSkipDict(raw, o, end, nullptr, nullptr);
        if (!o || o + 16 > end) return false;
        const int child = i32le(raw.data(), o);
        const int frames = i32le(raw.data(), o + 12);
        o += 16;
        // The translation lives in the FRAME dict, not the node's own. A static
        // scene has exactly one frame; a keyframed one takes the one asked for
        // by voxWantFrame() -- frame 0 unless a caller set it (the goldfish's
        // swim is authored as per-slice keyframes -- see LakeLife::loadGoldfish)
        // -- or failing an exact key, the last one before it. A key with no
        // "_t" is the origin.
        int bestF = -1;
        for (int f = 0; f < frames; ++f) {
            std::string t, fr;
            const size_t o2 = voxSkipDict(raw, o, end, "_t", &t);
            if (!o2) return false;
            voxSkipDict(raw, o, end, "_f", &fr);
            o = o2;
            const int fi = fr.empty() ? f : std::atoi(fr.c_str());
            voxMaxFrame() = std::max(voxMaxFrame(), fi);
            if (f == 0 || (fi <= voxWantFrame() && fi > bestF)) {
                bestF = (f == 0 && fi > voxWantFrame()) ? -1 : fi;
                node->tx = node->ty = node->tz = 0;
                voxTranslation(t, node);
            }
        }
        node->kids.push_back(child);
        return true;
    }
    if (std::memcmp(id, "nGRP", 4) == 0) {
        node->kind = VoxNode::Grp;
        o = voxSkipDict(raw, o, end, nullptr, nullptr);
        if (!o || o + 4 > end) return false;
        const int n = i32le(raw.data(), o);
        o += 4;
        if (n < 0 || o + size_t(n) * 4 > end) return false;
        for (int i = 0; i < n; ++i) node->kids.push_back(i32le(raw.data(), o + size_t(i) * 4));
        return true;
    }
    if (std::memcmp(id, "nSHP", 4) == 0) {
        node->kind = VoxNode::Shp;
        o = voxSkipDict(raw, o, end, nullptr, nullptr);
        if (!o || o + 4 > end) return false;
        const int n = i32le(raw.data(), o);
        o += 4;
        if (n < 0) return false;
        for (int i = 0; i < n; ++i) {
            if (o + 4 > end) return false;
            node->kids.push_back(i32le(raw.data(), o));
            o += 4;
            std::string fr;
            voxSkipDict(raw, o, end, "_f", &fr);
            node->kidFrame.push_back(fr.empty() ? -1 : std::atoi(fr.c_str()));
            if (!fr.empty()) voxMaxFrame() = std::max(voxMaxFrame(), node->kidFrame.back());
            o = voxSkipDict(raw, o, end, nullptr, nullptr);  // per-model attributes
            if (!o) return false;
        }
        return true;
    }
    return false;
}

// Parse a .vox file into ONE model.
//
// Chunks are walked rather than assumed to be in a fixed order, and unknown
// ones (MATL, LAYR, rCAM and the rest) are skipped by their declared size -- a
// reader that assumed SIZE and XYZI came first would work on these files and
// break on the next MagicaVoxel export.
//
// A file holding one model is read exactly as it always was: the graph is
// ignored and the grid is that model's own. A file holding several is composed
// through its nTRN translations into one grid -- see the note above; that is
// how a tree taller than the format's own ceiling is stored.
//
// THIS CHANGED WHAT A MULTI-MODEL FILE MEANS HERE, so it is worth being plain
// about: voxParse used to return the FIRST model and silently drop the rest, and
// it now returns all of them assembled. That is the right reading for this
// function -- voxLoad means "one asset", and an asset in several pieces is still
// one asset -- while "several assets in one file" is what voxLoadAll below is
// for. The only shipped files carrying more than one model are flowers.vox and
// mushroom.vox; both go through voxLoadAll, so nothing in the engine reads them
// through here. A caller that wanted just the first model of a row wants
// voxLoadAll and an index.
// ---------------------------------------------------------------------------
// A FILE BEFORE ANYTHING IS COMPOSED: every shape the scene graph places, with
// the corner it places it at, and the palette they share.
//
// voxParse below flattens all of this into one grid, which is what a tree or a
// rock wants -- the stamper has no use for knowing a pine was authored in two
// pieces. The BOW does: its file is one arrow and six bow frames sharing a
// node, and composing them into a single grid would lay all seven on top of
// each other. It needs the pieces and their placements, which is exactly what
// voxParse computes on its way past and used to throw away.
//
// ONE WALK, TWO CONSUMERS. voxParse is a thin composer over this now rather
// than a second copy of the chunk reader: a .vox file is parsed in exactly one
// place, so a fix to the graph traversal cannot reach the trees and miss the
// bow.
// ---------------------------------------------------------------------------
struct VoxScene {
    struct Piece {
        int sx = 0, sy = 0, sz = 0;        // the model's own extent
        long long ox = 0, oy = 0, oz = 0;  // its MINIMUM corner in file space
        const uint8_t *voxels = nullptr;   // x, y, z, colour index quads
        size_t voxelBytes = 0;
        // WHICH nSHP NODE PUT IT THERE, and it is not decoration. MagicaVoxel
        // lets one shape carry SEVERAL models -- that is how the bow's seven
        // draw frames are authored, all on one node and all centred on the same
        // translation -- so "which piece belongs with which" is a question only
        // the shape can answer. Composing a file ignores it; the bow's strip is
        // built out of it. See parseBowStrip in render/bow.h.
        int shape = 0;
        // ...AND THE OBJECT'S NAME -- the nearest named nTRN above it (2026-10-14: the player edit wears the one named "new")
        std::string name;
    };
    // In scene-graph order, which is the order MagicaVoxel lists the shapes and
    // therefore the order an artist thinks of them in.
    std::vector<Piece> pieces;
    std::array<std::array<uint8_t, 4>, 255> pal{};

    // The colour index at (x, y, z) of one piece, in that piece's own frame.
    uint8_t at(size_t i, int x, int y, int z) const {
        const Piece &p = pieces[i];
        if (x < 0 || y < 0 || z < 0 || x >= p.sx || y >= p.sy || z >= p.sz) return 0;
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4)
            if (p.voxels[q] == x && p.voxels[q + 1] == y && p.voxels[q + 2] == z)
                return p.voxels[q + 3];
        return 0;
    }
};

// The pieces of a file, still pointing into `raw` -- which must outlive the
// scene, exactly as VoxChunkModel does.
inline bool voxParseScene(const std::vector<uint8_t> &raw, VoxScene *out, std::string *err) {
    auto fail = [&](const char *why) {
        if (err) *err = why;
        return false;
    };
    if (raw.size() <= 8 || std::memcmp(raw.data(), "VOX ", 4) != 0) return fail("not a .vox file");

    std::vector<VoxChunkModel> models;
    std::vector<VoxNode> nodes;
    bool haveSize = false;
    int sx = 0, sy = 0, sz = 0;
    out->pal = defaultPalette();
    out->pieces.clear();

    size_t o = 8;
    while (o + 12 <= raw.size()) {
        const uint8_t *id = raw.data() + o;
        const size_t content = size_t(std::max(0, i32le(raw.data(), o + 4)));
        const size_t children = size_t(std::max(0, i32le(raw.data(), o + 8)));
        const size_t body = o + 12;
        if (body + content > raw.size()) break;

        if (std::memcmp(id, "MAIN", 4) == 0) {
            // Descend into MAIN rather than skipping it: its children are the payload.
            o = body + content;
            continue;
        }
        if (std::memcmp(id, "SIZE", 4) == 0 && content >= 12) {
            sx = i32le(raw.data(), body);
            sy = i32le(raw.data(), body + 4);
            sz = i32le(raw.data(), body + 8);
            haveSize = (sx > 0 && sy > 0 && sz > 0);
        } else if (std::memcmp(id, "XYZI", 4) == 0 && content >= 4 && haveSize) {
            const size_t n = size_t(std::max(0, i32le(raw.data(), body)));
            if (content < 4 + n * 4) return fail("XYZI shorter than its own count");
            VoxChunkModel m;
            m.sx = sx;
            m.sy = sy;
            m.sz = sz;
            m.voxels = raw.data() + body + 4;
            m.voxelBytes = n * 4;
            models.push_back(m);
            haveSize = false;  // one XYZI per SIZE
        } else if (std::memcmp(id, "RGBA", 4) == 0 && content >= 1024) {
            for (int i = 0; i < 255; ++i) {
                const size_t q = body + size_t(i) * 4;
                out->pal[size_t(i)] = {raw[q], raw[q + 1], raw[q + 2], raw[q + 3]};
            }
        } else if (std::memcmp(id, "nTRN", 4) == 0 || std::memcmp(id, "nGRP", 4) == 0 ||
                   std::memcmp(id, "nSHP", 4) == 0) {
            VoxNode node;
            if (voxParseNode(raw, id, body, body + content, &node)) nodes.push_back(node);
        }
        o = body + content + children;
    }

    if (models.empty()) return fail("no SIZE/XYZI pair");

    struct Placed {
        int model, x, y, z, shape;
        int named = -1;   // the node index of the nearest named nTRN above it
    };
    std::vector<Placed> placed;
    if (models.size() == 1) {
        placed.push_back({0, 0, 0, 0, 0});
    } else {
        // Depth-first from node 0, MagicaVoxel's root, summing translations on
        // the way down. An explicit stack rather than recursion, and a visited
        // set, so a malformed or cyclic graph terminates instead of blowing the
        // C stack.
        std::vector<bool> seen(nodes.size(), false);
        std::vector<std::array<int, 5>> stack;  // node id, then the translation so far, then the nearest named nTRN
        stack.push_back({0, 0, 0, 0, -1});
        while (!stack.empty()) {
            const std::array<int, 5> cur = stack.back();
            stack.pop_back();
            size_t idx = nodes.size();
            for (size_t i = 0; i < nodes.size(); ++i)
                if (nodes[i].id == cur[0]) {
                    idx = i;
                    break;
                }
            if (idx == nodes.size() || seen[idx]) continue;
            seen[idx] = true;
            const VoxNode &n = nodes[idx];
            const int tx = cur[1] + n.tx, ty = cur[2] + n.ty, tz = cur[3] + n.tz;
            const int named = (n.kind == VoxNode::Trn && !n.name.empty()) ? int(idx) : cur[4];
            if (n.kind == VoxNode::Shp) {
                // (voxShapeByFrame: the one model keyed at or last before the wanted frame, else the first)
                int pick = -1;
                if (voxShapeByFrame()) {
                    int bestF = -1;
                    for (size_t q = 0; q < n.kids.size() && q < n.kidFrame.size(); ++q)
                        if (n.kidFrame[q] >= 0 && n.kidFrame[q] <= voxWantFrame() && n.kidFrame[q] >= bestF)
                            bestF = n.kidFrame[q], pick = int(q);
                    if (pick < 0 && !n.kidFrame.empty() && n.kidFrame[0] >= 0) pick = 0;
                }
                for (size_t q = 0; q < n.kids.size(); ++q) {
                    const int m = n.kids[q];
                    if (pick >= 0 && int(q) != pick) continue;
                    if (m >= 0 && m < int(models.size()))
                        placed.push_back({m, tx, ty, tz, n.id, named});
                }
            } else {
                for (int k : n.kids) stack.push_back({k, tx, ty, tz, named});
            }
        }
        // Several models but no graph we could follow: fall back to the first
        // one alone, which is what this function returned before it could
        // compose. A short tree beats no tree.
        if (placed.empty()) placed.push_back({0, 0, 0, 0, 0});
    }

    // nTRN gives a piece's CENTRE, so its minimum corner is that translation
    // less half its size, truncated -- the same integer halving MagicaVoxel
    // does on the way in.
    for (const Placed &p : placed) {
        const VoxChunkModel &m = models[size_t(p.model)];
        VoxScene::Piece pc;
        pc.sx = m.sx;
        pc.sy = m.sy;
        pc.sz = m.sz;
        pc.ox = p.x - m.sx / 2;
        pc.oy = p.y - m.sy / 2;
        pc.oz = p.z - m.sz / 2;
        pc.voxels = m.voxels;
        pc.voxelBytes = m.voxelBytes;
        pc.shape = p.shape;
        if (p.named >= 0 && p.named < int(nodes.size())) pc.name = nodes[size_t(p.named)].name;
        out->pieces.push_back(pc);
    }
    return true;
}

// One file, every piece composed into a single grid. What a tree or a rock
// wants; see VoxScene for the case that wants the pieces kept apart.
//
// -- ONE PIECE PER SHAPE, BECAUSE THE REST ARE FRAMES ----------------------
//
// A shape node carrying SEVERAL models is not an object in several parts, it is
// one object with an ANIMATION: MagicaVoxel writes a keyframed model that way,
// every frame on the same node and centred on the same translation. Composing
// those lays the whole cycle on top of itself.
//
// REPORTED AS "the koi fish didn't load right, it's loading all frames at once"
// (user 2026-09-13), and that is exactly what it was. assets/life/koi.vox holds
// TWELVE frames of a swim cycle under one shape; composed, its 26 voxels became
// 130 in the same 5 x 10 x 4 box -- a koi five times too solid, which is not a
// koi. The strips that work (salmon, bass, catfish) are numbered FILES in a
// folder, so they never came through here.
//
// A TREE IS UNAFFECTED, and that is the whole reason the test is per SHAPE
// rather than per file. The pieces a tall model is split across sit on
// DIFFERENT shape nodes at different translations -- see the note over
// VoxScene -- so each contributes its first (and only) model and the
// composition is what it always was.
//
// THE SCENE ITSELF STILL CARRIES EVERY FRAME. Only this function, the
// compose-into-one path, drops them; voxParseScene is the raw truth and the
// bow's seven draw frames are cut out of it (see parseBowStrip). A reader that
// wants the cycle asks for it -- voxLoadAll, or the scene -- and gets it.
inline bool voxParse(const std::vector<uint8_t> &raw, VoxModel *out, std::string *err) {
    VoxScene sc;
    if (!voxParseScene(raw, &sc, err)) return false;

    // The first piece of each shape node, in the order the walk found them.
    std::vector<VoxScene::Piece> use;
    use.reserve(sc.pieces.size());
    {
        std::vector<int> seen;
        for (const VoxScene::Piece &p : sc.pieces) {
            bool had = false;
            for (int sh : seen)
                if (sh == p.shape) { had = true; break; }
            if (had) continue;
            seen.push_back(p.shape);
            use.push_back(p);
        }
    }
    if (use.empty()) {
        if (err) *err = "no models in file";
        return false;
    }

    long long minX = 0, minY = 0, minZ = 0, maxX = 0, maxY = 0, maxZ = 0;
    for (size_t i = 0; i < use.size(); ++i) {
        const VoxScene::Piece &p = use[i];
        if (i == 0) {
            minX = p.ox; minY = p.oy; minZ = p.oz;
            maxX = p.ox + p.sx; maxY = p.oy + p.sy; maxZ = p.oz + p.sz;
            continue;
        }
        minX = std::min(minX, p.ox);
        minY = std::min(minY, p.oy);
        minZ = std::min(minZ, p.oz);
        maxX = std::max(maxX, p.ox + p.sx);
        maxY = std::max(maxY, p.oy + p.sy);
        maxZ = std::max(maxZ, p.oz + p.sz);
    }

    const long long w = maxX - minX, h = maxY - minY, d = maxZ - minZ;
    if (w <= 0 || h <= 0 || d <= 0 ||
        double(w) * double(h) * double(d) > double(kVoxMaxCells)) {
        if (err) *err = "implausible model dimensions";
        return false;
    }

    out->sx = int(w);
    out->sy = int(h);
    out->sz = int(d);
    out->pal = sc.pal;
    out->m.assign(size_t(w) * size_t(h) * size_t(d), 0);
    for (const VoxScene::Piece &p : use) {
        const long long ox = p.ox - minX, oy = p.oy - minY, oz = p.oz - minZ;
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
            const uint8_t c = p.voxels[q + 3];
            // Out-of-range voxels are dropped rather than fatal: a hand-edited
            // file occasionally carries one past its own SIZE, and losing it
            // beats refusing the tree.
            if (x >= p.sx || y >= p.sy || z >= p.sz) continue;
            const long long wx = ox + x, wy = oy + y, wz = oz + z;
            if (wx < 0 || wy < 0 || wz < 0 || wx >= w || wy >= h || wz >= d) continue;
            out->m[size_t(wx) + size_t(wy) * size_t(w) + size_t(wz) * size_t(w) * size_t(h)] = c;
        }
    }
    return true;
}

inline bool voxParseAll(const std::vector<uint8_t> &raw, std::vector<VoxModel> *out,
                        std::string *err) {
    if (raw.size() <= 8 || std::memcmp(raw.data(), "VOX ", 4) != 0) {
        if (err) *err = "not a .vox file";
        return false;
    }

    auto pal = defaultPalette();
    // Where this call's models start -- see the assignment at the end. *out is
    // an ACCUMULATOR across a whole model set, not a fresh vector per file.
    const size_t firstModel = out->size();
    int sx = 0, sy = 0, sz = 0;
    bool haveSize = false;

    size_t o = 8;
    while (o + 12 <= raw.size()) {
        const uint8_t *id = raw.data() + o;
        const size_t content = size_t(std::max(0, i32le(raw.data(), o + 4)));
        const size_t children = size_t(std::max(0, i32le(raw.data(), o + 8)));
        const size_t body = o + 12;
        if (body + content > raw.size()) break;

        if (std::memcmp(id, "MAIN", 4) == 0) {
            o = body + content;  // descend: the children are the payload
            continue;
        }
        if (std::memcmp(id, "SIZE", 4) == 0 && content >= 12) {
            sx = i32le(raw.data(), body);
            sy = i32le(raw.data(), body + 4);
            sz = i32le(raw.data(), body + 8);
            haveSize = (sx > 0 && sy > 0 && sz > 0 &&
                        double(sx) * sy * sz <= double(kVoxMaxCells));
        } else if (std::memcmp(id, "XYZI", 4) == 0 && content >= 4 && haveSize) {
            const size_t n = size_t(std::max(0, i32le(raw.data(), body)));
            if (content >= 4 + n * 4) {
                VoxModel m;
                m.sx = sx;
                m.sy = sy;
                m.sz = sz;
                m.m.assign(size_t(sx) * sy * sz, 0);
                const uint8_t *v = raw.data() + body + 4;
                for (size_t q = 0; q + 4 <= n * 4; q += 4) {
                    const int x = v[q], y = v[q + 1], z = v[q + 2];
                    if (x < sx && y < sy && z < sz)
                        m.m[size_t(x) + size_t(y) * sx + size_t(z) * sx * sy] = v[q + 3];
                }
                out->push_back(std::move(m));
            }
            haveSize = false;  // one XYZI per SIZE
        } else if (std::memcmp(id, "RGBA", 4) == 0 && content >= 1024) {
            for (int i = 0; i < 255; ++i) {
                const size_t p = body + size_t(i) * 4;
                pal[i] = {raw[p], raw[p + 1], raw[p + 2], raw[p + 3]};
            }
        }
        o = body + content + children;
    }

    if (out->empty()) {
        if (err) *err = "no models in file";
        return false;
    }
    // -- ONLY THE MODELS THIS CALL ADDED --------------------------------
    //
    // (user 2026-09-20: "the black is on the cactus shrub itself".)
    //
    // THIS WAS `for (VoxModel &m : *out)` AND *out ACCUMULATES. loadModelSet
    // hands the same vector to every file in a set, so each file's palette was
    // stamped over every model loaded BEFORE it -- and the last file won.
    //
    // desert_shrub/6.vox has entries 8..16 zeroed (it uses only the olives),
    // while 1..5.vox carry the pinks and the cream there. Loading 6 last gave
    // all six shrubs a palette with BLACK where their blossom should be, which
    // is exactly the reported symptom. Measured:
    //
    //     1.vox pal[8] = (243,130,153)   ... 5.vox the same
    //     6.vox pal[8] = (  0,  0,  0)   <- stamped over all of them
    //
    // A file's palette belongs to ITS models and to nothing else.
    for (size_t i = firstModel; i < out->size(); ++i) (*out)[i].pal = pal;
    return true;
}

// A .vox file's bytes: out of the shipped archive if it holds this path (see
// core/assetpak.h), off the disk otherwise. Every loader below reads through
// here, so the installed game never needs the loose files.
inline bool voxReadFile(const std::string &path, std::vector<uint8_t> *raw, std::string *err) {
    if (assetPakRead(path, raw)) return true;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    raw->assign(size_t(n > 0 ? n : 0), 0);
    const size_t got = raw->empty() ? 0 : std::fread(raw->data(), 1, raw->size(), f);
    std::fclose(f);
    raw->resize(got);
    return true;
}

// Is there a .vox at `path` -- in the archive or on the disk?
inline bool voxFileExists(const std::string &path) {
    if (assetPakHas(path)) return true;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        std::fclose(f);
        return true;
    }
    return false;
}

inline bool voxLoadAll(const std::string &path, std::vector<VoxModel> *out, std::string *err) {
    std::vector<uint8_t> raw;
    if (!voxReadFile(path, &raw, err)) return false;
    if (!voxParseAll(raw, out, err)) return false;
    // -- V2_VOX_PROBE: WHAT THIS FILE'S PALETTE ACTUALLY CONTAINS -----------
    //
    // A substring of a path, or '*' for every file. Prints entry 8 -- the
    // first past the desert shrub's eight olives.
    //
    // HERE AND NOT IN voxParseAll, which takes raw BYTES and cannot say what
    // file they came from. The first version lived there, printed for every
    // asset in the game, and I read a pine's palette as a shrub's and believed
    // it. A diagnostic that cannot name its subject is not a diagnostic.
    if (const char *pp = std::getenv("V2_VOX_PROBE"))
        if ((*pp == 42 || path.find(pp) != std::string::npos) && !out->empty())
            std::printf("  [vox] %s -> %zu model(s), pal[8]=(%3u,%3u,%3u)\n", path.c_str(),
                        out->size(), unsigned(out->front().pal[8][0]),
                        unsigned(out->front().pal[8][1]), unsigned(out->front().pal[8][2]));
    return true;
}

// The pieces of a file, uncomposed. `raw` is kept by the caller because the
// scene points into it -- see VoxScene.
inline bool voxLoadScene(const std::string &path, std::vector<uint8_t> *raw, VoxScene *out,
                         std::string *err) {
    if (!voxReadFile(path, raw, err)) return false;
    return voxParseScene(*raw, out, err);
}

inline bool voxLoad(const std::string &path, VoxModel *out, std::string *err) {
    std::vector<uint8_t> raw;
    if (!voxReadFile(path, &raw, err)) return false;
    return voxParse(raw, out, err);
}

// "path#name": the ONE piece of the file under the object named `name` (MagicaVoxel's object name -- the steak's
// base.vox holds "raw" and "cooked" side by side, user 2026-10-15), alone, in its own box; a plain path -- or a file
// with no such piece -- the whole file composed, as voxLoad
inline bool voxLoadRef(const std::string &ref, VoxModel *out, std::string *err) {
    const size_t h = ref.rfind('#');
    if (h == std::string::npos) return voxLoad(ref, out, err);
    const std::string path = ref.substr(0, h), name = ref.substr(h + 1);
    std::vector<uint8_t> raw;
    VoxScene sc;
    if (voxLoadScene(path, &raw, &sc, err))
        for (const VoxScene::Piece &pc : sc.pieces) {
            if (pc.name != name || pc.sx <= 0 || pc.sy <= 0 || pc.sz <= 0 || !pc.voxelBytes) continue;
            out->sx = pc.sx, out->sy = pc.sy, out->sz = pc.sz;
            out->pal = sc.pal;
            out->m.assign(size_t(pc.sx) * size_t(pc.sy) * size_t(pc.sz), 0);
            for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
                const int x = pc.voxels[q], y = pc.voxels[q + 1], z = pc.voxels[q + 2];
                if (x < pc.sx && y < pc.sy && z < pc.sz) out->m[size_t(x + y * pc.sx + z * pc.sx * pc.sy)] = pc.voxels[q + 3];
            }
            return true;
        }
    return voxLoad(path, out, err);
}

// ONE SHAPE'S MODELS, in the shape's own order -- MagicaVoxel's animation frames (_f 0, 1, ...) -- each alone in its own
// box. Not voxLoadAll: that is every XYZI in the file, and a file keeps models no shape uses (2026-10-25: the re-saved
// fishing_rod.vox held a 9th, orphaned model 0 in front of the shape's 8 -- the crank read 9 frames, frame 0 twice).
// The shape is the file's first piece's.
inline bool voxLoadShapeFrames(const std::string &path, std::vector<VoxModel> *out, std::string *err) {
    out->clear();
    std::vector<uint8_t> raw;
    VoxScene sc;
    if (!voxLoadScene(path, &raw, &sc, err)) return false;
    if (sc.pieces.empty()) {
        if (err) *err = path + ": no shape";
        return false;
    }
    const int shape = sc.pieces.front().shape;
    for (const VoxScene::Piece &pc : sc.pieces) {
        if (pc.shape != shape || pc.sx <= 0 || pc.sy <= 0 || pc.sz <= 0 || !pc.voxelBytes) continue;
        VoxModel m;
        m.sx = pc.sx, m.sy = pc.sy, m.sz = pc.sz;
        m.pal = sc.pal;
        m.m.assign(size_t(pc.sx) * size_t(pc.sy) * size_t(pc.sz), 0);
        for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
            const int x = pc.voxels[q], y = pc.voxels[q + 1], z = pc.voxels[q + 2];
            if (x < pc.sx && y < pc.sy && z < pc.sz) m.m[size_t(x + y * pc.sx + z * pc.sx * pc.sy)] = pc.voxels[q + 3];
        }
        out->push_back(std::move(m));
    }
    return !out->empty();
}

// A NUMBERED STRIP -- <dir>/00.vox .. <dir>/<frames-1>.vox -- every frame or
// none. Critters and LakeLife each carried their own copy of this loop until
// 2026-10-04. A missing or bad frame is reported as "v2: <what> <path>: <why>
// -- skipped" and the whole strip is refused (false, `out` empty): half a walk
// cycle is worse than none. (Bunnies loads its strips on workers and can grow
// a frame instead of reading it, so it keeps its own loop.)
inline bool voxLoadStrip(const std::string &dir, int frames, const char *what,
                         std::vector<VoxModel> *out) {
    out->clear();
    // NOT `mo(size_t(frames))` in the callers this replaced -- the most vexing
    // parse turns that into a function declaration. resize() says what it means.
    out->resize(size_t(frames > 0 ? frames : 0));
    for (int f = 0; f < frames; ++f) {
        char path[600];
        std::snprintf(path, sizeof(path), "%s/%02d.vox", dir.c_str(), f);
        std::string err;
        if (!voxLoad(path, &(*out)[size_t(f)], &err)) {
            std::fprintf(stderr, "v2: %s %s: %s -- skipped\n", what, path, err.c_str());
            out->clear();
            return false;
        }
    }
    return true;
}

// One model's sub-box, converted to world layout and trimmed to its own bounds.
// This is rotation 0 of vox.rs's four quarter-turns: the model's z becomes the
// world's y, and its y becomes the world's z.
inline VoxAsset toWorld(const VoxModel &mo, int x0, int x1) {
    int minX = x1, maxX = x0 - 1, minY = mo.sy, maxY = -1, minZ = mo.sz, maxZ = -1;
    for (int z = 0; z < mo.sz; ++z)
        for (int y = 0; y < mo.sy; ++y)
            for (int x = x0; x < x1; ++x)
                if (mo.at(x, y, z)) {
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                    minZ = std::min(minZ, z);
                    maxZ = std::max(maxZ, z);
                }

    VoxAsset out;
    if (maxX < minX) return out;  // empty slab

    out.sx = maxX - minX + 1;
    out.sz = maxY - minY + 1;  // model y is world z
    out.sy = maxZ - minZ + 1;  // model z is world y (the height)
    out.a.assign(size_t(out.sx) * out.sy * out.sz, 0);

    for (int z = minZ; z <= maxZ; ++z)
        for (int y = minY; y <= maxY; ++y)
            for (int x = minX; x <= maxX; ++x) {
                const uint8_t v = mo.at(x, y, z);
                if (!v) continue;
                const int wx = x - minX, wz = y - minY, wy = z - minZ;
                out.a[size_t(wx) + size_t(wz) * out.sx + size_t(wy) * out.sx * out.sz] = v;
            }
    return out;
}

// ---------------------------------------------------------------------------
// The same conversion, WITHOUT the trim.
//
// toWorld() shrinks a model to its own occupied bounds, which is right for
// anything the scatter places -- a rock's collider and its footprint are
// measured off the asset, and padding an artist happened to leave would become
// invisible clearance around it.
//
// It is exactly wrong for a STRIP. The bow's seven draw frames are composed
// into one shared grid precisely so that swapping between them cannot shift the
// bow (see render/bow.h), and every held pose is measured from that grid's
// centre. Trim them and each frame gets its own box and its own centre: the
// bow lurches as it draws, and the arrow leaving on release moves it again.
// Measured, the seven came out 2x9x9, 2x9x10, 3x9x11 and so on -- seven
// different bows.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// NOTHING IS HOLLOW.
//
// "Fill in the centers of trees with their corresponding bark voxels. the trees
// should not be hollow. you can fill in foilage with more green of the matching
// green."
//
// WHAT "HOLLOW" MEANS HERE IS PRECISE, AND IT HAD TO BE MEASURED BEFORE IT
// COULD BE FIXED. A pine's canopy is full of gaps and they are NOT cavities:
// they are the spaces between separate branches, open to the sky, and filling
// them would fuse a tree into a green cone. What is genuinely hollow is the air
// a model ENCLOSES -- the hole down the middle of a trunk, which on pine_1 is
// 158 voxels, half a per cent of the model.
//
// So the test is reachability, not "is it inside the bounding box": flood the
// empty space inward from the six faces of the model's own box, and anything
// empty the flood cannot reach is by definition sealed inside the wood.
//
// AND IT IS FILLED WITH WHAT SURROUNDS IT, not with a material chosen here.
// Each round, every cavity voxel touching something solid takes the commonest
// palette entry among those neighbours and becomes solid itself; repeat until
// none are left. A hole inside a trunk is walled in bark, so it fills with
// bark; one inside the crown is walled in needles, so it fills with that
// green. "Corresponding" falls out of the geometry rather than being a rule
// somebody has to keep in step with the art.
//
// IT IS INVISIBLE UNTIL SOMETHING CUTS THE MODEL, which is the point: a mesher
// throws away faces between two solid voxels either way, so this costs no
// triangles standing up. It shows the moment an axe takes a trunk in half.
// ---------------------------------------------------------------------------
inline int fillCavities(VoxAsset *a) {
    const int W = a->sx, H = a->sy, D = a->sz;
    if (W <= 2 || H <= 2 || D <= 2) return 0;
    const size_t n = size_t(W) * size_t(H) * size_t(D);
    auto id = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(W) + size_t(y) * size_t(W) * size_t(D);
    };
    const std::vector<uint8_t> &vol = a->a;

    // ONLY AIR BOXED IN ON ALL THREE AXES CAN BE A CAVITY (user 2026-09-27,
    // the trees grown twice their size: flooding every exterior air voxel of a
    // 99%-empty 200 M-voxel box cost 0.4 s an oak). Air with no solid between
    // it and the box's edge along some axis has a straight air path out, so it
    // is outside; a boundary voxel always does. What is left -- "enclosed" --
    // is flooded on its own: a piece of it that touches any other air is
    // outside too, and a piece that touches none is sealed in. The same holes
    // the whole-box flood found, in the same order.
    std::vector<int> x0(size_t(H) * D, W), x1(size_t(H) * D, -1);   // per (y, z): first / last solid x
    std::vector<int> y0(size_t(W) * D, H), y1(size_t(W) * D, -1);   // per (x, z)
    std::vector<int> z0(size_t(W) * H, D), z1(size_t(W) * H, -1);   // per (x, y)
    for (int y = 0; y < H; ++y)
        for (int z = 0; z < D; ++z) {
            const uint8_t *row = &vol[id(0, y, z)];
            for (int x = 0; x < W; ++x)
                if (row[x]) {
                    const size_t r = size_t(y) * D + z, c = size_t(z) * W + x, q = size_t(y) * W + x;
                    x0[r] = std::min(x0[r], x), x1[r] = std::max(x1[r], x);
                    y0[c] = std::min(y0[c], y), y1[c] = std::max(y1[c], y);
                    z0[q] = std::min(z0[q], z), z1[q] = std::max(z1[q], z);
                }
        }
    auto enclosed = [&](int x, int y, int z) {
        const size_t r = size_t(y) * D + z, c = size_t(z) * W + x, q = size_t(y) * W + x;
        return x > x0[r] && x < x1[r] && y > y0[c] && y < y1[c] && z > z0[q] && z < z1[q];
    };
    std::vector<uint64_t> seen((n + 63) / 64, 0);
    auto seenAt = [&](size_t k) { return (seen[k >> 6] >> (k & 63)) & 1u; };
    auto mark = [&](size_t k) { seen[k >> 6] |= uint64_t(1) << (k & 63); };
    std::vector<size_t> holeIdx, comp, stack;
    static const int kDx[6] = {1, -1, 0, 0, 0, 0}, kDy[6] = {0, 0, 1, -1, 0, 0}, kDz[6] = {0, 0, 0, 0, 1, -1};
    for (int y = 1; y < H - 1; ++y)
        for (int z = 1; z < D - 1; ++z) {
            const size_t r = size_t(y) * D + z;
            for (int x = x0[r] + 1; x < x1[r]; ++x) {
                const size_t k0 = id(x, y, z);
                if (vol[k0] || seenAt(k0) || !enclosed(x, y, z)) continue;
                bool outside = false;
                comp.clear();
                stack.clear();
                mark(k0);
                stack.push_back(k0);
                while (!stack.empty()) {
                    const size_t k = stack.back();
                    stack.pop_back();
                    comp.push_back(k);
                    const int ky = int(k / (size_t(W) * D)), rem = int(k % (size_t(W) * D));
                    const int kz = rem / W, kx = rem % W;
                    for (int e = 0; e < 6; ++e) {
                        const int nx = kx + kDx[e], ny = ky + kDy[e], nz = kz + kDz[e];
                        if (nx < 0 || ny < 0 || nz < 0 || nx >= W || ny >= H || nz >= D) { outside = true; continue; }
                        const size_t nk = id(nx, ny, nz);
                        if (vol[nk]) continue;
                        if (!enclosed(nx, ny, nz)) { outside = true; continue; }
                        if (!seenAt(nk)) mark(nk), stack.push_back(nk);
                    }
                }
                if (!outside) holeIdx.insert(holeIdx.end(), comp.begin(), comp.end());
            }
        }
    std::sort(holeIdx.begin(), holeIdx.end());   // the whole-box scan's order: y, then z, then x
    std::vector<int> holes;
    holes.reserve(holeIdx.size() * 3);
    for (size_t k : holeIdx) {
        const int ky = int(k / (size_t(W) * D)), rem = int(k % (size_t(W) * D));
        holes.push_back(rem % W), holes.push_back(ky), holes.push_back(rem / W);
    }
    const int filled = int(holes.size() / 3);
    if (!filled) return 0;

    // -- 3. ...and it takes the colour of its own walls ---------------------
    //
    // OUTSIDE IN, which is why this is a loop rather than one pass: the middle
    // of a thick cavity touches nothing solid on the first round, and would
    // otherwise have no wall to take a colour from.
    std::vector<int> left = holes;
    while (!left.empty()) {
        std::vector<int> again;
        bool any = false;
        for (size_t i = 0; i < left.size(); i += 3) {
            const int x = left[i], y = left[i + 1], z = left[i + 2];
            int tally[256] = {0};
            const int dx[6] = {1, -1, 0, 0, 0, 0};
            const int dy[6] = {0, 0, 1, -1, 0, 0};
            const int dz[6] = {0, 0, 0, 0, 1, -1};
            for (int e = 0; e < 6; ++e) {
                const int nx = x + dx[e], ny = y + dy[e], nz = z + dz[e];
                if (nx < 0 || ny < 0 || nz < 0 || nx >= W || ny >= H || nz >= D) continue;
                const uint8_t v = a->a[id(nx, ny, nz)];
                if (v) ++tally[v];
            }
            int best = 0, bestN = 0;
            for (int e = 1; e < 256; ++e)
                if (tally[e] > bestN) { bestN = tally[e]; best = e; }
            if (!best) {
                again.push_back(x); again.push_back(y); again.push_back(z);
                continue;
            }
            a->a[id(x, y, z)] = uint8_t(best);
            any = true;
        }
        // A cavity with no solid neighbour at all cannot happen -- it was
        // unreachable from outside, so something walls it in -- but a guard
        // beats an infinite loop if the invariant ever stops holding.
        if (!any) break;
        left.swap(again);
    }
    return filled;
}

// -- WRITING ONE (user 2026-10-26: "also update the folder with all the tree .vox files in it" -- TreeStream's
//    V2_EXPORT_TREES) ---------------------------------------------------------------------------------------------
// A model of any size as MagicaVoxel blocks of at most 256 a side (its own limit -- a 60 m pine is 600 tall), each
// placed by an nTRN at its CENTRE: voxLoadScene's rule, a piece's corner its translation less half its size, truncated.
// One palette. MagicaVoxel opens it as one object; voxLoad reads it back voxel for voxel.
inline bool voxSave(const std::string &path, const VoxModel &m) {
    if (m.sx <= 0 || m.sy <= 0 || m.sz <= 0) return false;
    auto u32 = [](std::vector<uint8_t> &b, uint32_t v) {
        for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k)));
    };
    auto str = [&](std::vector<uint8_t> &b, const std::string &s) {
        u32(b, uint32_t(s.size()));
        b.insert(b.end(), s.begin(), s.end());
    };
    auto chunk = [&](std::vector<uint8_t> &b, const char *id, const std::vector<uint8_t> &content,
                     const std::vector<uint8_t> &kids = {}) {
        b.insert(b.end(), id, id + 4);
        u32(b, uint32_t(content.size()));
        u32(b, uint32_t(kids.size()));
        b.insert(b.end(), content.begin(), content.end());
        b.insert(b.end(), kids.begin(), kids.end());
    };
    constexpr int kB = 256;
    struct Blk { int ox, oy, oz, sx, sy, sz; };
    std::vector<Blk> blocks;
    std::vector<uint8_t> main;
    for (int oz = 0; oz < m.sz; oz += kB)
        for (int oy = 0; oy < m.sy; oy += kB)
            for (int ox = 0; ox < m.sx; ox += kB) {
                const Blk b{ox, oy, oz, std::min(kB, m.sx - ox), std::min(kB, m.sy - oy), std::min(kB, m.sz - oz)};
                std::vector<uint8_t> xyzi;
                uint32_t n = 0;
                for (int z = 0; z < b.sz; ++z)
                    for (int y = 0; y < b.sy; ++y)
                        for (int x = 0; x < b.sx; ++x)
                            if (const uint8_t v = m.at(b.ox + x, b.oy + y, b.oz + z)) {
                                xyzi.push_back(uint8_t(x)), xyzi.push_back(uint8_t(y)), xyzi.push_back(uint8_t(z)), xyzi.push_back(v);
                                ++n;
                            }
                if (!n) continue;   // (an empty block is no model)
                std::vector<uint8_t> size, data;
                u32(size, uint32_t(b.sx)), u32(size, uint32_t(b.sy)), u32(size, uint32_t(b.sz));
                u32(data, n);
                data.insert(data.end(), xyzi.begin(), xyzi.end());
                chunk(main, "SIZE", size);
                chunk(main, "XYZI", data);
                blocks.push_back(b);
            }
    if (blocks.empty()) return false;
    // THE SCENE: nTRN 0 -> nGRP 1 -> (nTRN 2k+2 -> nSHP 2k+3 -> model k)
    {
        std::vector<uint8_t> c;
        u32(c, 0), u32(c, 0), u32(c, 1), u32(c, 0xFFFFFFFFu), u32(c, 0xFFFFFFFFu), u32(c, 1), u32(c, 0);
        chunk(main, "nTRN", c);
        std::vector<uint8_t> g;
        u32(g, 1), u32(g, 0), u32(g, uint32_t(blocks.size()));
        for (size_t k = 0; k < blocks.size(); ++k) u32(g, uint32_t(2 + 2 * k));
        chunk(main, "nGRP", g);
    }
    for (size_t k = 0; k < blocks.size(); ++k) {
        const Blk &b = blocks[k];
        std::vector<uint8_t> t;
        u32(t, uint32_t(2 + 2 * k)), u32(t, 0), u32(t, uint32_t(3 + 2 * k)), u32(t, 0xFFFFFFFFu), u32(t, 0), u32(t, 1);
        u32(t, 1);   // the frame's dictionary: one pair, "_t"
        str(t, "_t");
        str(t, std::to_string(b.ox + b.sx / 2) + " " + std::to_string(b.oy + b.sy / 2) + " " + std::to_string(b.oz + b.sz / 2));
        chunk(main, "nTRN", t);
        std::vector<uint8_t> s;
        u32(s, uint32_t(3 + 2 * k)), u32(s, 0), u32(s, 1), u32(s, uint32_t(k)), u32(s, 0);
        chunk(main, "nSHP", s);
    }
    {
        std::vector<uint8_t> rgba;
        for (int e = 0; e < 255; ++e)
            for (int c = 0; c < 4; ++c) rgba.push_back(m.pal[size_t(e)][size_t(c)]);
        for (int c = 0; c < 4; ++c) rgba.push_back(0);
        chunk(main, "RGBA", rgba);
    }
    std::vector<uint8_t> file;
    file.insert(file.end(), {'V', 'O', 'X', ' '});
    u32(file, 150);
    chunk(file, "MAIN", {}, main);
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(file.data(), 1, file.size(), f) == file.size();
    std::fclose(f);
    return ok;
}

inline VoxAsset toWorldWhole(const VoxModel &mo) {
    VoxAsset out;
    out.sx = mo.sx;
    out.sz = mo.sy;  // model y is world z
    out.sy = mo.sz;  // model z is world y (the height)
    if (out.sx <= 0 || out.sy <= 0 || out.sz <= 0) return VoxAsset{};
    out.a.assign(size_t(out.sx) * size_t(out.sy) * size_t(out.sz), 0);
    for (int z = 0; z < mo.sz; ++z)
        for (int y = 0; y < mo.sy; ++y)
            for (int x = 0; x < mo.sx; ++x) {
                const uint8_t v = mo.at(x, y, z);
                if (!v) continue;
                out.a[size_t(x) + size_t(y) * size_t(out.sx) +
                      size_t(z) * size_t(out.sx) * size_t(out.sz)] = v;
            }
    return out;
}

// Several models authored side by side in one file, split on the empty columns
// between them. birch.vox holds four birch variants this way, so "load the
// birch" means picking one of these rather than stamping the whole row.
inline std::vector<VoxAsset> splitAlongX(const VoxModel &mo) {
    std::vector<bool> occupied(size_t(mo.sx), false);
    for (int x = 0; x < mo.sx; ++x)
        for (int z = 0; z < mo.sz && !occupied[size_t(x)]; ++z)
            for (int y = 0; y < mo.sy; ++y)
                if (mo.at(x, y, z)) {
                    occupied[size_t(x)] = true;
                    break;
                }

    std::vector<VoxAsset> out;
    int x = 0;
    while (x < mo.sx) {
        if (!occupied[size_t(x)]) {
            ++x;
            continue;
        }
        int end = x;
        while (end < mo.sx && occupied[size_t(end)]) ++end;
        VoxAsset a = toWorld(mo, x, end);
        if (a.sx > 0) out.push_back(std::move(a));
        x = end;
    }
    return out;
}

// A QUARTER TURN ABOUT THE MODEL'S LENGTH (x): its depth becomes its height and its height its depth (.vox axes:
// x along, y depth, z up) -- the bread laid on its belly for the E menu and for a dropped loaf (user 2026-10-17)
inline VoxModel voxQuarterAboutX(const VoxModel &src) {
    VoxModel vm;
    vm.pal = src.pal;
    vm.sx = src.sx, vm.sy = src.sz, vm.sz = src.sy;
    vm.m.assign(size_t(vm.sx) * size_t(vm.sy) * size_t(vm.sz), 0);
    for (int z = 0; z < src.sz; ++z)
        for (int y = 0; y < src.sy; ++y)
            for (int x = 0; x < src.sx; ++x)
                vm.m[size_t(x) + size_t(src.sz - 1 - z) * size_t(vm.sx) + size_t(y) * size_t(vm.sx) * size_t(vm.sy)] = src.at(x, y, z);
    return vm;
}

}  // namespace v2
