// ---------------------------------------------------------------------------
// world_sway.cpp -- THE PLANTS IN THE WIND, ON THE GRID (2026-10-05).
//
// (user: "incorporate nvidia flow. The wind should effect the voxels ... foilage
// sway, leaves, grass, plants, etc. It needs to look organic and natural. not
// blocky movements." -- and, asked, KEEP IT ON THE GRID: wind-sway-on-grid-rule.)
//
// WHY NOT THE LAST ONE. The 2026-09-30 sway cut every tree into two or three
// HEIGHT BANDS that stepped together, and the crowns sheared into slabs: "it was
// blocky animations", reverted. The answer is not to leave the grid but to go
// FINER and to go INDEPENDENT: every plant here is a fixed base and up to ~28
// small pieces (a few voxels each), and every piece has its OWN spring, its own
// flutter frequency and phase, and steps whole voxels when its spring crosses
// the half -- with hysteresis, so it does not chatter on the line. Neighbours
// read nearly the same wind (Flow's field is 1 m) and so lean together, but they
// cross their thresholds at different moments: a ripple, not a slab.
//
// HOW IT IS DRAWN. A plant near the eye is masked off in its chunk at a rebuild
// (selectSway) and drawn from the SWAY BAND instead -- its base and its pieces,
// each a flyer model (flyers_) built from the template's own volume, in the
// template's own frame and colour table, so at rest they ARE the plant. Every
// frame tickSway steps the springs off windField() and writes each slot through
// place(), whose prevOffset gives the denoiser an honest motion vector for a
// whole-voxel step (a pure translation). The kits are built lazily -- one model
// a frame, only for plants actually near the eye -- and kept.
//
// WHAT SWAYS (swayEligible): flowers (kind 2), the shrubs (8) and the floor plants
// (9) -- not the logs and stumps, not the basalt, not the coral or the sea-bed
// things; the seaweed does. Grass and wheat are the GROUND's mesh and trees are
// next; neither is here yet.
//
// V2_SWAY=0 turns it off; V2_SWAY_LOG=1 counts it every 2 s.
// ---------------------------------------------------------------------------
#include "world/world.h"
#include "world/world_wind.h"

#include <atomic>
#include <execution>

namespace v2 {

namespace {
constexpr float kSwayPickM = 14.0f;      // plants within this of the eye sway
constexpr float kSwayTreePickM = 22.0f;  // ...trees within this (they are seen from further off)
constexpr float kSwayRepickM = 3.0f;     // ...re-picked when the eye has moved this far
constexpr double kSwayRepickS = 0.75;    // ...but not more often than this
constexpr int kSwayMaxPieces = 28;       // a plant
constexpr int kSwayTreePieces = 256;     // a tree's crown: ~40 cm clusters, not slabs
constexpr float kSwayBaseFrac = 0.25f;   // the bottom quarter of a plant is its fixed base
constexpr size_t kSwayUploadsPerFrame = 24;
constexpr int kSwayJobs = 4;             // kits cut at once
// EVERY TREE SWAYS (2026-10-05, user: "EVERY TREE in the game should sway"),
// in three tiers of the same cut: the near ones in ~40 cm clusters, the
// middle distance in at most kSwayMidPieces, and everything past it -- the
// far ring included -- the trunk still and the crown as one block: past
// ~100 m a 10 cm step is about a pixel, so the whole crown is what moves.
constexpr float kSwayMidM = 60.0f;
// ...AND NONE PAST THIS (2026-10-05, user: "distance trees do not need to be
// swaying since they arnt noticeable anyways" -- and "when I said all trees I
// meant more all types of trees"). A far crown's sway is at most ~0.17 m: two
// output pixels at 150 m, one at 300. Past it a tree stands as its chunk draws
// it; 8k of the 10.7k swaying at the Tahoe spot were further than this.
constexpr float kSwayTreeMaxM = 150.0f;
constexpr int kSwayMidPieces = 32;
constexpr int kSwayFarPieces = 1;   // the crown as ONE block on the still trunk: 2 instances a tree
// (measured 2026-10-05 at the Tahoe spot: 10,813 trees in reach, 8,417 of them in the far ring;
// at 6 pieces the band held 2,557 of them)
// a kit's key: kind, model index and the tier it was cut for
uint32_t kitKey(int kind, int index, int tier) { return uint32_t(tier) << 28 | uint32_t(kind & 0xFF) << 16 | uint32_t(index & 0xFFFF); }
int kitKind(uint32_t key) { return int((key >> 16) & 0xFFu); }
int kitIndex(uint32_t key) { return int(key & 0xFFFFu); }
int kitTier(uint32_t key) { return int(key >> 28); }
bool swayEnv() {
    static const bool on = [] {
        const char *e = std::getenv("V2_SWAY");
        return !(e && e[0] == '0');
    }();
    return on;
}
float hashf(uint32_t a, uint32_t b) { return hashUnit(a, b); }

// THE SMOOTH OFFSETS -- each swaying piece's offset as the springs left it, in
// voxels, unrounded -- live in SwayMem::sm beside the springs.
// SMOOTH ONLY (user 2026-10-05: "remove the on the grid wind movement from the
// \\ keybind and keep the smooth movement"). The whole-voxel steps are still
// worked out (their hysteresis state is cheap) but never drawn.
bool gSwaySmoothOn = true;
bool &smoothFlag() { return gSwaySmoothOn; }
}   // namespace

// -- THE SWAY IS SMOOTH (2026-10-05): it was two -- on the grid, and smooth
//    (the same springs drawn unrounded) on the backslash -- until the user kept
//    the smooth one only. See smoothFlag.

namespace {

// THE CUT -- a pure function of the template's volume, so it runs on a worker.
// A PLANT: the bottom quarter is the fixed base, the rest cells as small as keep
// it to kSwayMaxPieces. A TREE: the TRUNK is fixed -- every layer below the
// crown (the first layer, past the bottom sixth, much wider than the trunk) and,
// inside the crown, a core round the trunk's axis -- and the rest of the crown
// cells as small as keep it to kSwayTreePieces. Each piece is meshed from its own
// small box and moved back into the template's frame.
std::vector<World::SwayCut> cutKit(const std::vector<uint8_t> &vol, int sx, int sy, int sz, bool tree, int maxPieces) {
    std::vector<World::SwayCut> out;
    auto at = [&](int x, int y, int z) { return vol[size_t(x) + size_t(z) * sx + size_t(y) * size_t(sx) * sz]; };
    // -- what stays: base[y] marks the layers wholly fixed; core marks the trunk inside the crown
    std::vector<uint8_t> fixedV(vol.size(), 0);
    int crownY = std::max(1, int(std::lround(kSwayBaseFrac * float(sy))));
    if (tree) {
        std::vector<int> cnt(size_t(sy), 0);
        std::vector<double> cx(size_t(sy), 0.0), cz(size_t(sy), 0.0);
        for (int y = 0; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x)
                    if (at(x, y, z)) ++cnt[size_t(y)], cx[size_t(y)] += x + 0.5, cz[size_t(y)] += z + 0.5;
        // THE TRUNK'S SIZE: the thinnest layer in the lower 40% (there is bare
        // trunk near the ground on almost every tree). The first cut took the
        // median of the lowest sixth and asked for a layer six times that: a
        // slim fir or a spire pine, widening gradually, never got there and was
        // left still -- 11 of 23 trees at the Tahoe spot (2026-10-05).
        int trunkN = 1 << 30;
        for (int y = 0; y < std::max(2, sy * 2 / 5); ++y)
            if (cnt[size_t(y)] > 0) trunkN = std::min(trunkN, cnt[size_t(y)]);
        if (trunkN == (1 << 30)) trunkN = 4;
        // THE CROWN starts at the first layer clearly wider than the trunk; a
        // tree with no clear start sways above its lowest sixth anyway (the
        // core below keeps the trunk still) -- a tree never "does not sway"
        crownY = sy;
        for (int y = std::max(1, sy / 10); y < sy; ++y)
            if (cnt[size_t(y)] > 2 * trunkN + 6) { crownY = y; break; }
        if (crownY >= sy - 2) crownY = std::max(1, sy / 6);
        // the core: round the axis the trunk had just under the crown
        int ay = crownY - 1;
        while (ay > 0 && cnt[size_t(ay)] == 0) --ay;
        const float axX = cnt[size_t(ay)] ? float(cx[size_t(ay)] / cnt[size_t(ay)]) : 0.5f * sx;
        const float axZ = cnt[size_t(ay)] ? float(cz[size_t(ay)] / cnt[size_t(ay)]) : 0.5f * sz;
        const float coreR = std::sqrt(float(trunkN) / 3.14159f) + 1.5f;
        for (int y = crownY; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x) {
                    const float dx = float(x) + 0.5f - axX, dz = float(z) + 0.5f - axZ;
                    if (at(x, y, z) && dx * dx + dz * dz <= coreR * coreR)
                        fixedV[size_t(x) + size_t(z) * sx + size_t(y) * size_t(sx) * sz] = 1;
                }
    }
    for (int y = 0; y < crownY; ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) fixedV[size_t(x) + size_t(z) * sx + size_t(y) * size_t(sx) * sz] = 1;
    auto isFixed = [&](int x, int y, int z) { return fixedV[size_t(x) + size_t(z) * sx + size_t(y) * size_t(sx) * sz] != 0; };
    // -- the cell size: as small as keeps the piece count down
    // the cell grows until the pieces fit -- past 16 voxels for a far tier,
    // up to the whole crown in one block if that is what it takes
    const int cellMax = std::max(sx, std::max(sy, sz));
    int cell = tree ? 3 : 2, cells = 0;
    for (;; cell += std::max(1, cell / 4)) {
        std::unordered_set<uint32_t> seen;
        for (int y = crownY; y < sy; ++y)
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x)
                    if (at(x, y, z) && !isFixed(x, y, z))
                        seen.insert(uint32_t(x / cell) | uint32_t(y / cell) << 10 | uint32_t(z / cell) << 20);
        cells = int(seen.size());
        if (cells <= maxPieces || cell >= cellMax) break;
    }
    if (cells == 0) return out;
    std::vector<uint8_t> ident(256);
    for (int i = 0; i < 256; ++i) ident[size_t(i)] = uint8_t(i);
    // one box -> one piece: `wantFixed` picks the fixed voxels (the base) or the moving ones
    auto cutBox = [&](int x0, int y0, int z0, int x1, int y1, int z1, bool wantFixed, float weight) {
        VoxAsset a;
        a.sx = x1 - x0, a.sy = y1 - y0, a.sz = z1 - z0;
        a.a.assign(size_t(a.sx) * a.sy * a.sz, 0);
        int n = 0;
        double mx = 0, my = 0, mz = 0;
        for (int y = y0; y < y1; ++y)
            for (int z = z0; z < z1; ++z)
                for (int x = x0; x < x1; ++x) {
                    const uint8_t v = at(x, y, z);
                    if (!v || isFixed(x, y, z) != wantFixed) continue;
                    a.a[size_t(x - x0) + size_t(z - z0) * a.sx + size_t(y - y0) * size_t(a.sx) * a.sz] = v;
                    ++n, mx += x + 0.5, my += y + 0.5, mz += z + 0.5;
                }
        if (n == 0) return;
        World::SwayCut c;
        c.mesh = meshAsset(a, ident, VOXEL_M);
        if (c.mesh.triCount() == 0) return;
        const Vec3 off(float(x0) * VOXEL_M, float(y0) * VOXEL_M, float(z0) * VOXEL_M);
        for (Vec3 &q : c.mesh.position) q = q + off;
        c.weight = weight;
        c.ax = float(mx / n) * VOXEL_M, c.ay = float(my / n) * VOXEL_M, c.az = float(mz / n) * VOXEL_M;
        out.push_back(std::move(c));
    };
    cutBox(0, 0, 0, sx, sy, sz, true, 0.0f);   // the base: every fixed voxel, one piece
    if (out.empty()) return out;
    for (int cy = crownY / cell; cy * cell < sy; ++cy)
        for (int cz = 0; cz * cell < sz; ++cz)
            for (int cx = 0; cx * cell < sx; ++cx) {
                const int y0 = std::max(crownY, cy * cell), y1 = std::min(sy, (cy + 1) * cell);
                if (y0 >= y1) continue;
                const float mid = 0.5f * float(y0 + y1);
                const float w = std::pow(clampf((mid - float(crownY)) / std::max(1.0f, float(sy - crownY)), 0.0f, 1.0f), 1.2f);
                cutBox(cx * cell, y0, cz * cell, std::min(sx, (cx + 1) * cell), y1, std::min(sz, (cz + 1) * cell), false,
                       (tree ? 0.35f : 0.25f) + (tree ? 0.65f : 0.75f) * w);
            }
    if (out.size() < 2) out.clear();   // only a base: does not sway
    return out;
}
}   // namespace

bool World::swayEligible(int kind, int index) const {
    if (kind == 0 || kind == 2 || kind == 8) return true;   // trees (2026-10-05), flowers, shrubs
    if (kind != 9) return false;
    if (chaparralSolid(index)) return false;
    if (index >= 0 && size_t(index) < mesher_.chaparralSpecies.size()) {
        const int sp = mesher_.chaparralSpecies[size_t(index)];
        // the island's rocks and its sea bed (coral, urchins, rubble) do not sway; its seaweed does
        if (sp == islandfloorgen::kIfBasalt || sp == islandfloorgen::kIfCoral || sp == islandfloorgen::kIfSeabed ||
            sp == islandfloorgen::kIfCoconutDrift || sp == islandfloorgen::kIfWrack)
            return false;
    }
    return true;
}

// KITS NOBODY HAS USED FOR A MINUTE GIVE THEIR GPU MEMORY BACK (2026-10-05,
// "why the frames get cut in half randomly and stay there"). A kit is up to
// 256 flyer models, and nothing ever freed one: sway alone measured +0.45 GB
// in one forest, every new kind of tree met on a walk or a respawn added more,
// and the game sat within a few hundred MB of its VRAM budget -- over it,
// Windows pages memory out and the frame rate falls and stays fallen. A kit no
// pick has used for kSwayKitIdleS goes (releaseFlyerModel frees it a few frames
// on, once nothing draws it) and is cut again if that tree comes back.
void World::evictSwayKits(bool now) {
    static const double kSwayKitIdleS = [] {   // V2_SWAY_KIT_IDLE=<s>: shorter, for a test
        const char *e = std::getenv("V2_SWAY_KIT_IDLE");
        // 15 s, not 60 (2026-10-05, "are we running into walls with vram?" --
        // 0.5-1.2 GB of headroom walking the pines): a kit is cut again in a
        // fraction of a second on a worker, and a tree you walked away from
        // 15 s ago is rarely the one you walk back to
        // ...8 s since 2026-10-07 (user: "sway release"): less held in a forest before
        // the pressure shed (which frees every unworn kit at once) ever has to run
        return e ? std::atof(e) : 8.0;
    }();
    static double checkedAt = 0.0;
    if (!now && swayClock_ - checkedAt < 5.0) return;
    checkedAt = swayClock_;
    const double idleS = now ? 0.0 : kSwayKitIdleS;   // shedVram: whatever no plant wears
    std::unordered_set<uint32_t> wearing;
    for (const SwayPlant &p : swayPlants_) wearing.insert(p.kit);
    int kits = 0, pieces = 0, heldKits = 0, heldPieces = 0;
    for (auto &kv : swayKits_) {
        SwayKit &kit = kv.second;
        if (!kit.tried || kit.cutting || kit.pieces.empty()) continue;
        if (wearing.count(kv.first) || swayClock_ - kit.usedAt < idleS) {
            ++heldKits, heldPieces += int(kit.pieces.size());
            continue;
        }
        for (const SwayPiece &pc : kit.pieces) releaseFlyerModel(pc.flyer);
        ++kits, pieces += int(kit.pieces.size());
        kit = SwayKit{};   // untried: cut again when wanted
    }
    if (kits)
        std::printf("sway kits: released %d idle kits (%d pieces); %d kits (%d pieces) held\n", kits, pieces, heldKits,
                    heldPieces);
    std::fflush(stdout);
}

// See the note on World::shedVram.
size_t World::shedVram(bool hard) {
    // NO FORCED DRAIN (2026-10-06, user: "target our 1% lows ... prevent stalls
    // from happening on the VRAM"). drainCompactions(true) waits for the GPU --
    // and this runs whenever the game is within 0.3 GB of its budget, which on
    // the user's 4K screen is most of the time: the shed meant to prevent a
    // memory stall was one, every 5-30 s. A bounded drain of what the device
    // has already finished frees the same uncompacted copies over a few frames.
    drainCompactions(false, 32);
    evictSwayKits(/*now=*/true);
    // the pools' floors only when it is tight: they are the walk's working set,
    // and made again a buffer at a time (the 7-22 ms "acquire" frames)
    size_t freed = trimIdleBuildPools(/*all=*/hard);
    if (asHeap_) freed += size_t(asHeap_->releaseEmpty(0));   // whole empty slabs -- see releaseEmpty
    return freed;
}

// THE KIT, part one: the template's volume copied and cut on a worker.
void World::startSwayKit(uint32_t key) {
    SwayKit &kit = swayKits_[key];
    if (kit.tried || kit.cutting) return;
    const int kind = kitKind(key), index = kitIndex(key), tier = kitTier(key);
    const ModelTemplate &t = templateFor(kind, index);
    if (t.sx <= 0 || t.sy < 4 || t.sz <= 0 || t.volume.size() < size_t(t.sx) * size_t(t.sy) * size_t(t.sz)) {
        kit.tried = true;
        return;
    }
    kit.cutting = true;
    const bool tree = kind == 0;
    kit.maxStep = tree ? std::clamp(t.sy / 50, 1, 3) : (t.sy >= 15 ? 2 : 1);
    // a tall tree is slow: ~1 Hz for a plant, down to ~0.45 Hz for a 25 m tree
    kit.stiff = tree ? clampf(40.0f / float(t.sy), 0.2f, 1.0f) : 1.0f;
    kit.job = std::make_shared<std::future<std::vector<SwayCut>>>(
        std::async(std::launch::async, [vol = t.volume, sx = t.sx, sy = t.sy, sz = t.sz, tree, tier] {
            const int most = !tree ? kSwayMaxPieces : tier == 0 ? kSwayTreePieces : tier == 1 ? kSwayMidPieces : kSwayFarPieces;
            return cutKit(vol, sx, sy, sz, tree, most);
        }));
}

// THE KIT, part two: finished cuts uploaded and built, kSwayUploadsPerFrame
// pieces a frame -- each a flyer model in the template's own colour table
// (uploadMaterials resets every region before laying private colours, so a
// piece sharing its plant's table changes nothing).
void World::finishSwayKits() {
    size_t budget = kSwayUploadsPerFrame;
    for (auto &kv : swayKits_) {
        SwayKit &kit = kv.second;
        if (!kit.cutting) continue;
        if (kit.job) {
            if (kit.job->wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
            kit.cut = kit.job->get();
            kit.job.reset();
            kit.uploaded = 0;
            kit.pieces.clear();
        }
        const ModelTemplate &t = templateFor(kitKind(kv.first), kitIndex(kv.first));
        while (kit.uploaded < kit.cut.size() && budget > 0) {
            SwayCut &c = kit.cut[kit.uploaded++];
            --budget;
            HeldModel hm;
            hm.sx = t.sx, hm.sy = t.sy, hm.sz = t.sz;
            hm.matBase = t.matBase;
            hm.sway = true;
            hm.tri = pool_.upload(ctx_, c.mesh.tri);
            hm.triCount = c.mesh.tri.size();
            if (hm.tri == TriPool::kInvalid) continue;
            const int fi = int(flyers_.size());
            hm.blas = recordFlyerBuild(c.mesh, fi);
            flyers_.push_back(std::move(hm));
            SwayPiece pc;
            pc.flyer = fi, pc.weight = c.weight, pc.ax = c.ax, pc.ay = c.ay, pc.az = c.az;
            kit.pieces.push_back(pc);
            c.mesh = VoxMesh{};   // its CPU copy is done with
        }
        if (kit.uploaded >= kit.cut.size()) {
            kit.cut.clear();
            kit.cutting = false;
            kit.tried = true;
            // the base is the first cut: if it did not upload, the plant stays static
            if (kit.pieces.size() < 2 || kit.pieces[0].weight != 0.0f) kit.pieces.clear();
            swayKitsNew_ = true;
        }
        if (budget == 0) break;
    }
}

// THE SWAY'S OWN REPORT, every 5 s into the log whatever V2_SWAY_LOG says --
// how many trees there are, how many sway, and why the rest do not.
static void swayReport(double clock, size_t plants, int treesN, const int *tiers, int slots, int noRoom, int repacked,
                       int seen, int ring, int inel, int damaged, int noKit, int empty, int full, size_t want) {
    static double at = -1e9;
    static int repacks = 0;
    repacks += repacked;
    if (clock - at < 5.0) return;
    at = clock;
    std::printf("sway report: %zu swaying (%d trees: %d near, %d mid, %d far) in %d slots | trees seen %d (%d far ring) -- "
                "not swaying: ineligible %d, damaged %d, no kit yet %d, kit empty %d, no room %d, band full %d | "
                "%zu kits wanted, %d repacks\n",
                plants, treesN, tiers[0], tiers[1], tiers[2], slots, seen, ring, inel, damaged, noKit, empty, noRoom, full,
                want, repacks);
    std::fflush(stdout);
}

void World::selectSway(RtInstanceDesc *outD, V6Instance *outI, const std::vector<SwayDecorRun> &runs) {
    swayPlants_.clear();
    swayWant_.clear();
    swayShown_ = 0;
    if (swayBase_ < 0 || !swayOn_ || !swayEnv() || !swayEyeSet_) return;
    swayPickedAt_ = swayEye_;
    swayPickedT_ = swayClock_;
    swayKitsNew_ = false;
    struct Cand {
        float d2;
        size_t dst;
        uint64_t id;
        int kind, index;
    };
    static std::vector<Cand> cands;   // kept: ~10k a pick in the pines, every rebuild
    cands.clear();
    int dbgTree = 0, dbgFar = 0, dbgDamaged = 0, dbgNoKit = 0, dbgEmpty = 0, dbgFull = 0, dbgRing = 0;
    const float r2 = kSwayPickM * kSwayPickM;
    const float chunkR = float(CHUNK_M) * 0.7072f;
    // a far ring chunk keeps no DecorAt: its trees are known by the structure
    // they draw, which is also the untouched test (a damaged copy has its own)
    std::unordered_map<uint64_t, int> treeAt;
    for (size_t t = 0; t < pines_.size(); ++t)
        if (pines_[t].blas.as) treeAt.emplace(pines_[t].blas.as->getGpuAddress(), int(t));
    for (const SwayDecorRun &run : runs) {
        if (run.f) {
            const FarChunk &fc = *run.f;
            {   // a whole far chunk past the last swaying tree: none of its trees to look at
                const float fdx = (float(fc.cx) + 0.5f) * float(CHUNK_M) - swayEye_.x;
                const float fdz = (float(fc.cz) + 0.5f) * float(CHUNK_M) - swayEye_.z;
                const float reach = kSwayTreeMaxM + chunkR;
                if (fdx * fdx + fdz * fdz > reach * reach) continue;
            }
            const uint64_t base = (1ull << 62) | uint64_t(chunkKey(fc.cx, fc.cz)) * 131071ull;
            for (size_t i = 0; i < run.n && i < fc.decorDesc.size(); ++i) {
                const RtInstanceDesc &d = fc.decorDesc[i];
                if (!d.instanceMask) continue;
                const auto it = treeAt.find(d.accelerationStructure);
                if (it == treeAt.end()) continue;
                ++dbgTree, ++dbgRing;
                const float dx = d.transform[0][3] - swayEye_.x, dz = d.transform[2][3] - swayEye_.z;
                if (dx * dx + dz * dz > kSwayTreeMaxM * kSwayTreeMaxM) {
                    ++dbgFar;
                    continue;
                }
                cands.push_back({dx * dx + dz * dz, run.dst + i, base + i, 0, it->second});
            }
            continue;
        }
        const Chunk &c = *run.c;
        if (c.decorAt.size() != c.decorDesc.size()) continue;
        const float ccx = (float(c.cx) + 0.5f) * float(CHUNK_M), ccz = (float(c.cz) + 0.5f) * float(CHUNK_M);
        const float dcx = ccx - swayEye_.x, dcz = ccz - swayEye_.z;
        const bool plantsHere = std::sqrt(dcx * dcx + dcz * dcz) <= kSwayPickM + chunkR;   // trees: every chunk
        const uint64_t base = uint64_t(chunkKey(c.cx, c.cz)) * 131071ull;
        size_t w = run.dst;
        for (size_t i = 0; i < c.decorDesc.size(); ++i) {
            const DecorAt &q = c.decorAt[i];
            if (run.filtered && q.kind == 4) continue;   // its cones were not copied
            const size_t dst = w++;
            if (!c.decorDesc[i].instanceMask) continue;
            if (q.kind != 0 && !plantsHere) continue;
            const float dx = q.midX() - swayEye_.x, dz = q.midZ() - swayEye_.z, dy = q.y - swayEye_.y;
            const float d2 = dx * dx + dz * dz + 0.25f * dy * dy;
            if (q.kind == 0) ++dbgTree;
            if ((q.kind != 0 && d2 > r2) || (q.kind == 0 && d2 > kSwayTreeMaxM * kSwayTreeMaxM) ||
                !swayEligible(q.kind, q.index)) {
                if (q.kind == 0) ++dbgFar;
                continue;
            }
            // UNTOUCHED ONLY: a chopped or dug plant draws its own damaged copy,
            // and the kit is the whole template -- it would paint the hole over
            const ModelTemplate &tm = templateFor(q.kind, q.index);
            if (!tm.blas.as || c.decorDesc[i].accelerationStructure != tm.blas.as->getGpuAddress()) {
                if (q.kind == 0) ++dbgDamaged;
                continue;
            }
            cands.push_back({d2, dst, base + i, q.kind, q.index});
        }
    }
    std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.d2 < b.d2; });
    // -- WHO SWAYS: the nearest, up to the plants' part of the band
    constexpr int kPlantSlots = kSwaySlots - kGrassSlots;   // the back is the grass's
    struct Chosen {
        const Cand *cd;
        uint32_t key;
        uint64_t id;
        int n;
        int slot0 = -1;
        const SwayKit *kit = nullptr;
        SwayMem *mem = nullptr;   // its entry from the last pick, if it had one
    };
    std::vector<Chosen> chosen;
    chosen.reserve(cands.size());
    int total = 0;
    for (const Cand &cd : cands) {
        // the tier: the full cut near, fewer and bigger pieces further off
        const float d = std::sqrt(cd.d2);
        const int tier = cd.kind != 0 ? 0 : d < kSwayTreePickM ? 0 : d < kSwayMidM ? 1 : 2;
        uint32_t key = kitKey(cd.kind, cd.index, tier);
        auto it = swayKits_.find(key);
        if (it == swayKits_.end() || !it->second.tried || it->second.pieces.empty()) {
            if ((it == swayKits_.end() || (!it->second.tried && !it->second.cutting)) && swayWant_.size() < 256 &&
                std::find(swayWant_.begin(), swayWant_.end(), key) == swayWant_.end())
                swayWant_.push_back(key);
            // ...and meanwhile the coarser cut of the same tree, if that one is ready
            for (int t2 = tier + 1; t2 <= 2 && cd.kind == 0; ++t2) {
                const auto i2 = swayKits_.find(kitKey(cd.kind, cd.index, t2));
                if (i2 != swayKits_.end() && i2->second.tried && !i2->second.pieces.empty()) {
                    key = i2->first, it = i2;
                    break;
                }
            }
        }
        if (it == swayKits_.end() || (!it->second.tried && !it->second.cutting)) {
            if (cd.kind == 0) ++dbgNoKit;
            continue;
        }
        const SwayKit &kit = it->second;
        if (!kit.tried || kit.pieces.empty()) {   // still cutting, or does not sway
            if (cd.kind == 0) ++(kit.tried ? dbgEmpty : dbgNoKit);
            continue;
        }
        if (total + int(kit.pieces.size()) > kPlantSlots) {
            ++dbgFull;
            break;
        }
        total += int(kit.pieces.size());
        it->second.usedAt = swayClock_;
        chosen.push_back({&cd, key, cd.id, int(kit.pieces.size()), -1, &kit, nullptr});
    }
    // -- WHERE: a plant still picked KEEPS ITS SLOTS. This runs at every
    //    rebuild -- every frame while walking, since streaming rebuilds the top
    //    level whole -- and handing the slots out afresh in distance order moved
    //    pieces between slots constantly: each move told the denoiser and frame
    //    generation a piece had jumped metres, and the trees flickered on and off.
    //    New plants take the first free run that fits them.
    if (swaySlotOwner_.size() != size_t(kPlantSlots)) swaySlotOwner_.assign(size_t(kPlantSlots), ~0ull);
    std::vector<uint8_t> taken(size_t(kPlantSlots), 0);
    int kept = 0, fresh = 0, noRoom = 0;
    const uint32_t lastGen = swayGen_;
    for (Chosen &ch : chosen) {
        const auto it = swayMem_.find(ch.id);
        if (it == swayMem_.end()) continue;
        ch.mem = &it->second;
        // placed by the LAST pick, with the same piece count: it keeps them
        if (it->second.gen != lastGen || it->second.slot0 < 0 || it->second.n != ch.n) continue;
        ch.slot0 = it->second.slot0;
        std::fill(taken.begin() + ch.slot0, taken.begin() + ch.slot0 + ch.n, uint8_t(1));
        ++kept;
    }
    // NEXT-FIT, one pass over the band for all of them: first-fit from slot 0
    // for each of ~10k new trees on the first pick was 10k scans of 37k slots
    int cursor = 0, run = 0;
    for (Chosen &ch : chosen) {
        if (ch.slot0 >= 0) continue;
        for (; cursor < kPlantSlots; ++cursor) {
            run = taken[size_t(cursor)] ? 0 : run + 1;
            if (run == ch.n) {
                ch.slot0 = cursor - ch.n + 1;
                ++cursor, run = 0;
                break;
            }
        }
        if (ch.slot0 < 0) {   // fragmented: this one stays still this time
            ++noRoom;
            continue;
        }
        std::fill(taken.begin() + ch.slot0, taken.begin() + ch.slot0 + ch.n, uint8_t(1));
        ++fresh;
    }
    // -- ...AND IF ANYTHING FOUND NO ROOM, THE WHOLE BAND IS PACKED AFRESH,
    //    nearest first (user 2026-10-05: "still not every tree is swaying. im in
    //    the pine forest"). The total always fits -- the budget above saw to
    //    that -- but kept plants hold their slots, and the holes the leavers
    //    left are a far tree's two slots each: a near tree's 200 found no run of
    //    its own and stood still, the very trees in front of you. Repacking moves
    //    pieces between slots; the owner check in writeSwaySlots gives each a
    //    frame without motion, so nothing jumps.
    int repacked = 0;
    if (noRoom > 0) {
        int cur = 0;
        noRoom = kept = fresh = 0;
        for (Chosen &ch : chosen) {
            if (cur + ch.n > kPlantSlots) {
                ch.slot0 = -1, ++noRoom;
                continue;
            }
            ch.slot0 = cur, cur += ch.n, ++fresh;
        }
        repacked = 1;
    }
    // -- EACH PLANT ITS OWN ENTRY, found or made once, sized, and stamped with
    //    this pick -- before any loop runs in parallel. (An unordered_map's
    //    entries stay put as it grows, so the pointers taken above still hold.)
    const uint32_t gen = ++swayGen_;
    int slot = 0;
    swayPlants_.reserve(chosen.size());
    for (const Chosen &ch : chosen) {
        if (ch.slot0 < 0) continue;
        const Cand &cd = *ch.cd;
        SwayMem &m = ch.mem ? *ch.mem : swayMem_[ch.id];
        m.gen = gen, m.slot0 = ch.slot0, m.n = ch.n;
        const size_t n = ch.kit->pieces.size();
        if (m.st.size() != n) m.st.assign(n, SwaySpring{});
        if (m.sm.size() != 2 * n) m.sm.assign(2 * n, 0.0f);
        SwayPlant p;
        p.d = outD[cd.dst];
        p.info = outI[cd.dst];
        p.kit = ch.key;
        p.id = ch.id;
        p.slot0 = ch.slot0, p.n = ch.n;
        p.seed = hashU32(uint32_t(p.id), uint32_t(p.id >> 32));
        p.kitP = ch.kit, p.st = &m.st, p.sm = &m.sm;
        slot = std::max(slot, p.slot0 + p.n);
        outD[cd.dst].instanceMask = 0;   // drawn from the band now
        swayPlants_.push_back(p);
    }
    // springs kept for the plants still swaying, dropped for the rest
    for (auto it = swayMem_.begin(); it != swayMem_.end();)
        it = it->second.gen == gen ? std::next(it) : swayMem_.erase(it);
    swayPickDirty_ = true;
    swayShown_ = slot;
    {
        int tiersR[3] = {}, treesR = 0;
        for (const SwayPlant &p : swayPlants_)
            if (kitKind(p.kit) == 0) ++treesR, ++tiersR[std::min(2, kitTier(p.kit))];
        swayReport(swayClock_, swayPlants_.size(), treesR, tiersR, total, noRoom, repacked, dbgTree, dbgRing, dbgFar,
                   dbgDamaged, dbgNoKit, dbgEmpty, dbgFull, swayWant_.size());
    }
    static const bool kDbg = std::getenv("V2_SWAY_LOG") != nullptr;
    if (kDbg) {
        int trees = 0;
        for (const SwayPlant &p : swayPlants_) trees += kitKind(p.kit) == 0;
        // every tree there is: the near ring's (by distance band) and the far ring's
        static double countAt = -1e9;
        if (swayClock_ - countAt > 5.0) {
            countAt = swayClock_;
            int band[6] = {}, nearAll = 0, farAll = 0;
            for (const auto &kv : chunks_)
                for (const DecorAt &q : kv.second.decorAt) {
                    if (q.kind != 0) continue;
                    ++nearAll;
                    const float dx = q.midX() - swayEye_.x, dz = q.midZ() - swayEye_.z, d = std::sqrt(dx * dx + dz * dz);
                    ++band[d < 22 ? 0 : d < 50 ? 1 : d < 100 ? 2 : d < 200 ? 3 : d < 400 ? 4 : 5];
                }
            for (const auto &kv : far_) farAll += kv.second.decorKind[0];
            std::printf("sway trees: near ring %d (<22 m %d, <50 %d, <100 %d, <200 %d, <400 %d, beyond %d), far ring %d\n",
                        nearAll, band[0], band[1], band[2], band[3], band[4], band[5], farAll);
        }
        int tiers[3] = {};
        for (const SwayPlant &p : swayPlants_)
            if (kitKind(p.kit) == 0) ++tiers[std::min(2, kitTier(p.kit))];
        std::printf("sway pick: %zu plants (%d trees: %d near, %d mid, %d far; %d slots; %d kept their slots, %d new, %d no room) | "
                    "trees seen %d (%d in the far ring): ineligible %d, damaged %d, no kit yet %d, kit empty %d; band full %d\n",
                    swayPlants_.size(), trees, tiers[0], tiers[1], tiers[2], total, kept, fresh, noRoom, dbgTree, dbgRing,
                    dbgFar, dbgDamaged, dbgNoKit, dbgEmpty, dbgFull);
        std::fflush(stdout);
    }
    writeSwaySlots(false);
}

// Every band slot written: the chosen plants' pieces at their drawn steps, the
// rest masked off. `rest`: every step zero (a fresh pick with no history).
// AFTER A PICK the whole band (bases, hidden slots); EVERY OTHER FRAME only
// what moves -- and on every core (2026-10-05, the lag: 1.7 ms a frame).
void World::writeSwaySlots(bool rest) {
    if (swayBase_ < 0 || size_t(swayBase_) + kSwaySlots > instanceDescs_.size()) return;
    constexpr int kPlantSlots = kSwaySlots - kGrassSlots;
    if (swaySlotOwner_.size() != size_t(kPlantSlots)) swaySlotOwner_.assign(size_t(kPlantSlots), ~0ull);
    const bool full = swayPickDirty_ || rest;
    static std::vector<uint8_t> drawn;
    if (full) drawn.assign(size_t(kPlantSlots), 0);
    int hiDrawn = 0;
    for (const SwayPlant &p : swayPlants_) hiDrawn = std::max(hiDrawn, p.slot0 + p.n);
    static int hiLast = kPlantSlots;   // the first upload covers the whole band
    const bool smooth = smoothFlag();
    std::for_each(std::execution::par, swayPlants_.begin(), swayPlants_.end(), [&](const SwayPlant &p) {
        if (!p.kitP || !p.st || !p.sm) return;
        const SwayKit &kit = *p.kitP;
        const std::vector<SwaySpring> &sp = *p.st;
        if (sp.size() != kit.pieces.size() || int(kit.pieces.size()) < p.n) return;
        float m[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m[r * 3 + c] = p.d.transform[r][c];
        const float tx = p.d.transform[0][3], ty = p.d.transform[1][3], tz = p.d.transform[2][3];
        for (int k = 0; k < p.n; ++k) {
            const SwayPiece &pc = kit.pieces[size_t(k)];
            const size_t idx = size_t(swayBase_ + p.slot0 + k);
            const HeldModel &hm = flyers_[size_t(pc.flyer)];
            if (!hm.blas.as || hm.released) continue;
            // THE BASE NEVER MOVES: placed at the pick, and between picks only its
            // structure's address is refreshed -- a compaction moves it, and a
            // stale address is the DEVICE_HUNG of v2-hidden-instance-needs-live-blas
            if (k == 0 && !full) {
                instanceDescs_[idx].accelerationStructure = hm.blas.as->getGpuAddress();
                continue;
            }
            float fx = rest ? 0.0f : float(sp[size_t(k)].sx), fz = rest ? 0.0f : float(sp[size_t(k)].sz);
            if (!rest && smooth && p.sm->size() == 2 * kit.pieces.size())   // SMOOTH: where the springs are, unrounded
                fx = (*p.sm)[2 * size_t(k)], fz = (*p.sm)[2 * size_t(k) + 1];
            // MOTION ONLY FROM THE SAME PLANT: a slot that drew another plant
            // last frame has no motion to report -- see selectSway
            const size_t so = size_t(p.slot0 + k);
            const bool same = swaySlotOwner_[so] == p.id;
            swaySlotOwner_[so] = p.id;
            if (full) drawn[so] = 1;
            // the step is in WORLD x and z, whatever the plant's yaw: a pure translation
            place(idx, m, tx + fx * VOXEL_M, ty, tz + fz * VOXEL_M, p.d.instanceMask ? p.d.instanceMask : kMaskWorld,
                  true, pc.ax, pc.ay, pc.az, same);
            instanceDescs_[idx].accelerationStructure = hm.blas.as->getGpuAddress();
            V6Instance &in = instanceInfos_[idx];
            const float3 prev = in.prevOffset;
            in = p.info;
            in.prevOffset = prev;
            in.triOffset = hm.tri;
            in.matBase = hm.matBase;
        }
    });
    // A HIDDEN SLOT POINTS AT THE SAFE STRUCTURE, NOT AT ITS LAST PIECE
    // (2026-10-05: "getting this error and crashed" -- DEVICE_HUNG, 5 of 5 walks
    // through the Tahoe wood, none with V2_SWAY=0). Mask 0 only hides an
    // instance from RAYS: a top-level build or refit still reads the bounds out
    // of the structure it names. A plant that left the pick kept its pieces'
    // addresses, the pieces were then COMPACTED -- the uncompacted copies freed
    // and the memory reused -- and the next build read garbage bounds: a broken
    // tree of boxes, things flickering in and out, then a trace that never ended.
    // (Slots change hands only at a pick, so only then.)
    if (full) {
        for (int s = 0; s < kPlantSlots; ++s) {
            if (drawn[size_t(s)]) continue;
            swaySlotOwner_[size_t(s)] = ~0ull;
            const size_t idx = size_t(swayBase_ + s);
            instanceDescs_[idx].accelerationStructure = debrisSafeAs_;
            if (instanceDescs_[idx].instanceMask == 0) continue;
            instanceDescs_[idx].instanceMask = 0;
            if (idx < wasShown_.size()) wasShown_[idx] = 0;
        }
        swayPickDirty_ = false;
    }
    if (!instanceDescBuf_ || !instanceInfo_) return;
    // ONLY AS FAR AS ANY SLOT HAS BEEN DRAWN, this frame or the last (whose
    // slots were just hidden): 20k slots a frame was 2.6 MB for a few thousand
    const int upTo = std::max(hiDrawn, std::min(hiLast, kPlantSlots));
    hiLast = hiDrawn;
    if (upTo == 0) return;
    const size_t base = size_t(swayBase_), n = size_t(upTo);   // the grass uploads its own
    ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[base], base * sizeof(RtInstanceDesc), n * sizeof(RtInstanceDesc));
    ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[base], base * sizeof(V6Instance), n * sizeof(V6Instance));
}

// The drawn slots pointed at their pieces' structures as they are NOW -- called
// by drainCompactions when it has compacted a piece, which then asks for no
// rebuild (the frame's own writeSwaySlots uploads it before the refit).
void World::refreshSwayAddresses() {
    if (swayBase_ < 0 || size_t(swayBase_) + kSwaySlots > instanceDescs_.size()) return;
    for (const SwayPlant &p : swayPlants_) {
        if (!p.kitP || int(p.kitP->pieces.size()) < p.n) continue;
        for (int k = 0; k < p.n; ++k) {
            const HeldModel &hm = flyers_[size_t(p.kitP->pieces[size_t(k)].flyer)];
            if (!hm.blas.as || hm.released) continue;
            instanceDescs_[size_t(swayBase_ + p.slot0 + k)].accelerationStructure = hm.blas.as->getGpuAddress();
        }
    }
}

// WHERE THE SWAY'S FRAME GOES (user 2026-10-05: "now my game is laggy after
// you made those edits. why?") -- every 5 s into the log.
static void swayTiming(double clock, double motionMs, double writeMs, size_t plants, int slots) {
    static double at = -1e9, mSum = 0.0, wSum = 0.0, mWorst = 0.0, wWorst = 0.0;
    static int n = 0;
    mSum += motionMs, wSum += writeMs, ++n;
    mWorst = std::max(mWorst, motionMs), wWorst = std::max(wWorst, writeMs);
    if (clock - at < 5.0) return;
    at = clock;
    std::printf("sway timing: %zu swaying, %d slots | motion %.2f ms (worst %.2f), write+upload %.2f ms (worst %.2f), "
                "over %d frames\n",
                plants, slots, mSum / n, mWorst, wSum / n, wWorst, n);
    std::fflush(stdout);
    mSum = wSum = mWorst = wWorst = 0.0, n = 0;
}

void World::tickSway(const Vec3 &eye, float dt) {
    swayClock_ += double(dt);
    swayEye_ = float3(eye.x, eye.y, eye.z);
    swayEyeSet_ = true;
    if (!swayOn_ || !swayEnv() || swayBase_ < 0) {
        // NO BAND, NO CUT: tips cut out of the ground with nowhere to be drawn
        // would be grass gone missing
        if (grassCutOn_) grassCutTo(false, 0.0f, 0.0f);
        return;
    }
    // -- WHERE A SLOW SWAY FRAME GOES (2026-10-08, "why do the frames drop so
    //    suddenly"): the headless walk's worst frames were 30 ms of "publish +
    //    refit" with the TLAS refit only 2.6 of it -- this function is the rest.
    //    Any frame over 8 ms says which part.
    using SwClk = std::chrono::steady_clock;
    struct SwayLap {
        SwClk::time_point t0 = SwClk::now();
        double grass = 0.0, kits = 0.0, evict = 0.0;
        ~SwayLap() {
            const double all = std::chrono::duration<double, std::milli>(SwClk::now() - t0).count();
            if (all > 8.0)
                std::printf("sway slow: %.1f ms -- grass %.1f, kits (start + finish) %.1f, evict %.1f, motion %.1f\n", all,
                            grass, kits, evict, all - grass - kits - evict);
        }
    } lap;
    auto msSince = [](SwClk::time_point a) { return std::chrono::duration<double, std::milli>(SwClk::now() - a).count(); };
    auto tg = SwClk::now();
    tickGrass(dt);
    lap.grass = msSince(tg);
    // -- THE KITS: up to kSwayJobs cut at once on workers, the nearest asked for
    //    first; finished cuts uploaded a few pieces a frame
    auto tk = SwClk::now();
    int cutting = 0;
    for (const auto &kv : swayKits_) cutting += kv.second.cutting ? 1 : 0;
    while (!swayWant_.empty() && cutting < kSwayJobs) {
        const uint32_t key = swayWant_.front();
        swayWant_.erase(swayWant_.begin());
        auto it = swayKits_.find(key);
        if (it != swayKits_.end() && (it->second.tried || it->second.cutting)) continue;
        startSwayKit(key);
        ++cutting;
    }
    finishSwayKits();
    lap.kits = msSince(tk);
    auto te = SwClk::now();
    evictSwayKits();
    lap.evict = msSince(te);
    // -- A NEW PICK when the eye has moved, or new kits are waiting for one
    const float mx = swayEye_.x - swayPickedAt_.x, mz = swayEye_.z - swayPickedAt_.z;
    const bool moved = mx * mx + mz * mz > kSwayRepickM * kSwayRepickM;
    if ((moved || (swayKitsNew_ && swayWant_.empty()) || (swayPlants_.empty() && !swayWant_.empty())) &&
        swayClock_ - swayPickedT_ > kSwayRepickS) {
        tlasWanted_ = true;   // the pick happens in the rebuild
        swayPickedT_ = swayClock_;
    }
    if (swayPlants_.empty()) return;

    // -- THE MOTION (reworked the same day: "the trees dont seem to be moving at
    //    all"). A steady wind only LEANS a plant, and a lean held still is not
    //    motion -- the crowns sat one voxel downwind and never crossed another
    //    step. What moves a real plant is three things, summed per piece:
    //      * the LEAN: the wind's own strength, through a spring (gusts arrive
    //        and die away, they do not snap);
    //      * the ROCK: each plant's own back-and-forth along the wind, at its
    //        own slow frequency (a tall tree slower), bigger in a gust, with the
    //        top lagging the middle so it travels up the crown;
    //      * the FLUTTER: each piece's own quick shiver, its own frequency and
    //        phase -- added directly, not through the slow spring that had
    //        been smoothing it away. This is what keeps neighbours apart.
    //    Then ON THE GRID: a whole step when the sum is past the half, back only
    //    when clearly back (hysteresis), clamped to the kit's maxStep.
    dt = clampf(dt, 1e-4f, 0.05f);
    const float t = float(swayClock_);
    const WindField &wind = windField();
    constexpr float kK = 30.0f;             // the lean's spring (1/s^2)
    constexpr float kC = 9.0f;              // ...critically-ish damped: a gust eases in
    constexpr float kLeanPerMs = 0.16f;     // voxels of lean per m/s of wind, at the crown
    static int changes = 0;                 // steps that changed -- the log's motion count
    const bool smooth = smoothFlag();
    const auto tm0 = std::chrono::steady_clock::now();
    // ON EVERY CORE (2026-10-05, "now my game is laggy"): 12k plants, 25k
    // moving pieces in the pine forest was 2.2 ms a frame on one thread, behind
    // a mutex a sample. Each plant touches only its own state (pointers laid at
    // the pick) and the wind through one lock-free view.
    const WindField::View wv = wind.view();
    std::atomic<int> stepsNow{0};
    std::for_each(std::execution::par, swayPlants_.begin(), swayPlants_.end(), [&](const SwayPlant &p) {
        if (!p.kitP || !p.st || !p.sm) return;
        const SwayKit &kit = *p.kitP;
        std::vector<SwaySpring> &sp = *p.st;
        if (sp.size() != kit.pieces.size() || p.sm->size() != 2 * kit.pieces.size()) return;
        const float maxS = float(kit.maxStep);
        const bool tree = kitKind(p.kit) == 0;
        std::vector<float> *sm = p.sm;
        int myChanges = 0;
        // the plant's own rock: a tall tree slower and wider
        const float rockHz = (tree ? 0.30f : 0.75f) + (tree ? 0.25f : 0.45f) * hashf(p.seed, 7u);
        const float rockPh = 6.2831853f * hashf(p.seed, 8u);
        const float rockAmp = tree ? 0.45f * maxS + 0.35f : 0.75f;    // voxels at the top in a 5 m/s wind
        const float flutAmp = tree ? 0.55f : 0.45f;
        for (size_t k = 1; k < kit.pieces.size(); ++k) {   // [0] is the base: it never moves
            const SwayPiece &pc = kit.pieces[k];
            SwaySpring &s = sp[k];
            // where it is in the world: the plant's transform on its middle
            const float wx = p.d.transform[0][0] * pc.ax + p.d.transform[0][1] * pc.ay + p.d.transform[0][2] * pc.az + p.d.transform[0][3];
            const float wy = p.d.transform[1][0] * pc.ax + p.d.transform[1][1] * pc.ay + p.d.transform[1][2] * pc.az + p.d.transform[1][3];
            const float wz = p.d.transform[2][0] * pc.ax + p.d.transform[2][1] * pc.ay + p.d.transform[2][2] * pc.az + p.d.transform[2][3];
            const Vec3 w = wv.sample(wx, wy, wz);
            const float speed = std::sqrt(w.x * w.x + w.z * w.z);
            const float ux = speed > 1e-3f ? w.x / speed : 0.0f, uz = speed > 1e-3f ? w.z / speed : 0.0f;
            const float gust = clampf(speed / 5.0f, 0.0f, 2.0f);
            // the lean, through its spring
            const float lx = ux * pc.weight * speed * kLeanPerMs, lz = uz * pc.weight * speed * kLeanPerMs;
            s.vx += (kK * (lx - s.px) - kC * s.vx) * dt;
            s.vz += (kK * (lz - s.pz) - kC * s.vz) * dt;
            s.px += s.vx * dt;
            s.pz += s.vz * dt;
            // the rock: the plant's own, the top lagging by up to a quarter turn
            const float rock = std::sin(6.2831853f * rockHz * t + rockPh - 1.57f * pc.weight) * rockAmp * pc.weight *
                               (0.45f + 0.55f * gust);
            // the flutter: the piece's own
            const uint32_t h = hashU32(p.seed, uint32_t(k));
            const float freq = (tree ? 0.9f : 0.8f) + 1.0f * hashf(h, 1u);
            const float ph = 6.2831853f * hashf(h, 2u);
            const float flut = std::sin(6.2831853f * freq * t + ph) * (0.65f + 0.35f * std::sin(0.53f * t + 2.0f * ph)) *
                               flutAmp * pc.weight * gust;
            const float ax = s.px + ux * (rock + flut) - uz * flut * 0.5f;
            const float az = s.pz + uz * (rock + flut) + ux * flut * 0.5f;
            auto stepOf = [&](float pos, int cur) {
                if (std::fabs(pos - float(cur)) < 0.62f) return cur;
                return int(clampf(std::round(pos), -maxS, maxS));
            };
            const int nx = stepOf(ax, s.sx), nz = stepOf(az, s.sz);
            myChanges += (nx != s.sx) + (nz != s.sz);
            s.sx = nx, s.sz = nz;
            if (smooth) {
                const float lim = maxS + 0.5f;
                (*sm)[2 * k] = clampf(ax, -lim, lim);
                (*sm)[2 * k + 1] = clampf(az, -lim, lim);
            }
        }
        if (myChanges) stepsNow.fetch_add(myChanges, std::memory_order_relaxed);
    });
    changes += stepsNow.load();
    const auto tm1 = std::chrono::steady_clock::now();
    writeSwaySlots(false);
    swayTiming(swayClock_, std::chrono::duration<double, std::milli>(tm1 - tm0).count(),
               std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tm1).count(),
               swayPlants_.size(), swayShown_);

    static const bool kLog = std::getenv("V2_SWAY_LOG") != nullptr;
    if (kLog) {
        static double at = 0.0;
        if (swayClock_ >= at) {
            at = swayClock_ + 2.0;
            int stepped = 0, pieces = 0;
            for (const SwayPlant &p : swayPlants_)
                if (p.st)
                    for (const SwaySpring &s : *p.st) pieces++, stepped += (s.sx | s.sz) != 0;
            static int lastChanges = 0;
            std::printf("sway: %zu plants, %d pieces (%d slots), %d stepped off rest, %.0f step changes/s; %zu kits, %zu wanted\n",
                        swayPlants_.size(), pieces, swayShown_, stepped, double(changes - lastChanges) / 2.0,
                        swayKits_.size(), swayWant_.size());
            lastChanges = changes;
            std::fflush(stdout);
        }
    }
}

// ===========================================================================
// THE GRASS (2026-10-05, user: "what about the grass").
//
// Grass is not decor: its blades are strands in the GROUND's own mesh, so there
// is no plant instance to pick up and move. Instead the ground near the eye is
// meshed with its grass TIPS CUT OUT (voxel/grasscut.h, expandChunkCut): every
// blade three or more voxels tall keeps its lower third in the chunk and gives
// the rest to a PATCH -- the tips of a 4x4-column square, 40 cm -- built as its
// own small structure here. The patches are drawn from the back of the sway
// band, kGrassSlots of them, and each steps a whole voxel downwind and back:
//   * the LEAN: the wind at the patch through a quick spring;
//   * the RIPPLE: a wave travelling DOWNWIND across the field at about the
//     wind's speed, ~3 m long -- the gust you watch cross a meadow;
//   * the FLUTTER: the patch's own small shiver, so the wave front is ragged.
// The step is taken when the sum passes the half and given back only when it
// is clearly back (the plants' hysteresis), so a blade never chatters.
//
// THE DISC FOLLOWS THE EYE: when the eye is kGrassRecutM from its centre, the
// cut moves and the chunks under the old disc and the new one are re-meshed
// (urgently, as an edit is). A chunk and its patches arrive in ONE adopt
// (adoptMany), so the tips are never drawn twice or not at all.
//
// V2_GRASS=0 leaves the ground uncut; V2_SWAY_LOG=1 counts the patches too.
// ===========================================================================
namespace {
bool grassEnv() {
    static const bool on = [] {
        const char *e = std::getenv("V2_GRASS");
        return !(e && e[0] == '0');
    }();
    return on;
}
uint64_t grassKey(int pi, int pj) { return uint64_t(uint32_t(pi)) << 32 | uint32_t(pj); }
}   // namespace

namespace {
// a patch's place in its chunk: the same blades come back in the same place
uint64_t patchSlot(int pi, int pj, int layer) {
    return uint64_t(uint32_t(pi)) << 34 ^ uint64_t(uint32_t(pj)) << 2 ^ uint64_t(layer & 3);
}
// The chunk's previous patches, by place: where an identical one may be found.
struct PrevPatches {
    std::unordered_map<uint64_t, size_t> at;
    explicit PrevPatches(const std::vector<GrassPatch> *prev) {
        if (!prev) return;
        at.reserve(prev->size());
        for (size_t i = 0; i < prev->size(); ++i) {
            const GrassPatch &q = (*prev)[i];
            if (q.blas.as && q.hash) at.emplace(patchSlot(q.pi, q.pj, q.layer), i);
        }
    }
    // the index of an identical previous patch, or -1
    long long find(const std::vector<GrassPatch> &prev, const vox::GrassPatchMesh &pm) const {
        const auto it = at.find(patchSlot(pm.pi, pm.pj, pm.layer));
        if (it == at.end()) return -1;
        const GrassPatch &q = prev[it->second];
        return q.hash == pm.hash && q.tris == pm.mesh.tri.size() ? (long long)it->second : -1;
    }
};
// THE STRUCTURES BUILT AHEAD A FRAME (tickGrassStages): ~13 us each, so ~4 ms.
// 160 (~2 ms) until 2026-10-08 ("the grass stands are still loading in very
// slow"): a 1200-patch chunk waited 8 frames; at the user's 22-26 ms frames
// another 2 ms is affordable and halves it.
constexpr size_t kGrassAheadPerFrame = 320;
}   // namespace

bool World::buildGrassPatch(vox::GrassPatchMesh &pm, GrassPatch *out) {
    GrassPatch p;
    p.hash = pm.hash ? pm.hash : vox::grassPatchHash(pm);
    p.tris = pm.mesh.tri.size();
    p.tri = pool_.upload(ctx_, pm.mesh.tri);
    if (p.tri == TriPool::kInvalid) return false;
    // AN UNCOMPACTED STRUCTURE OF ITS OWN, as a felled piece's is (ownResult:
    // a slab range, freed fenced); the inputs go straight back, fenced too
    asClassNext_ = AsSlabHeap::kClsGrass;   // re-cut every 2.5 m: slabs of its own -- see kClsGrass
    Staged g = recordBuild(pm.mesh, nullptr, /*ownResult=*/true, nullptr);
    asClassNext_ = -1;
    if (!g.inputsInRing) {
        vertPool_.release(g.verts, epoch_, frameNo_);
        idxPool_.release(g.idx, epoch_, frameNo_);
    }
    if (!g.scratchInRing) scratchPool_.release(g.scratch, epoch_, frameNo_);
    p.blas.buffer = g.uncompacted;
    p.blas.as = g.as;
    p.blas.range = g.range;
    p.ax = pm.ax, p.ay = pm.ay, p.az = pm.az;
    p.pi = pm.pi, p.pj = pm.pj;
    p.layer = pm.layer, p.frac = pm.frac;
    *out = std::move(p);
    return true;
}

// A RE-CUT REBUILT EVERY PATCH OF EVERY CHUNK IT TOUCHED (2026-10-05,
// "optimize the wind and trees"): one structure per patch, hundreds a chunk,
// recorded on the main thread in the adopt -- the 16-19 ms "stream" frames of
// a walk through the meadow, every 2.5 m. But a disc moved 2.5 m leaves most
// of its patches exactly as they were, so a patch whose place and mesh match
// one the chunk already had is MOVED over, structure and all. Same blades,
// same structure: nothing on screen can differ. What a stage built ahead
// (`ready`) is taken next; only what is left is built here.
void World::buildGrassPatches(Chunk &c, std::vector<vox::GrassPatchMesh> &meshes, std::vector<GrassPatch> *reuse,
                              std::vector<GrassPatch> *ready) {
    for (vox::GrassPatchMesh &pm : meshes)
        if (!pm.hash) pm.hash = vox::grassPatchHash(pm);   // the mesher's worker does this; in case not
    const PrevPatches prev(reuse);
    std::vector<uint8_t> moved(reuse ? reuse->size() : 0, 0);
    for (size_t i = 0; i < meshes.size(); ++i) {
        vox::GrassPatchMesh &pm = meshes[i];
        if (pm.n <= 0 || pm.mesh.triCount() == 0) continue;
        if (reuse) {
            const long long k = prev.find(*reuse, pm);
            if (k >= 0 && !moved[size_t(k)]) {
                moved[size_t(k)] = 1;
                c.grass.push_back(std::move((*reuse)[size_t(k)]));
                continue;
            }
        }
        if (ready && i < ready->size() && (*ready)[i].blas.as) {
            c.grass.push_back(std::move((*ready)[i]));
            (*ready)[i] = GrassPatch{};
            continue;
        }
        GrassPatch p;
        if (buildGrassPatch(pm, &p)) c.grass.push_back(std::move(p));
    }
    meshes.clear();
    // built ahead but not taken (an identical patch was there after all): back
    if (ready)
        for (GrassPatch &p : *ready)
            if (p.blas.as) retireLoose(std::move(p.blas), p.tri, p.tris), p = GrassPatch{};
    // the moved ones leave the old list: only what is left there is released
    if (reuse && !moved.empty()) {
        size_t w = 0;
        for (size_t i = 0; i < reuse->size(); ++i)
            if (!moved[i]) {
                if (w != i) (*reuse)[w] = std::move((*reuse)[i]);
                ++w;
            }
        reuse->resize(w);
    }
}

// ---------------------------------------------------------------------------
// THE GRASS BUILT AHEAD (2026-10-05, "A few 20-30 ms frames when a chunk with
// ~1200 grass patches arrives ... what about this one").
//
// Reuse left a re-cut chunk still building 500-700 patch structures in its one
// adopt, ~13 us each: the walk's last 20-30 ms frames. So a near chunk whose
// grass needs more than kGrassAheadPerFrame new structures is HELD BACK when
// it is taken: its patches are built kGrassAheadPerFrame a frame, oldest
// stage first, and the chunk is adopted -- ground and patches in ONE adopt,
// as before -- the frame they are all there. Until then the chunk on screen
// is the one it replaces, with its own patches: nothing is drawn twice or
// missing, the cut only lands a few frames later (160 a frame: a 700-patch
// chunk is five frames, ~50 ms, of a disc that moves every 2.5 m).
//
// A staged chunk stays in requested_ (else the ring asks for it again), a
// newer build of the same chunk drops it (dropGrassStagesOf), and one the
// ring no longer wants is dropped. Only on the walking budget: a prime or a
// hop's backlog adopts as it always did.
// ---------------------------------------------------------------------------
bool World::stageGrass(ChunkBuild &b) {
    if (b.grass.empty()) return false;
    const long long key = chunkKey(b.cx, b.cz);
    const auto old = chunks_.find(key);
    const std::vector<GrassPatch> *prev = old != chunks_.end() ? &old->second.grass : nullptr;
    const PrevPatches pp(prev);
    GrassStage s;
    s.need.assign(b.grass.size(), 0);
    size_t n = 0;
    for (size_t i = 0; i < b.grass.size(); ++i) {
        vox::GrassPatchMesh &pm = b.grass[i];
        if (pm.n <= 0 || pm.mesh.triCount() == 0) continue;
        if (!pm.hash) pm.hash = vox::grassPatchHash(pm);
        if (prev && pp.find(*prev, pm) >= 0) continue;   // reused at the adopt
        s.need[i] = 1;
        ++n;
    }
    if (n <= kGrassAheadPerFrame) return false;   // fits in its adopt, as before
    s.pre.resize(b.grass.size());
    s.b = std::move(b);
    grassStages_.push_back(std::move(s));
    requested_.insert(key);   // in flight still: see above
    return true;
}

void World::tickGrassStages(std::vector<ChunkBuild> &batch) {
    size_t budget = grassAheadOverride() ? grassAheadOverride() : streamOld() ? 160 : kGrassAheadPerFrame;
    size_t built = 0;
    // NEAREST THE DISC'S CENTRE FIRST, not oldest first (user 2026-10-08: "some
    // of the patches dont load in on time. the patches should load from inwards
    // to outwards"): the budget goes to the stage in order, so an old stage at
    // the rim held up the chunk under the player. A stage keeps its progress
    // (next, pre) when it moves in the list.
    if (grassStages_.size() > 1) {
        const float ex = grassCutX_, ez = grassCutZ_;
        auto d2 = [&](const GrassStage &s) {
            const float dx = (float(s.b.cx) + 0.5f) * CHUNK_M - ex, dz = (float(s.b.cz) + 0.5f) * CHUNK_M - ez;
            return dx * dx + dz * dz;
        };
        std::stable_sort(grassStages_.begin(), grassStages_.end(),
                         [&](const GrassStage &a, const GrassStage &b) { return d2(a) < d2(b); });
    }
    for (size_t k = 0; k < grassStages_.size();) {
        GrassStage &s = grassStages_[k];
        const long long key = chunkKey(s.b.cx, s.b.cz);
        if (!wanted_.count(key)) {   // the ring moved on
            dropGrassStage(s);
            requested_.erase(key);
            ++prof_.nearDropped;
            grassStages_.erase(grassStages_.begin() + ptrdiff_t(k));
            continue;
        }
        while (s.next < s.b.grass.size()) {
            const size_t i = s.next;
            if (s.need[i]) {
                if (budget == 0) break;
                // ...AND THE FRAME'S BUILD BUDGET, after the first 32 (2026-10-08 lows pass:
                // 2.4-5 ms of GPU on the slowest frames was this, beside a near chunk's build)
                if (built >= 32 && buildTrisFrame_ >= buildTrisCap()) break;
                buildGrassPatch(s.b.grass[i], &s.pre[i]);   // a failed one is built again at the adopt
                --budget;
                ++built;
            }
            ++s.next;
        }
        if (s.next < s.b.grass.size()) break;   // the budget is spent: the rest wait, in order
        // ALL THERE: the chunk goes into this frame's batch, its patches with it
        requested_.erase(key);
        batch.push_back(std::move(s.b));
        GrassStage &r = grassReady_[key];
        if (!r.pre.empty()) dropGrassStage(r);   // (two in one frame: the older one's go back)
        r.pre = std::move(s.pre);
        grassStages_.erase(grassStages_.begin() + ptrdiff_t(k));
    }
}

void World::dropGrassStage(GrassStage &s) {
    for (GrassPatch &p : s.pre)
        if (p.blas.as) retireLoose(std::move(p.blas), p.tri, p.tris), p = GrassPatch{};
    s.pre.clear();
}

void World::dropGrassStagesOf(long long key) {
    for (size_t k = 0; k < grassStages_.size();) {
        if (chunkKey(grassStages_[k].b.cx, grassStages_[k].b.cz) != key) {
            ++k;
            continue;
        }
        dropGrassStage(grassStages_[k]);
        grassStages_.erase(grassStages_.begin() + ptrdiff_t(k));
    }
}

void World::clearGrassStages() {
    for (GrassStage &s : grassStages_) dropGrassStage(s);
    grassStages_.clear();
    for (auto &kv : grassReady_) dropGrassStage(kv.second);
    grassReady_.clear();
}

// Handed back FENCED: a patch may be in the frame the device is still drawing.
void World::releaseGrass(Chunk &c) {
    if (c.grass.empty()) return;
    // NO SLOT KEEPS A RETIRED PATCH'S ADDRESS, not even until the next tick:
    // a top-level rebuild copies the band as it stands (restoreBand), and a
    // structure pointing at freed memory is a GPU hang, not a wrong pixel
    if (swayBase_ >= 0 && grassShown_ > 0 && size_t(swayBase_) + kSwaySlots <= instanceDescs_.size()) {
        std::unordered_set<uint64_t> dead;
        for (const GrassPatch &p : c.grass)
            if (p.blas.as) dead.insert(p.blas.as->getGpuAddress());
        const int g0 = kSwaySlots - kGrassSlots;
        for (int s = 0; s < grassShown_; ++s) {
            const size_t idx = size_t(swayBase_ + g0 + s);
            if (!dead.count(instanceDescs_[idx].accelerationStructure)) continue;
            instanceDescs_[idx].instanceMask = 0;
            instanceDescs_[idx].accelerationStructure = debrisSafeAs_;
            if (idx < wasShown_.size()) wasShown_[idx] = 0;
            if (size_t(s) < grassSlotKey_.size()) grassSlotKey_[size_t(s)] = ~0ull;
        }
    }
    for (GrassPatch &p : c.grass) retireLoose(std::move(p.blas), p.tri, p.tris);
    c.grass.clear();
}

// Move (or lift) the cut, and re-mesh every chunk under the old disc and the new.
void World::grassCutTo(bool on, float x, float z) {
    std::vector<std::pair<int, int>> touched;
    auto under = [&](float cx, float cz) {
        const float r = kGrassCutR + 1.0f;
        const int i0 = int(std::floor((cx - r) / CHUNK_M)), i1 = int(std::floor((cx + r) / CHUNK_M));
        const int j0 = int(std::floor((cz - r) / CHUNK_M)), j1 = int(std::floor((cz + r) / CHUNK_M));
        for (int i = i0; i <= i1; ++i)
            for (int j = j0; j <= j1; ++j)
                if (std::find(touched.begin(), touched.end(), std::make_pair(i, j)) == touched.end())
                    touched.push_back({i, j});
    };
    if (grassCutOn_) under(grassCutX_, grassCutZ_);
    if (on) under(x, z);
    // INWARD OUT (user 2026-10-08: "the patches should load from inwards to
    // outwards like the terrain"). remesh() pushes each chunk to the FRONT of
    // the mesh queue and a worker takes the first urgent job it finds, so the
    // LAST one asked for is meshed first -- in grid order that was a corner of
    // the disc. Asked for farthest first, the chunk under the eye goes last and
    // so is meshed first.
    {
        const float ox = x, oz = z;
        auto d2 = [&](const std::pair<int, int> &c) {
            const float dx = (float(c.first) + 0.5f) * CHUNK_M - ox, dz = (float(c.second) + 0.5f) * CHUNK_M - oz;
            return dx * dx + dz * dz;
        };
        std::stable_sort(touched.begin(), touched.end(),
                         [&](const std::pair<int, int> &a, const std::pair<int, int> &b) { return d2(a) > d2(b); });
    }
    vox::setGrassCut(on, x, z, kGrassCutR);
    grassCutOn_ = on;
    grassCutX_ = x, grassCutZ_ = z;
    grassCutT_ = swayClock_;
    remesh(touched);
}

void World::tickGrass(float dt) {
    const int g0 = kSwaySlots - kGrassSlots;
    if (grassSlotKey_.size() != size_t(kGrassSlots)) grassSlotKey_.assign(size_t(kGrassSlots), ~0ull);
    // -- THE DISC
    if (grassEnv()) {
        const float mx = swayEye_.x - grassCutX_, mz = swayEye_.z - grassCutZ_;
        if ((!grassCutOn_ || mx * mx + mz * mz > kGrassRecutM * kGrassRecutM) && swayClock_ - grassCutT_ > 0.5)
            grassCutTo(true, swayEye_.x, swayEye_.z);
    } else if (grassCutOn_) {
        grassCutTo(false, 0.0f, 0.0f);
    }
    // -- THE PATCHES near the disc, in a stable order so a slot keeps its patch
    struct Pick {
        uint64_t key;    // the patch AND its layer: base * 4 + layer
        uint64_t base;   // the patch: its spring, its wave
        const GrassPatch *p;
        uint32_t matBase;
    };
    static std::vector<Pick> picks;
    picks.clear();
    if (grassCutOn_) {
        // TWO CHUNKS FURTHER than the disc itself (was 0.7 of one): a chunk under
        // an OLDER disc keeps its cut ground until its re-mesh lands, and its tips
        // must still draw meanwhile or it is bare dirt -- see the pick below
        const float r = kGrassCutR + float(CHUNK_M) * 2.7072f;
        for (const auto &kv : chunks_) {
            const Chunk &c = kv.second;
            if (c.grass.empty()) continue;
            const float dx = (float(c.cx) + 0.5f) * CHUNK_M - grassCutX_, dz = (float(c.cz) + 0.5f) * CHUNK_M - grassCutZ_;
            if (dx * dx + dz * dz > r * r) continue;
            const uint32_t tk = desertTable_ * 65537u + arcticTable_ + tropicsTable_ * 257u + 1u;
            if (c.tableAt == 0xFFFFFFFFu || c.tableKey != tk) c.tableAt = terrainTableAt(c.cx, c.cz), c.tableKey = tk;
            for (const GrassPatch &p : c.grass)
                if (p.blas.as) {
                    const uint64_t b = grassKey(p.pi, p.pj);
                    picks.push_back({b * 4ull + uint64_t(p.layer), b, &p, c.tableAt});
                }
        }
        // -- MORE PATCHES THAN SLOTS: THE NEAREST KEEP THEIRS (user 2026-10-08: "the
        //    grass doesnt load at all and it looks like dirt, and then it loads in.
        //    so it disspears and then loads in back") ------------------------------
        // This sorted by KEY and cut the list at kGrassSlots, and the key is the
        // patch's grid place -- so whenever a moving disc left more than 4096 tips
        // about (the new disc's, plus the old disc's until its chunks re-mesh), the
        // ones dropped were a whole strip of the grid, under the player as often as
        // not. Their ground is already cut to the stubs: bare dirt, until the old
        // chunks re-meshed and the count fell back. Now the farthest from the eye go,
        // and what is kept is put back in key order so a slot keeps its patch.
        if (picks.size() > size_t(kGrassSlots)) {
            const float ex = swayEye_.x, ez = swayEye_.z;
            auto far2 = [ex, ez](const Pick &a) {
                const float dx = a.p->ax - ex, dz = a.p->az - ez;
                return dx * dx + dz * dz;
            };
            std::nth_element(picks.begin(), picks.begin() + kGrassSlots, picks.end(), [&](const Pick &a, const Pick &b) {
                const float da = far2(a), db = far2(b);
                return da < db || (da == db && a.key < b.key);
            });
            picks.resize(size_t(kGrassSlots));
        }
        std::sort(picks.begin(), picks.end(), [](const Pick &a, const Pick &b) { return a.key < b.key; });
    }
    // -- THE MOTION
    dt = clampf(dt, 1e-4f, 0.05f);
    const float t = float(swayClock_);
    const WindField &wind = windField();
    constexpr float kK = 60.0f, kC = 12.0f;   // a blade answers faster than a branch
    constexpr float kLeanPerMs = 0.06f;        // voxels per m/s, to at most 0.35: a lean alone never steps
    constexpr float kWaveM = 5.0f;             // the ripple's length
    static int changes = 0;
    static double speedSum = 0.0, speedMin = 1e9, speedMax = 0.0;
    static int speedN = 0;
    static const float kI[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    // THE WAVE TRAVELS WITH THE PREVAILING WIND, not with each cell's sample:
    // `along` is a WORLD coordinate (10 km out at Tahoe), so a thousandth of
    // jitter in a sampled direction moved the crest metres a frame -- measured,
    // 10 step changes a patch a second, a flicker
    const Vec3 pw = wind.prevailing();
    const WindField::View gwv = wind.view();
    const float pSpeed = std::sqrt(pw.x * pw.x + pw.z * pw.z);
    const float wx = pSpeed > 1e-3f ? pw.x / pSpeed : 1.0f, wz = pSpeed > 1e-3f ? pw.z / pSpeed : 0.0f;
    const float waveV = std::max(1.0f, 0.6f * pSpeed);
    // ...AND FROM A LOCAL ORIGIN, with the distance it has travelled INTEGRATED:
    // the direction wanders (~0.03 rad/s) and turning a plane wave about the
    // world's origin, 10 km off, swings it hundreds of metres a second; and the
    // speed steps at Flow's 30 Hz, which jumps waveV * t by metres at t = 100 s.
    // The origin is the cut's centre, and when it moves the offset carries the
    // wave on, so a crest never jumps.
    static float oX = 0.0f, oZ = 0.0f, offA = 0.0f, offC = 0.0f, gone = 0.0f;
    static bool oSet = false;
    if (!oSet || grassCutX_ != oX || grassCutZ_ != oZ) {
        if (oSet) {
            offA += (grassCutX_ - oX) * wx + (grassCutZ_ - oZ) * wz;
            offC += (grassCutZ_ - oZ) * wx - (grassCutX_ - oX) * wz;
        }
        oX = grassCutX_, oZ = grassCutZ_, oSet = true;
    }
    gone = std::fmod(gone + waveV * dt, 20.0f * kWaveM);   // a common period of the wave (x20) and its envelope (x2)
    std::unordered_set<uint64_t> seen;
    seen.reserve(picks.size() * 2);
    // ONE SPRING AND ONE WAVE A PATCH, every layer of it scaled up the blade:
    // the picks come sorted, a patch's layers together, so the motion is worked
    // once when the patch changes and each layer takes its share
    uint64_t lastBase = ~0ull;
    float ax = 0.0f, az = 0.0f;
    for (size_t s = 0; s < picks.size(); ++s) {
        const Pick &pk = picks[s];
        const GrassPatch &p = *pk.p;
        seen.insert(pk.key);
        if (pk.base != lastBase) {
        lastBase = pk.base;
        const uint64_t dynKey = pk.base * 4ull + 3ull;   // layer 3 is never a layer: the patch's own spring
        seen.insert(dynKey);
        SwaySpring &sp = grassSprings_[dynKey];
        // THE AIR OVER THE GRASS, not in it: the field's cell at the blades is
        // half inside the ground's collision box and reads ~0 (measured: 0..7,
        // mean 2.3 m/s at the Tahoe meadow, and 85% of the patches never moved)
        const Vec3 w = gwv.sample(p.ax, p.ay + 1.5f, p.az);
        const float speed = std::sqrt(w.x * w.x + w.z * w.z);
        const float ux = speed > 1e-3f ? w.x / speed : 0.0f, uz = speed > 1e-3f ? w.z / speed : 0.0f;

        speedSum += speed, speedMin = std::min(speedMin, double(speed)), speedMax = std::max(speedMax, double(speed)), ++speedN;
        const float lean = std::min(0.35f, speed * kLeanPerMs);
        sp.vx += (kK * (ux * lean - sp.px) - kC * sp.vx) * dt;
        sp.vz += (kK * (uz * lean - sp.pz) - kC * sp.vz) * dt;
        sp.px += sp.vx * dt;
        sp.pz += sp.vz * dt;
        // how hard it blows HERE, from the lean's spring (smooth), not the raw sample
        const float gust = clampf(std::sqrt(sp.px * sp.px + sp.pz * sp.pz) / (5.0f * kLeanPerMs), 0.0f, 1.2f);
        // the ripple: a crest travelling downwind at ~0.6 of the wind, under a
        // longer, slower GUST envelope -- so a crest sweeps a stretch of the
        // field, then a lull, not an even sea of waves. One crest steps a patch
        // over and back ONCE (measured first with a quick even wave and a strong
        // flutter: 12 changes a patch a second -- a flicker, not wind).
        const float lx = p.ax - oX, lz = p.az - oZ;
        const float along = lx * wx + lz * wz + offA, across = lz * wx - lx * wz + offC;
        const float env = 0.55f + 0.45f * std::sin(6.2831853f * (along - 0.5f * gone) / (5.0f * kWaveM) + 0.35f * across);
        const float ripple = std::max(0.0f, std::sin(6.2831853f * (along - gone) / kWaveM + 0.6f * std::sin(0.4f * across))) *
                             0.75f * gust * env;
        const uint32_t h = hashU32(uint32_t(pk.base), uint32_t(pk.base >> 32));
        const float flut = std::sin(6.2831853f * (1.1f + 0.8f * hashf(h, 1u)) * t + 6.2831853f * hashf(h, 2u)) * 0.12f * gust;
        ax = sp.px + wx * (ripple + flut) - wz * flut * 0.4f;
        az = sp.pz + wz * (ripple + flut) + wx * flut * 0.4f;
        }
        // THIS LAYER'S SHARE: the top of the blade 1.6x the patch's motion (up
        // to two voxels), the layers under it less -- a bend up the blade.
        // Each layer steps on its own hysteresis, so on the grid a gust is
        // seen climbing the blade, the top over first.
        constexpr float kBend = 1.6f;
        const float lxv = ax * kBend * p.frac, lzv = az * kBend * p.frac;
        SwaySpring &sp = grassSprings_[pk.key];   // the layer's own drawn step
        const float most = std::max(1.0f, std::round(2.0f * p.frac));
        auto stepOf = [most](float pos, int cur) {
            if (std::fabs(pos - float(cur)) < 0.62f) return cur;
            return int(clampf(std::round(pos), -most, most));
        };
        const int nx = stepOf(lxv, sp.sx), nz = stepOf(lzv, sp.sz);
        changes += (nx != sp.sx) + (nz != sp.sz);
        sp.sx = nx, sp.sz = nz;
        // -- the slot: a pure translation of whole voxels; tracked only when
        //    the slot drew this same patch last frame (else no motion to report)
        const size_t idx = size_t(swayBase_ + g0 + int(s));
        const bool same = grassSlotKey_[s] == pk.key;
        grassSlotKey_[s] = pk.key;
        const bool sm = smoothFlag();   // SMOOTH: where the spring and the wave are, unrounded
        const float gx = sm ? clampf(lxv, -2.0f, 2.0f) : float(sp.sx), gz = sm ? clampf(lzv, -2.0f, 2.0f) : float(sp.sz);
        place(idx, kI, gx * VOXEL_M, 0.0f, gz * VOXEL_M, kMaskWorld, true, p.ax, p.ay, p.az, same);
        instanceDescs_[idx].accelerationStructure = p.blas.as->getGpuAddress();
        V6Instance &in = instanceInfos_[idx];
        const float3 prev = in.prevOffset;
        in = V6Instance{};
        in.prevOffset = prev;
        in.kind = KIND_TERRAIN;
        in.tint = float3(1.0f, 1.0f, 1.0f);
        in.triOffset = p.tri;
        in.matBase = pk.matBase;
    }
    // the rest hidden -- and pointed at the safe structure: a patch's own may
    // already be retired
    for (int s = int(picks.size()); s < std::max(grassShown_, int(picks.size())); ++s) {
        const size_t idx = size_t(swayBase_ + g0 + s);
        instanceDescs_[idx].instanceMask = 0;
        instanceDescs_[idx].accelerationStructure = debrisSafeAs_;
        if (idx < wasShown_.size()) wasShown_[idx] = 0;
        grassSlotKey_[size_t(s)] = ~0ull;
    }
    const int upto = std::max(grassShown_, int(picks.size()));
    grassShown_ = int(picks.size());
    // springs kept only for the patches in the disc
    if (grassSprings_.size() > seen.size() + 512)
        for (auto it = grassSprings_.begin(); it != grassSprings_.end();)
            it = seen.count(it->first) ? std::next(it) : grassSprings_.erase(it);
    if (upto > 0 && instanceDescBuf_ && instanceInfo_) {
        const size_t base = size_t(swayBase_ + g0), n = size_t(upto);
        ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[base], base * sizeof(RtInstanceDesc), n * sizeof(RtInstanceDesc));
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[base], base * sizeof(V6Instance), n * sizeof(V6Instance));
    }
    static const bool kLog = std::getenv("V2_SWAY_LOG") != nullptr;
    if (kLog) {
        static double at = 0.0;
        static int lastChanges = 0;
        if (swayClock_ >= at) {
            at = swayClock_ + 2.0;
            int stepped = 0;
            for (const Pick &pk : picks) {
                const SwaySpring &sp = grassSprings_[pk.key];
                stepped += (sp.sx | sp.sz) != 0;
            }
            std::printf("grass: cut %s at %.1f %.1f, %zu patches drawn, %d stepped off rest, %.0f step changes/s; "
                        "wind %.2f..%.2f mean %.2f m/s\n",
                        grassCutOn_ ? "on" : "off", grassCutX_, grassCutZ_, picks.size(), stepped,
                        double(changes - lastChanges) / 2.0, speedN ? speedMin : 0.0, speedMax,
                        speedN ? speedSum / speedN : 0.0);
            speedSum = 0.0, speedMin = 1e9, speedMax = 0.0, speedN = 0;
            lastChanges = changes;
            std::fflush(stdout);
        }
    }
}

}  // namespace v2
