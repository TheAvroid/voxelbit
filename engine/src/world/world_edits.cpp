// ---------------------------------------------------------------------------
// world_edits.cpp -- World's bites, the hoe, fruit, the mushroom, cutting blades, breaking a boulder, the float map.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

bool World::lowestFruitNear(const Vec3 &p, float maxR, Vec3 *atOut) const {
    const float r2 = maxR * maxR;
    bool any = false;
    Vec3 best{0.0f, 0.0f, 0.0f};
    const float span = maxR + 8.0f;
    const int x0 = floorDiv(int(std::floor((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(std::floor((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(std::floor((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(std::floor((p.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            const Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (q.kind != 6 || !c.decorDesc[i].instanceMask) continue;
                const float dx = q.midX() - p.x, dz = q.midZ() - p.z;
                if (dx * dx + dz * dz > r2) continue;
                if (any && q.y >= best.y) continue;
                best = Vec3{q.midX(), q.y, q.midZ()};
                any = true;
            }
        }
    if (any && atOut) *atOut = best;
    return any;
}

int World::takeFruitAlong(const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *atOut,
                       float *missedByM) {
    if (missedByM) *missedByM = -1.0f;
    if (fruit_.empty()) return -1;
    // -- NEAREST TO THE AIM LINE, NOT FIRST INSIDE A TUBE --------------
    //
    // (user 2026-09-17, twice: "picking fruit still is not working.")
    //
    // THE FIRST VERSION MARCHED THE RAY in 10 cm steps and took the first
    // fruit within 35 cm of a sample point. That is a 35 cm tube out to
    // eight metres, which is about two and a half degrees of aim -- and it
    // is asked at the impact frame of a swing, by which time the view has
    // moved with the animation. It also cost eighty passes over the decor
    // of four chunks to answer.
    //
    // ONE PASS, AND THE RIGHT QUESTION. Every fruit in range is projected
    // onto the aim line: how far ALONG it (must be in front of the eye and
    // inside the reach) and how far OFF it (the perpendicular miss). The
    // smallest miss wins. That is what "the one I am looking at" means,
    // and it cannot be defeated by a fruit that happens to sit between two
    // sample points.
    //
    // kFruitAimM IS GENEROUS ON PURPOSE. A fruit is 40 cm and hangs among
    // leaves that hide its edges; asking for the centre to within a fruit's
    // own width is asking for marksmanship, not for picking. It reports the
    // miss it rejected, so a caller can say whether the aim was close.
    const float reach = maxf(0.5f, reachM);
    float bestMiss = 1e9f;
    long long bestKey = -1;
    int bestIdx = -1, bestKind = -1;
    Vec3 bestAt{0.0f, 0.0f, 0.0f};
    float nearestMiss = 1e9f;
    const float span = reach + 4.0f;
    const int x0 = floorDiv(int(std::floor((eye.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(std::floor((eye.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(std::floor((eye.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(std::floor((eye.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (q.kind != 6) continue;
                if (!c.decorDesc[i].instanceMask) continue;   // already taken
                const ModelTemplate &mt = templateFor(6, int(q.index));
                const Vec3 m{q.midX(), q.y + 0.5f * float(mt.sy) * VOXEL_M, q.midZ()};
                const Vec3 d{m.x - eye.x, m.y - eye.y, m.z - eye.z};
                const float along = d.x * dir.x + d.y * dir.y + d.z * dir.z;
                if (along < 0.0f || along > reach) continue;   // behind, or out of reach
                const float off2 = maxf(0.0f, (d.x * d.x + d.y * d.y + d.z * d.z) -
                                                  along * along);
                const float off = sqrtf(off2);
                if (off < nearestMiss) nearestMiss = off;
                if (off > kFruitAimM || off >= bestMiss) continue;
                bestMiss = off;
                bestKey = chunkKey(cx, cz);
                bestIdx = int(i);
                bestKind = int(q.index);
                bestAt = m;
            }
        }
    if (missedByM && nearestMiss < 1e8f) *missedByM = nearestMiss;
    if (bestIdx < 0) return -1;

    auto it = chunks_.find(bestKey);
    if (it == chunks_.end()) return -1;
    it->second.decorDesc[size_t(bestIdx)].instanceMask = 0;
    // REMEMBERED OFF THE CHUNK, or adoptMany puts it straight back on the
    // next re-mesh -- see hideScatterOn, where that was reported three
    // times against the flowers.
    hiddenScatter_.insert({bestKey, bestIdx});
    rebuildTlas();   // the TLAS carries the mask
    if (atOut) *atOut = bestAt;
    return bestKind;
}

void World::hideScatterOn(const Vec3 &p, float radiusM, std::vector<std::pair<long long, int>> *out) {
    const float r2 = radiusM * radiusM;
    const float span = radiusM + 8.0f;
    const int x0 = floorDiv(int(std::floor((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(std::floor((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(std::floor((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(std::floor((p.z + span) / VOXEL_M)), CHUNK_VOX);
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (q.kind != 2 && q.kind != 3 && q.kind != 4) continue;   // flower, cap, cone
                if (!c.decorDesc[i].instanceMask) continue;                // already down
                // WHERE IT STANDS, not where its model's corner is.
                const float dx = q.midX() - p.x, dz = q.midZ() - p.z;
                if (dx * dx + dz * dz > r2) continue;
                c.decorDesc[i].instanceMask = 0;
                out->push_back({chunkKey(cx, cz), int(i)});
                // ...AND REMEMBERED OFF THE CHUNK, or the re-mesh this
                // till has already asked for puts it straight back.
                hiddenScatter_.insert({chunkKey(cx, cz), int(i)});
            }
        }
    // THE TLAS CARRIES THE MASK, so changing one is a rebuild -- the same
    // line dropHangers' caller runs after it clears a hive.
    rebuildTlas();
}

auto World::bounceFramesFor(int model) -> BounceFrames & {
    auto it = bounceFrames_.find(model);
    if (it != bounceFrames_.end()) return it->second;
    BounceFrames bf;
    const ModelTemplate &t = templateFor(3, model);
    if (!t.volume.empty() && t.sx > 0 && t.sy > 0 && t.sz > 0) {
        const size_t plane = size_t(t.sx) * size_t(t.sz);
        std::vector<int> area(size_t(t.sy), 0);
        int widest = 0;
        for (int y = 0; y < t.sy; ++y) {
            const uint8_t *row = t.volume.data() + size_t(y) * plane;
            for (size_t k = 0; k < plane; ++k) area[size_t(y)] += row[k] != mat::AIR;
            widest = maxi(widest, area[size_t(y)]);
        }
        int y = 0;
        while (y < t.sy && area[size_t(y)] > 0 && area[size_t(y)] * 5 < widest * 3) ++y;
        bf.stemH = y;
        // the stem: the low rows under 60% of the cap's widest (a fat bolete stem
        // counts). A third of it pressed, at least a row, never half of it
        bf.amp = (y >= 2) ? mini(maxi(1, int(std::lround(float(y) * 0.35f))), maxi(1, y / 2)) : 0;
        bf.amp = mini(bf.amp, 6);
    }
    const size_t n = size_t(2 * bf.amp + 1);
    bf.blas.resize(n);
    bf.tri.assign(n, TriPool::kInvalid);
    bf.tris.assign(n, 0);
    bf.tried.assign(n, 0);
    return bounceFrames_.emplace(model, std::move(bf)).first->second;
}

bool World::buildBounceFrame(int model, BounceFrames &bf, int off) {
    const size_t fi = size_t(off + bf.amp);
    if (bf.tried[fi]) return bf.blas[fi].valid();
    bf.tried[fi] = 1;
    const ModelTemplate &t = templateFor(3, model);
    const size_t plane = size_t(t.sx) * size_t(t.sz);
    const int at = bf.stemH / 2;   // the row taken out or repeated
    const int sy = t.sy + off;
    std::vector<uint8_t> vol(plane * size_t(sy), mat::AIR);
    for (int y = 0; y < sy; ++y) {
        int src = y;
        if (off < 0 && y >= at) src = y - off;                          // skip -off rows at `at`
        if (off > 0 && y >= at) src = (y < at + off) ? at : y - off;    // repeat row `at`
        std::memcpy(vol.data() + size_t(y) * plane, t.volume.data() + size_t(src) * plane, plane);
    }
    const VoxMesh mesh = meshVolume(vol, t.sx, sy, t.sz, VOXEL_M);
    if (mesh.triCount() == 0) return false;
    Blas b = recordLooseBuild(mesh);
    if (!b.valid()) return false;
    const uint32_t tri = pool_.upload(ctx_, mesh.tri);
    if (tri == TriPool::kInvalid) return false;
    bf.blas[fi] = std::move(b);
    bf.tri[fi] = tri;
    bf.tris[fi] = mesh.tri.size();
    return true;
}

bool World::bounceNearestMushroom(const Vec3 &p) {
    long long bestKey = 0;
    int bestSlot = -1;
    float best = 1e30f;
    for (const auto &kv : chunks_) {
        const Chunk &c = kv.second;
        for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
            const DecorAt &q = c.decorAt[i];
            if (q.kind != 3 || !c.decorDesc[i].instanceMask) continue;
            const float dx = q.midX() - p.x, dz = q.midZ() - p.z, d2 = dx * dx + dz * dz;
            if (d2 < best) best = d2, bestKey = kv.first, bestSlot = int(i);
        }
    }
    if (bestSlot < 0) return false;
    {
        const Chunk &c = chunks_.at(bestKey);
        const int model = int(c.decorAt[size_t(bestSlot)].index);
        const ModelTemplate &t = templateFor(3, model);
        const BounceFrames &bf = bounceFramesFor(model);
        std::printf("[mush] bouncing the mushroom %.1f m away: model %d %dx%dx%d vol %zu stem %d amp %d%s\n",
                    std::sqrt(best), model, t.sx, t.sy, t.sz, t.volume.size(), bf.stemH, bf.amp,
                    damaged_.count({bestKey, bestSlot}) ? " DAMAGED" : "");
    }
    bounceMushroom(bestKey, bestSlot);
    return true;
}

void World::tickBounces() {
    if (bouncing_.empty()) return;
    const double now = bounceNowSec();
    bool built = false, changed = false;
    for (size_t i = 0; i < bouncing_.size();) {
        Bouncing &b = bouncing_[i];
        BounceFrames &bf = bounceFramesFor(b.model);
        const double t = now - b.t0;
        // PRESSED, THEN THROWN UP PAST REST, THEN SETTLING -- held
        // keyframes in fractions of the full press, each at least one
        // whole row: a smooth spring rounded to rows is a 60 ms blink on
        // a small mushroom whose press is one row
        const double s = t < 0.10 ? -1.0 : t < 0.18 ? -0.5 : t < 0.32 ? 0.6 : t < 0.44 ? -0.3 : 0.0;
        int want = 0;
        if (s != 0.0) {
            want = maxi(1, int(std::lround(std::fabs(s) * double(bf.amp))));
            want = mini(bf.amp, want) * (s < 0.0 ? -1 : 1);
        }
        // not meshed yet: one new frame a tick, the rest hold what shows
        if (want != 0 && !bf.tried[size_t(want + bf.amp)]) {
            if (!built) { built = true; buildBounceFrame(b.model, bf, want); }
            else want = b.shown;
        }
        if (want != 0 && !bf.blas[size_t(want + bf.amp)].valid()) want = 0;
        auto it = chunks_.find(b.chunk);
        const bool alive = it != chunks_.end() && size_t(b.slot) < it->second.decorDesc.size() &&
                           it->second.decorDesc[size_t(b.slot)].instanceMask &&
                           !damaged_.count({b.chunk, b.slot});
        if (alive && want != b.shown) {
            Chunk &c = it->second;
            const ModelTemplate &tm = templateFor(3, b.model);
            const size_t fi = size_t(want + bf.amp);
            c.decorDesc[size_t(b.slot)].accelerationStructure =
                want ? bf.blas[fi].as->getGpuAddress() : tm.blas.as->getGpuAddress();
            c.decorInfo[size_t(b.slot)].triOffset = want ? bf.tri[fi] : tm.triOffset;
            b.shown = want;
            changed = true;
            static const bool why = std::getenv("V2_MUSH_TEST") != nullptr;
            if (why)
                std::printf("[mush] model %d t %.3f s rows %+d (stem %d amp %d)\n", b.model, t, want,
                            bf.stemH, bf.amp);
        }
        if (!alive || (t >= kBounceAnimSec && b.shown == 0)) {
            bouncing_[i] = bouncing_.back();
            bouncing_.pop_back();
        } else {
            ++i;
        }
    }
    if (changed) rebuildTlas();   // the TLAS carries the structure
}

int World::scatterShownNear(const Vec3 &p, float radiusM) const {
    const float r2 = radiusM * radiusM;
    const float span = radiusM + 8.0f;
    const int x0 = floorDiv(int(std::floor((p.x - span) / VOXEL_M)), CHUNK_VOX);
    const int x1 = floorDiv(int(std::floor((p.x + span) / VOXEL_M)), CHUNK_VOX);
    const int z0 = floorDiv(int(std::floor((p.z - span) / VOXEL_M)), CHUNK_VOX);
    const int z1 = floorDiv(int(std::floor((p.z + span) / VOXEL_M)), CHUNK_VOX);
    int n = 0;
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            const auto it = chunks_.find(chunkKey(cx, cz));
            if (it == chunks_.end()) continue;
            const Chunk &c = it->second;
            for (size_t i = 0; i < c.decorAt.size() && i < c.decorDesc.size(); ++i) {
                const DecorAt &q = c.decorAt[i];
                if (q.kind != 2 && q.kind != 3 && q.kind != 4) continue;
                if (!c.decorDesc[i].instanceMask) continue;
                const float dx = q.midX() - p.x, dz = q.midZ() - p.z;
                if (dx * dx + dz * dz <= r2) {
                    ++n;
                    if (undermineLog)
                        std::printf("  [shown] kind %d in chunk (%d,%d) at mid (%.2f, %.2f) "
                                    "y %.2f, %.2f m from the hole\n",
                                    int(q.kind), cx, cz, double(q.midX()), double(q.midZ()),
                                    double(q.y), double(std::sqrt(dx * dx + dz * dz)));
                }
            }
        }
    return n;
}

size_t World::till(const Vec3 &p, float radiusM, double nowSec) {
    (void)nowSec;
    // THE STREAMED GROUND (user 2026-10-15: "the hoe is not working now"): its own edit layer -- ClipGround::till
    if (groundTill) return groundTill(p, maxi(1, int(std::ceil(radiusM / VOXEL_M))));
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
    return 0;
}

size_t World::plantAt(const Vec3 &p, float radiusM, bool keep) {
    if (groundPlant) return groundPlant(p, maxi(1, int(std::ceil(radiusM / VOXEL_M))), keep);   // ClipGround::plant
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
    return 0;
}

void World::tillRevert(double nowSec, std::vector<Vec3> *seedsBack) {
    (void)nowSec;
    if (groundTillRevert) return groundTillRevert(seedsBack);   // the streamed ground's own clock (ClipGround)
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
}

size_t World::mow(const Vec3 &p, float radiusM, std::vector<uint8_t> *spoil,
               int *spoilN, Vec3 *spoilAt,
               bool (*only)(uint8_t)) {
    (void)p, (void)radiusM, (void)spoil, (void)spoilN, (void)spoilAt, (void)only;
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
    return 0;
}

size_t World::dig(const Vec3 &p, int radiusVox, std::vector<uint8_t> *spoil,
               int *spoilN, Vec3 *spoilAt) {
    (void)spoil, (void)spoilN, (void)spoilAt;
    // THE STREAMED GROUND (the Kebler prototype, 2026-10-10): its own edit layer --
    // see ClipGround::dig. No spoil body yet: the voxels are taken, not thrown.
    // ...AND THE SOLVER IS TOLD (user 2026-10-18: "when using a pickaxe for the stone in the terrain, the chunks just
    // fall through. give them the exact same chunking mechanics as you have given everything else"): this returned
    // straight after the dig, so the PhysX ground patch kept the surface the bite had just taken (it is re-sampled
    // only when marked dirty) and every window over the spot kept its copy of the voxels -- the chunk, born where its
    // voxels were, was born UNDER that stale floor and pushed out through the bottom of it. The pick's 3-voxel bite
    // is deep enough for that every time; the hand's 2 mostly was not. A tree's or a rock's carve already does both
    // (carveStreamTree: thawAt world=true); the ground's dig now does the same.
    if (groundDig) {
        const size_t taken = groundDig(p, radiusVox);
        if (taken) {
            const int ci = int(std::floor(p.x / VOXEL_M)), cj = int(std::floor(p.z / VOXEL_M)), m = radiusVox + 2;
            markGroundDirty(ci - m, cj - m, ci + m + 1, cj + m + 1);   // (the patch samples every 4 voxels: a margin)
            thawAt(p, float(radiusVox) * VOXEL_M, /*world=*/true);
        }
        return taken;
    }
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
    return 0;
}

void World::dropTerrainHangers(int ci, int cj, int cy, int radiusVox, std::vector<uint8_t> *spoil,
                            int spoilN) {
    (void)ci, (void)cj, (void)cy, (void)radiusVox, (void)spoil, (void)spoilN;
    // THE SEAM (2026-10-09): no ground to work since the terrain went; a new store does this
}

void World::dropModelHangers(std::vector<uint8_t> &vol, int sx, int sy, int sz, int mx, int my,
                          int mz, std::vector<uint8_t> *spoil, int spoilN, int radiusVox) {
    const int r = kHangBoxModelVox;
    const int n = r * 2 + 1;
    const int i0 = mx - r, j0 = mz - r, y0 = my - r;
    hangHave_ = false;
    hangN_ = n;
    auto at = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz);
    };
    auto ix = [&](int a, int b, int c) {
        return size_t(a) + size_t(c) * size_t(n) + size_t(b) * size_t(n) * size_t(n);
    };
    hangSolid_.assign(size_t(n) * size_t(n) * size_t(n), 0);
    hangSeen_.assign(hangSolid_.size(), 0);
    size_t solid = 0;
    for (int b = 0; b < n; ++b)
        for (int c = 0; c < n; ++c)
            for (int a = 0; a < n; ++a) {
                const int x = i0 + a, y = y0 + b, z = j0 + c;
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                if (vol[at(x, y, z)] == mat::AIR) continue;
                hangSolid_[ix(a, b, c)] = 1;
                ++solid;
            }
    if (!solid) return;

    // ---- WHAT COUNTS AS SUPPORT, AND THE MODEL'S OWN FLOOR IS SOME -----
    //
    // The box wall stands in for "the rest of the model continues out
    // there, so this is still attached". That is right for a pine, whose
    // trunk leaves the box in every direction, and it is WRONG for a
    // mushroom or a pebble: a model smaller than the 39-voxel box never
    // touches the wall at all, so nothing seeds, every one of its voxels
    // comes back unsupported, and one tap turns the whole thing to AIR.
    // It does not fall, it does not break -- it DISAPPEARS.
    //
    // The tuning note on kHangBoxModelVox could not see this. It measured
    // "voxels left hanging per blow", and a model that vanishes entirely
    // leaves nothing hanging: it scores a perfect zero.
    //
    // So the model's own bottom layer -- y == 0 in model space, the part
    // actually resting on the ground -- seeds as well. For a small model
    // that is its real anchor and only the piece that was hit comes away.
    // For a big one it changes nothing, because the wall already seeded
    // everything the trunk touches.
    //
    // NOT a whole-model flood seeded only from the base, which is the
    // obvious "fix" and is a trap twice over: a pristine pine has foliage
    // that is not connected to its trunk in voxel space at all (see
    // ModelTemplate::bornLoose), so it would strip every needle on the
    // first blow -- and carveModel runs BEFORE fellTree, so it would also
    // delete a severed branch before fellTree could spawn a body for it.
    hangStack_.clear();
    for (int b = 0; b < n; ++b)
        for (int c = 0; c < n; ++c)
            for (int a = 0; a < n; ++a) {
                const bool onWall = !(a && b && c && a < n - 1 && b < n - 1 && c < n - 1);
                const bool onModelFloor = (y0 + b) == 0;
                if (!onWall && !onModelFloor) continue;
                const size_t q = ix(a, b, c);
                if (!hangSolid_[q] || hangSeen_[q]) continue;
                hangSeen_[q] = 1;
                hangStack_.push_back(int(q));
            }
    size_t reached = hangStack_.size();
    // -- 26-CONNECTED, AS THE MODELS ARE GROWN (user 2026-10-11: "when hitting a tree with an axe,
    //    nearby branches come off with the chunk. prevent that from happening") -------------------
    // This flood stepped through FACES only. pinegen (and plantgen's self-check) promise no more than
    // 26-connection -- a thin branch is a polyline of diagonal steps, its voxels touching by an edge or
    // a corner -- so every branch within the box of a blow read as cut loose and fell with the chunk,
    // still attached. Edges and corners hold now, as they do when the tree is grown.
    static const auto off = [] {
        std::array<std::array<int, 3>, 26> o{};
        int k = 0;
        for (int dz = -1; dz <= 1; ++dz)
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    if (dx || dy || dz) o[size_t(k++)] = {dx, dy, dz};
        return o;
    }();
    while (!hangStack_.empty()) {
        const int p = hangStack_.back();
        hangStack_.pop_back();
        const int a = p % n, c = (p / n) % n, b = p / (n * n);
        for (const auto &o : off) {
            const int x = a + o[0], y = b + o[1], z = c + o[2];
            if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
            const size_t q = ix(x, y, z);
            if (!hangSolid_[q] || hangSeen_[q]) continue;
            hangSeen_[q] = 1;
            ++reached;
            hangStack_.push_back(int(q));
        }
    }
    if (reached == solid) return;

    for (int b = 1; b < n - 1; ++b)
        for (int c = 1; c < n - 1; ++c)
            for (int a = 1; a < n - 1; ++a) {
                const size_t q = ix(a, b, c);
                if (!hangSolid_[q] || hangSeen_[q]) continue;
                const int x = i0 + a, y = y0 + b, z = j0 + c;
                uint8_t &v = vol[at(x, y, z)];
                // ---------------------------------------------------
                // IT FALLS. IT DOES NOT SIMPLY STOP EXISTING.
                //
                // The same bug the terrain had, in the model's own frame:
                // a chip this blow cut loose only became anything if it
                // happened to land inside the spoil cube -- the bite's own
                // radius -- and everything further out was set to AIR and
                // gone. THIS is the path a visible piece breaking off a
                // boulder takes; the terrain one frees a voxel or two per
                // blow and was never what was being reported.
                //
                // Collected in MODEL space, which is what spawnDebris
                // wants: the caller hands it the model's quarter turn and
                // the body is born wearing it, exactly as the spoil is.
                if (v != mat::AIR) {
                    if (hangVol_.size() != hangSolid_.size())
                        hangVol_.assign(hangSolid_.size(), mat::AIR);
                    else if (!hangHave_)
                        std::fill(hangVol_.begin(), hangVol_.end(), mat::AIR);
                    hangVol_[q] = v;
                    hangHave_ = true;
                }
                if (spoil && spoilN > 0) {
                    const int dx = x - mx + radiusVox, dy = y - my + radiusVox,
                              dz = z - mz + radiusVox;
                    if (dx >= 0 && dy >= 0 && dz >= 0 && dx < spoilN && dy < spoilN &&
                        dz < spoilN)
                        (*spoil)[size_t(dx) + size_t(dz) * size_t(spoilN) +
                                 size_t(dy) * size_t(spoilN) * size_t(spoilN)] = v;
                }
                v = mat::AIR;
            }
}

void World::prepareCarve(const Solid &so) {
    // A STREAMED TREE'S FIRST BLOW: its voxels grown again in the wind-up, on a worker
    if (so.ownerChunk == kStreamTreeOwner && streamTrees.handleOf) {
        const int h = streamTrees.handleOf(int(so.decorSlot));
        if (h < 0 || streamHurt_.count(h) || (streamPrepF_.valid() && streamPrepHandle_ == h)) return;
        // one at a time -- AND NEVER WAITED FOR HERE (user 2026-10-13: "sometimes right as I punch a rock ... the game
        // freezes"): a tall pine's regrow still running blocked the frame for hundreds of ms when the swing turned to
        // another tree or a rock. The wind-up asks again every quarter second, so a busy worker is simply asked later.
        if (streamPrepF_.valid()) {
            if (streamPrepF_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            streamPrepF_.get();
        }
        streamPrepHandle_ = h;
        streamPrep_ = StreamHurt{};
        streamPrepF_ = std::async(std::launch::async, [this, h] {
            if (!buildStreamHurt(h, &streamPrep_)) streamPrep_.base = -1;
        });
        return;
    }
    if (so.decorSlot < 0 || so.modelKind < 0) return;
    if (fell_.prepF_.valid()) {
        if (fell_.prepF_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        fell_.prepF_.get();
    }
    const ModelTemplate &t = templateFor(so.modelKind, so.modelIndex);
    if (t.volume.size() <= kSparseMinVox) return;
    const std::pair<long long, int> key{so.ownerChunk, int(so.decorSlot)};
    const bool needCopy = damaged_.find(key) == damaged_.end() &&
                          !(fell_.prepKey_ == key && fell_.prepCopy_.size() == t.volume.size());
    const bool needIx = !t.solidIxBuilt || (t.solidIx && !t.sevGraph);
    // ...AND THE FELL'S TWO SCRATCH VOLUMES, allocated and zeroed here: a
    // fresh 33 MB buffer is ~10 ms of page faults, and the frame the tree
    // comes loose was paying for two of them.
    const bool needScratch = !(fell_.fallZero_ && fell_.fallVol_.size() == t.volume.size()) ||
                             !(fell_.stumpZero_ && fell_.stumpVol_.size() == t.volume.size());
    if (!needCopy && !needIx && !needScratch) return;
    if (needCopy) {
        fell_.prepKey_ = key;
        fell_.prepCopy_.clear();
    }
    const ModelTemplate *tp = &t;
    std::vector<uint8_t> *dst = needCopy ? &fell_.prepCopy_ : nullptr;
    // prepF_ is joined before anything touches these two -- see joinPrep.
    std::vector<uint8_t> *fv = needScratch ? &fell_.fallVol_ : nullptr;
    std::vector<uint8_t> *sv = needScratch ? &fell_.stumpVol_ : nullptr;
    if (needScratch) fell_.fallZero_ = fell_.stumpZero_ = true;   // true once the job is joined
    fell_.prepF_ = std::async(std::launch::async, [tp, dst, fv, sv] {
        if (dst) *dst = tp->volume;
        if (fv) fv->assign(tp->volume.size(), mat::AIR);
        if (sv) sv->assign(tp->volume.size(), mat::AIR);
        severGraphOf(*tp);   // and solidIndexOf under it
    });
}

bool World::carveModel(const Solid &so, const Vec3 &eye, const Vec3 &dir, float reach,
                    int radiusVox, std::vector<uint8_t> *spoil,
                    int *spoilN, Vec3 *spoilAt,
                    float *spoilYaw) {
    // THE STREAMED WOOD'S TREES (2026-10-11) -- see kStreamTreeOwner
    if (so.ownerChunk == kStreamTreeOwner)
        return carveStreamTree(so, eye, dir, reach, radiusVox, spoil, spoilN, spoilAt, spoilYaw);
    (void)so, (void)eye, (void)dir, (void)reach, (void)radiusVox, (void)spoil, (void)spoilN, (void)spoilAt, (void)spoilYaw;
    // THE SEAM (2026-10-09): no chunk decor since the terrain went
    return false;
}

// -- THE STREAMED WOOD'S TREES (see kStreamTreeOwner) ------------------------------------------------
bool World::buildStreamHurt(int handle, StreamHurt *out) {
    if (!streamTrees.kindOf || !streamTrees.baseModel || !streamTrees.regen) return false;
    const int kind = streamTrees.kindOf(handle), base = streamTrees.baseModel(kind);
    if (kind < 0 || base < 0 || base >= int(flyers_.size())) return false;
    VoxModel vm;
    if (!streamTrees.regen(kind, &vm)) return false;
    out->a = toWorldWhole(vm);
    const HeldModel &bm = flyers_[size_t(base)];
    if (out->a.sx != bm.sx || out->a.sy != bm.sy || out->a.sz != bm.sz || bm.ids.size() < 256) return false;   // not the tree that was drawn
    // ...in the drawn model's own ids, so the copy means what the drawing does
    for (uint8_t &v : out->a.a) v = v == 0 ? uint8_t(mat::AIR) : bm.ids[v];
    out->base = base, out->kind = kind, out->model = -1;
    return true;
}

// called on the main thread when a regrown copy is adopted: the kind's pristine template, once
static void keepStreamTemplate(std::unordered_map<int, ModelTemplate> &m, const World::StreamHurt &h, uint32_t matBase) {
    if (h.kind < 0 || m.count(h.kind)) return;
    ModelTemplate t;
    t.sx = h.a.sx, t.sy = h.a.sy, t.sz = h.a.sz;
    t.volume = h.a.a;
    t.matBase = matBase;
    m.emplace(h.kind, std::move(t));
}

World::StreamHurt *World::streamHurtFor(int handle) {
    auto it = streamHurt_.find(handle);
    if (it != streamHurt_.end()) return &it->second;
    // the wind-up's regrow, if it was this tree (prepareCarve)
    if (streamPrepF_.valid() && streamPrepHandle_ == handle) {
        streamPrepF_.get();
        streamPrepHandle_ = -1;
        if (streamPrep_.base >= 0) {
            keepStreamTemplate(streamTemplates_, streamPrep_, flyers_[size_t(streamPrep_.base)].matBase);
            return &(streamHurt_[handle] = std::move(streamPrep_));
        }
    }
    StreamHurt h;
    if (!buildStreamHurt(handle, &h)) return nullptr;
    keepStreamTemplate(streamTemplates_, h, flyers_[size_t(h.base)].matBase);
    return &(streamHurt_[handle] = std::move(h));
}

void World::decorateStreamSolid(Solid &so) {
    if (so.ownerChunk != kStreamTreeOwner || !streamTrees.findHandle) return;
    const int h = streamTrees.findHandle(int(so.decorSlot));
    const auto it = h >= 0 ? streamHurt_.find(h) : streamHurt_.end();
    // ON JOLT A TREE THAT IS GONE IS NOT A TRUNK (user 2026-11-26, a picture of chunks standing in the air where a stump
    // was cut out): a worked tree (it has a handle) whose voxels have been let go -- its stump cut through -- read here as
    // UNTOUCHED, and appendStreamTreeBoxes stood its trunk column back up, half the tree's height, invisible; the pieces
    // landed on it and lay there in the air. Nothing of it is left to hold anything. (A plain constant-initialised
    // static -- blink takes it live; earth.bat's PhysX unchanged)
    static int joltOn = -1;
    if (joltOn < 0) {
        const char *e = std::getenv("V2_JOLT");
        joltOn = (e && std::atoi(e) != 0) ? 1 : 0;
    }
    if (it == streamHurt_.end() && h >= 0 && joltOn == 1 && !so.standable && false) {   // (OFF: it took every tree from the axe)
        so.hx = so.hz = 0.0f;   // (appendStreamTreeBoxes: no column)
        so.top = so.baseY;
        return;
    }
    if (it == streamHurt_.end()) {
        // AN UNTOUCHED BOULDER IS ITS OWN VOXELS TOO (user 2026-10-13: "when hitting a rock with the hand ... the
        // chunks just fall through. when they should have hitboxes in relation to each other"): a rock is small, so
        // its kind's pristine voxels are kept once (regrown as buildStreamHurt does) and a chip, a log or a corpse
        // lands on the stone itself -- not on a box round it. A tree is too big for this: its trunk column stands in.
        if (so.standable) pristineStreamSolid(so);
        return;
    }
    so.vol = it->second.a.a.data();
    so.msx = int16_t(it->second.a.sx), so.msz = int16_t(it->second.a.sz), so.vsy = int16_t(it->second.a.sy);
    // A FELLED TREE'S STUMP holds nothing above its top row: the rows over it are air, and a window
    // over the falling top walked all of them (appendStreamTreeBoxes -- 7 ms of the fell's frame)
    if (it->second.stumpTop >= 0) so.vsy = int16_t(mini(it->second.a.sy, it->second.stumpTop + 1));
}

// (the boulders' since 2026-10-13; the bushes' and mushrooms' since 2026-10-19 -- every kind kept once, all small)
void World::pristineStreamSolid(Solid &so) {
    {
        if (so.ownerChunk != kStreamTreeOwner || !streamTrees.regen || !streamTrees.baseModel) return;
        const int kind = int(so.modelIndex);
        auto pr = streamRockPristine_.find(kind);
        if (pr == streamRockPristine_.end()) {
            VoxAsset a;
            const int base = streamTrees.baseModel(kind);
            VoxModel vm;
            if (base >= 0 && base < int(flyers_.size()) && streamTrees.regen(kind, &vm)) {
                a = toWorldWhole(vm);
                const HeldModel &bm = flyers_[size_t(base)];
                if (a.sx == bm.sx && a.sy == bm.sy && a.sz == bm.sz && bm.ids.size() >= 256)
                    for (uint8_t &v : a.a) v = v == 0 ? uint8_t(mat::AIR) : bm.ids[v];
                else
                    a = VoxAsset{};   // not the stone that was drawn: none (remembered, so not asked again)
            }
            pr = streamRockPristine_.emplace(kind, std::move(a)).first;
        }
        if (pr->second.a.empty()) return;
        so.vol = pr->second.a.data();
        so.msx = int16_t(pr->second.sx), so.msz = int16_t(pr->second.sz), so.vsy = int16_t(pr->second.sy);
    }
}

void World::decorateSwingTree(Solid &so) {
    if (so.ownerChunk != kStreamTreeOwner || so.standable || so.toolOnly || so.vol) return;
    decorateStreamSolid(so);   // a worked one: its own carved copy
    if (so.vol || !streamTrees.regen || !streamTrees.baseModel) return;
    const int kind = int(so.modelIndex);
    auto pr = streamTreePristine_.find(kind);
    if (pr == streamTreePristine_.end()) {
        VoxAsset a;
        const int base = streamTrees.baseModel(kind);
        VoxModel vm;
        if (base >= 0 && base < int(flyers_.size()) && streamTrees.regen(kind, &vm)) {
            a = toWorldWhole(vm);
            const HeldModel &bm = flyers_[size_t(base)];
            if (a.sx == bm.sx && a.sy == bm.sy && a.sz == bm.sz && bm.ids.size() >= 256)
                for (uint8_t &v : a.a) v = v == 0 ? uint8_t(mat::AIR) : bm.ids[v];
            else
                a = VoxAsset{};   // not the tree that was drawn: the column stands in (remembered)
        }
        pr = streamTreePristine_.emplace(kind, std::move(a)).first;
    }
    if (pr->second.a.empty()) return;
    so.vol = pr->second.a.data();
    so.msx = int16_t(pr->second.sx), so.msz = int16_t(pr->second.sz), so.vsy = int16_t(pr->second.sy);
}

uint32_t World::streamTreeMatBase(const Solid &so) const {
    if (so.ownerChunk != kStreamTreeOwner || !streamTrees.baseModel) return 0u;
    const int kind = int(so.modelIndex), base = streamTrees.baseModel(kind);
    return base >= 0 && base < int(flyers_.size()) ? flyers_[size_t(base)].matBase : 0u;
}

// v1.6's carveModel (32473a32), over the tree's own copy: the same march the swing made, a ball
// of kDigRadiusVox out, what it cut loose dropped, the spoil in the removed voxels' own ids; then
// the tree's own model re-meshed in place and its slot pointed at it
// THE MESHER, OFF THE FRAME: the same mesher the drawn model came from (meshAsset), over ids already
// resolved, on a copy of the volume as it is now -- a blow while one is out asks for another after it
bool World::streamHurtRemoved(int h, std::vector<uint32_t> *out) {
    const auto it = streamHurt_.find(h);
    if (it == streamHurt_.end() || !out) return false;
    const auto c = streamRemoved_.find(h);
    if (c != streamRemoved_.end() && !streamRemovedStale_.count(h)) {
        *out = c->second;
        return true;
    }
    const auto t = streamTemplates_.find(it->second.kind);
    const VoxAsset &a = it->second.a;
    if (t == streamTemplates_.end() || t->second.volume.size() != a.a.size()) return false;
    std::vector<uint32_t> rem;
    const std::vector<uint8_t> &p = t->second.volume;
    for (size_t q = 0; q < p.size(); ++q)
        if (p[q] != mat::AIR && a.a[q] == mat::AIR) rem.push_back(uint32_t(q));
    streamRemovedStale_.erase(h);
    *out = streamRemoved_[h] = std::move(rem);
    return true;
}

bool World::restoreStreamHurt(int h, const std::vector<uint32_t> &removed) {
    StreamHurt *d = streamHurtFor(h);
    if (!d) return false;
    for (const uint32_t q : removed)
        if (q < d->a.a.size()) d->a.a[q] = mat::AIR;
    startStreamMesh(h, *d);
    return true;
}

void World::startStreamMesh(int handle, StreamHurt &d) {
    streamRemovedStale_.insert(handle);   // (its saved cut is redone at the next save -- streamHurtRemoved)
    // ...A BOULDER'S NEW COLUMN TOPS GO WITH IT (see streamTrees.setColTop): a scan of its own voxels, a boulder's
    // few tens of thousands -- a tree's millions are not walked on and are not asked
    if (streamTrees.setColTop && streamTrees.isRockKind && streamTrees.isRockKind(d.kind)) {
        const int sx = d.a.sx, sy = d.a.sy, sz = d.a.sz;
        std::vector<int16_t> tops(size_t(sx) * size_t(sz), 0);
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x)
                for (int y = sy - 1; y >= 0; --y)
                    if (d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] != mat::AIR) {
                        tops[size_t(x) + size_t(z) * size_t(sx)] = int16_t(y + 1);
                        break;
                    }
        streamTrees.setColTop(handle, std::move(tops));
    }
    if (d.meshF.valid()) {
        d.remeshAgain = true;
        return;
    }
    d.remeshAgain = false;
    static const std::vector<uint8_t> kIdentity = [] {
        std::vector<uint8_t> v(256);
        for (int i = 0; i < 256; ++i) v[size_t(i)] = uint8_t(i);
        v[0] = mat::AIR;
        return v;
    }();
    d.meshF = std::async(std::launch::async, [a = d.a]() { return meshAsset(a, kIdentity, VOXEL_M); });
    // A BITTEN PLANT KEEPS SWAYING (user 2026-10-19: "when I hit a bush, it immediatly freezes up and stops waving"; then
    // "fix the trees too"): the carved copy cut on its kind's own kit boxes -- each piece the carved voxels inside that
    // piece's box, the base the rest -- meshed beside it, so the slot keeps its kit (TreeStream::setTreeModel swaps the
    // parts in place) and the sway carries on. Only the parts whose voxels changed since the last kit are meshed.
    if (!d.kitAsked) {
        d.kitAsked = true;
        if (!streamTrees.plantKit || !streamTrees.plantKit(d.kind, &d.kitSrc)) d.kitSrc.clear();
        if (d.kitSrc.size() >= 2 && (!streamTrees.plantKitRule || !streamTrees.plantKitRule(d.kind, d.kitRule)))
            d.kitRule[2] = -1.0f;
        if (d.kitSrc.size() >= 2) {
            d.kitModel.resize(d.kitSrc.size());
            d.kitOwn.assign(d.kitSrc.size(), 0);
            for (size_t i = 0; i < d.kitSrc.size(); ++i) d.kitModel[i] = d.kitSrc[i][0];   // the kind's, until a bite reaches it
            const auto t = streamTemplates_.find(d.kind);   // the pristine voxels (keepStreamTemplate), to compare with
            if (t != streamTemplates_.end() && t->second.sx == d.a.sx && t->second.sy == d.a.sy && t->second.sz == d.a.sz) {
                d.kitPrev.sx = t->second.sx, d.kitPrev.sy = t->second.sy, d.kitPrev.sz = t->second.sz;
                d.kitPrev.a = t->second.volume;
            }
        }
    }
    if (d.kitSrc.size() >= 2) {
        std::vector<std::array<int, 6>> box;   // ox, oh, oz, sx, sy, sz -- the base's is the whole model
        for (const auto &k : d.kitSrc) {
            const bool ok = k[0] >= 0 && k[0] < int(flyers_.size());
            box.push_back({k[1], k[2], k[3], ok ? flyers_[size_t(k[0])].sx : 0, ok ? flyers_[size_t(k[0])].sy : 0,
                           ok ? flyers_[size_t(k[0])].sz : 0});
        }
        VoxAsset prev = std::move(d.kitPrev);
        d.kitPrev = d.a;   // (the next kit compares with this one)
        const std::array<float, 4> rule = {d.kitRule[0], d.kitRule[1], d.kitRule[2], d.kitRule[3]};
        d.kitF = std::async(std::launch::async, [a = d.a, prev = std::move(prev), box, rule]() {
            const int sx = a.sx, sy = a.sy, sz = a.sz;
            // THE BASE'S OWN VOXELS STAY IN THE BASE, whatever box they sit in -- cutKit's rule (KitCut::rule, .vox axes:
            // its y is this model's z, its z this model's height). The trunk core runs up through the crown pieces' boxes;
            // cut on the boxes alone, a re-meshed base lost it there while the untouched piece never had it -- the trunk
            // gone in flat-edged blocks (user 2026-10-19: "when hitting a tree with fist, the tree dissapears partly")
            const bool hasRule = rule[2] >= 0.0f;
            auto baseKeeps = [&](int x, int y, int z) {
                if (!hasRule) return false;
                const float dx = float(x) - rule[0], dy = float(z) - rule[1];
                return float(y) < rule[2] || (rule[3] > 0.0f && dx * dx + dy * dy <= rule[3] * rule[3]);
            };
            auto at = [&](int x, int y, int z) { return size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz); };
            auto inBox = [&](size_t i, int x, int y, int z) {
                const auto &b = box[i];
                return x >= b[0] && x < b[0] + b[3] && y >= b[1] && y < b[1] + b[4] && z >= b[2] && z < b[2] + b[5];
            };
            std::vector<World::StreamHurt::KitMesh> out(box.size());
            // WHICH PARTS CHANGED: the voxels that differ from the last kit's, each told to the piece box holding it
            // (or the base); no last kit to compare with -- every part
            const bool known = prev.sx == sx && prev.sy == sy && prev.sz == sz && prev.a.size() == a.a.size();
            if (!known) {
                for (World::StreamHurt::KitMesh &o : out) o.changed = true;
            } else {
                for (int y = 0; y < sy; ++y)
                    for (int z = 0; z < sz; ++z)
                        for (int x = 0; x < sx; ++x) {
                            const size_t i = at(x, y, z);
                            if (a.a[i] == prev.a[i]) continue;
                            size_t owner = 0;
                            for (size_t p = 1; p < box.size() && !owner && !baseKeeps(x, y, z); ++p)
                                if (inBox(p, x, y, z)) owner = p;
                            out[owner].changed = true;
                        }
            }
            VoxAsset base;
            if (out[0].changed) base = a;
            for (size_t i = 1; i < box.size(); ++i) {
                const auto &b = box[i];
                if (b[3] <= 0 || b[4] <= 0 || b[5] <= 0) continue;
                if (!out[i].changed && !out[0].changed) continue;
                VoxAsset p;
                p.sx = b[3], p.sy = b[4], p.sz = b[5];
                p.a.assign(size_t(p.sx) * size_t(p.sy) * size_t(p.sz), mat::AIR);
                for (int y = 0; y < p.sy; ++y)
                    for (int z = 0; z < p.sz; ++z)
                        for (int x = 0; x < p.sx; ++x) {
                            const int wx = b[0] + x, wy = b[1] + y, wz = b[2] + z;
                            if (wx < 0 || wy < 0 || wz < 0 || wx >= sx || wy >= sy || wz >= sz) continue;
                            if (baseKeeps(wx, wy, wz)) continue;   // (the base's -- see above)
                            const size_t wi = at(wx, wy, wz);
                            p.a[size_t(x) + size_t(z) * size_t(p.sx) + size_t(y) * size_t(p.sx) * size_t(p.sz)] = a.a[wi];
                            if (out[0].changed) base.a[wi] = mat::AIR;   // (the crown's cells do not overlap -- cutKit)
                        }
                if (out[i].changed) out[i].mesh = meshAsset(p, kIdentity, VOXEL_M);
            }
            if (out[0].changed) out[0].mesh = meshAsset(base, kIdentity, VOXEL_M);
            // (V2_HIT_TIMING: the base's voxels standing inside piece boxes -- what the box-only cut used to lose)
            if (World::hitTiming() && hasRule) {
                size_t kept = 0;
                for (int y = 0; y < sy; ++y)
                    for (int z = 0; z < sz; ++z)
                        for (int x = 0; x < sx; ++x) {
                            if (a.a[at(x, y, z)] == mat::AIR || !baseKeeps(x, y, z)) continue;
                            for (size_t q = 1; q < box.size(); ++q)
                                if (inBox(q, x, y, z)) { ++kept; break; }
                        }
                std::printf("  kit      cut on the base's rule: %zu trunk voxel(s) inside piece boxes kept in the base%c", kept, 10);
            }
            return out;
        });
    }
}

void World::pumpStreamMeshes() {
    for (auto &kv : streamHurt_) {
        StreamHurt &d = kv.second;
        if (!d.meshF.valid() || d.meshF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        // (a plant's kit lands WITH it: the slot swaps to the carved copy and opens as its kit on the same frame)
        if (d.kitF.valid() && d.kitF.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        if (d.kitF.valid()) {
            const auto kT0 = std::chrono::steady_clock::now();
            int kitMeshed = 0;
            const std::vector<World::StreamHurt::KitMesh> km = d.kitF.get();
            for (size_t i = 0; i < km.size() && i < d.kitModel.size(); ++i) {
                if (!km[i].changed) continue;   // untouched: the kind's model, or the mesh it already has
                const auto &src = d.kitSrc[i];
                if (km[i].mesh.triCount() == 0) {   // carved to nothing: not drawn
                    d.kitModel[i] = -1, d.kitOwn[i] = 0;
                    continue;
                }
                if (!d.kitOwn[i] || d.kitModel[i] < 0) {
                    const HeldModel &sm = flyers_[size_t(src[0])];
                    d.kitModel[i] = cloneFlyerMesh(d.base, km[i].mesh, sm.sx, sm.sy, sm.sz);
                    d.kitOwn[i] = d.kitModel[i] >= 0 ? 1 : 0;
                } else {
                    replaceFlyerMesh(d.kitModel[i], km[i].mesh);
                }
                ++kitMeshed;
            }
            if (streamTrees.setKit) streamTrees.setKit(kv.first, d.kitModel);
            if (hitTiming())
                std::printf("  kit      handle %d: %d of %zu parts meshed again, adopted in %.2f ms%c", kv.first, kitMeshed, km.size(),
                            msSince(kT0), 10);
        }
        const VoxMesh mesh = d.meshF.get();
        if (mesh.triCount() > 0) {
            if (d.model < 0)
                d.model = cloneFlyerMesh(d.base, mesh, d.a.sx, d.a.sy, d.a.sz);
            else
                replaceFlyerMesh(d.model, mesh);
            if (d.model >= 0 && streamTrees.setModel) streamTrees.setModel(kv.first, d.model);
            rebuildTlas();
        } else if (streamTrees.felled) {
            streamTrees.felled(kv.first);   // nothing left of it
        }
        if (d.remeshAgain) startStreamMesh(kv.first, d);
    }
}

bool World::carveStreamTree(const Solid &so, const Vec3 &eye, const Vec3 &dir, float reach, int radiusVox,
                            std::vector<uint8_t> *spoil, int *spoilN, Vec3 *spoilAt, float *spoilYaw) {
    if (!streamTrees.handleOf) return false;
    const int handle = streamTrees.handleOf(int(so.decorSlot));
    if (handle < 0) return false;
    if (fellPending(handle)) return false;   // coming down: its voxels are the fell worker's (computeStreamFell)
    const auto hT0 = std::chrono::steady_clock::now();
    StreamHurt *dp = streamHurtFor(handle);
    if (!dp) return false;
    StreamHurt &d = *dp;
    const double hCopy = msSince(hT0);
    const int sx = d.a.sx, sy = d.a.sy, sz = d.a.sz;

    // WALK THE RAY UNTIL IT MEETS THE WOOD -- the SAME walk the swing made, over the same voxels
    Solid probe = so;
    probe.vol = d.a.a.data();
    probe.msx = int16_t(sx), probe.msz = int16_t(sz), probe.vsy = int16_t(sy);
    int mx = 0, my = 0, mz = 0;
    bool found = false;
    {
        float th = 0.0f;
        int hv[3] = {0, 0, 0};
        if (rayModelVoxels(probe, eye, dir, maxf(0.0f, reach), VOXEL_M, &th, hv)) mx = hv[0], my = hv[1], mz = hv[2], found = true;
    }
    // EVERY BLOW TAKES SOMETHING (v1.6): the reach lifted -- the trunk's collider is a cylinder and
    // the disagreement is its fault, not the player's
    if (!found) {
        const float farM = reach + float(sx + sy + sz) * VOXEL_M;
        float th = 0.0f;
        int hv[3] = {0, 0, 0};
        if (rayModelVoxels(probe, eye, dir, farM, VOXEL_M, &th, hv)) mx = hv[0], my = hv[1], mz = hv[2], found = true;
    }
    if (!found) {
        // ...and failing that, the nearest wood to the trunk's axis at the height of the eye
        float px = 0.0f, pz = 0.0f;
        solidModelSpace(so, so.cx, so.cz, &px, &pz);
        const int cx = std::clamp(int(std::floor(px / VOXEL_M)), 0, sx - 1), cz = std::clamp(int(std::floor(pz / VOXEL_M)), 0, sz - 1);
        const int cy = std::clamp(int(std::floor((eye.y - so.baseY) / VOXEL_M)), 0, sy - 1);
        for (int r = 0; r <= 6 && !found; ++r)
            for (int dy = -r; dy <= r && !found; ++dy)
                for (int dz = -r; dz <= r && !found; ++dz)
                    for (int dx = -r; dx <= r && !found; ++dx) {
                        const int x = cx + dx, y = cy + dy, z = cz + dz;
                        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                        if (d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)] == mat::AIR) continue;
                        mx = x, my = y, mz = z, found = true;
                    }
    }
    if (!found) return false;

    // WHAT CAME OUT, AS VOXELS -- the removed voxels' own ids, in the (2r+1) cube meshVolume reads
    const int sn = radiusVox * 2 + 1;
    if (spoil && spoilN) {
        *spoilN = sn;
        spoil->assign(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
    }
    const int r2 = radiusVox * radiusVox;
    size_t removed = 0;
    // A NOTCH, NOT A BALL (user 2026-11-28, physics.bat's fresh Jolt trees: "add the notch"). A sphere a bite, bite after
    // bite at one height, saws a level slot -- and a tree cut through on a level slot stands balanced on its stump (the
    // fresh trees' --fell-test: 59.5 t, 0.0 degrees for 25 s). A feller's face notch is a WEDGE: a flat floor and a roof
    // that slopes down 45 degrees into the trunk. So each bite takes that wedge along the swing (its horizontal part, in
    // the model's own axes): across, as wide as the ball was; along, from the face in; up, from the floor (radiusVox under
    // the hit) to a roof that falls one voxel for each voxel in. Chopped through, the butt bears only on the stump's far
    // edge with its weight past it -- and tips into the notch, on gravity alone. (V2_JOLT_TREES_FRESH=1 only)
    // (OFF -- user 2026-11-28: "I also want you to restore the axe chunking mechanics... you seem to be creating a notch. I dont
    //  want that": the ball again, everywhere. V2_AXE_NOTCH=1 keeps the wedge for a comparison)
    static const bool kNotch = std::getenv("V2_AXE_NOTCH") && std::atoi(std::getenv("V2_AXE_NOTCH")) == 1;
    float nax = 0.0f, naz = 0.0f;   // (the swing, horizontal, in model voxels' axes -- 0,0: no notch, the ball)
    if (kNotch) {
        float p0x = 0.0f, p0z = 0.0f, p1x = 0.0f, p1z = 0.0f;
        solidModelSpace(so, eye.x, eye.z, &p0x, &p0z);
        solidModelSpace(so, eye.x + dir.x, eye.z + dir.z, &p1x, &p1z);
        const float hx = p1x - p0x, hz = p1z - p0z, hl = std::sqrt(hx * hx + hz * hz);
        if (hl > 1e-3f) nax = hx / hl, naz = hz / hl;
    }
    // (...ACROSS THE TRUNK'S WIDTH, NOT THE BALL'S (the cut map, 11-28: 7-voxel bites cut a channel through a 17-voxel
    //  trunk -- gaps all round, the butt perched on scattered points): a face notch spans the trunk, so the wedge reaches
    //  twice the bite's radius to each side. The chip that flies out stays the ball's size (the spoil cube)
    const int span = (nax != 0.0f || naz != 0.0f) ? radiusVox * 2 : radiusVox;
    for (int dy = -radiusVox; dy <= radiusVox; ++dy)
        for (int dz = -span; dz <= span; ++dz)
            for (int dx = -span; dx <= span; ++dx) {
                if (nax != 0.0f || naz != 0.0f) {
                    const float along = float(dx) * nax + float(dz) * naz;    // (into the trunk, + away from you)
                    const float across = float(dx) * -naz + float(dz) * nax;  // (sideways)
                    if (std::fabs(across) > float(span) + 0.5f || along < -float(radiusVox) - 0.5f || along > float(radiusVox) + 0.5f) continue;
                    // (the roof: radiusVox over the hit at the face, down to the floor at radiusVox in -- 45 degrees)
                    if (float(dy) > -along + 0.5f) continue;
                } else if (dx * dx + dy * dy + dz * dz > r2) {
                    continue;
                }
                const int x = mx + dx, y = my + dy, z = mz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) continue;
                uint8_t &v = d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)];
                if (v == mat::AIR) continue;
                if (spoil && spoilN && std::abs(dx) <= radiusVox && std::abs(dz) <= radiusVox)
                    (*spoil)[size_t(dx + radiusVox) + size_t(dz + radiusVox) * size_t(sn) + size_t(dy + radiusVox) * size_t(sn) * size_t(sn)] = v;
                v = mat::AIR;
                ++removed;
            }
    if (removed == 0) return false;

    // ...AND NOTHING THE BITE CUT LOOSE IS LEFT IN THE AIR EITHER
    const auto hT1 = std::chrono::steady_clock::now();
    dropModelHangers(d.a.a, sx, sy, sz, mx, my, mz, spoil, spoil && spoilN ? *spoilN : 0, radiusVox);
    const double hHang = msSince(hT1);

    // WHERE THE BITE LANDED, in world metres, and the turn the piece is born wearing
    if (spoilYaw) *spoilYaw = float(so.yaw & 3) * 1.57079633f;
    const float pmx = (float(mx) + 0.5f) * VOXEL_M, pmz = (float(mz) + 0.5f) * VOXEL_M;
    float wx = 0.0f, wz = 0.0f;
    solidWorldSpace(so, pmx, pmz, &wx, &wz);
    const Vec3 at{wx, so.baseY + (float(my) + 0.5f) * VOXEL_M, wz};
    if (spoilAt) *spoilAt = at;
    if (hangHave_) {
        hangAt_ = at;
        hangYaw_ = float(so.yaw & 3) * 1.57079633f;
    }
    // ...AND EVERY WINDOW OVER THE BITE IS STALE NOW (user 2026-10-13: "the chunking mechanics should be consistent
    // across the entire game"): the level's carve says so (carveLevelToBody), this did not -- so the last blow's chip
    // still stood on the wood or stone this blow took out, and THIS blow's chip was born inside that copy and shoved
    // into the real stone (/chiptest: 17 of 23 voxels in the rock). Re-cut from the world as it is now (applyThaws).
    thawAt(at, float(hangHave_ ? kHangBoxModelVox : radiusVox) * VOXEL_M, /*world=*/true);

    // ---- THE TREE'S OWN MODEL, RE-MESHED ON A WORKER (see StreamHurt::meshF) ------------------------
    const auto hT3 = std::chrono::steady_clock::now();
    startStreamMesh(handle, d);
    const double hMesh = msSince(hT3);
    if (hitTiming())
        std::printf("  hit      streamed tree %d (kind %d) %d x %d x %d: regrow/copy %.1f  hangers %.1f  mesh+blas %.1f ms%c",
                    handle, d.kind, sx, sy, sz, hCopy, hHang, hMesh, 10);
    return true;
}

int World::sawStreamSolid(const Solid &so, int y0, int y1, int radiusVox) {
    if (so.ownerChunk != kStreamTreeOwner || !streamTrees.handleOf) return 0;
    const int handle = streamTrees.handleOf(int(so.decorSlot));
    if (handle < 0 || fellPending(handle)) return 0;
    StreamHurt *dp = streamHurtFor(handle);
    if (!dp) return 0;
    StreamHurt &d = *dp;
    const int sx = d.a.sx, sy = d.a.sy, sz = d.a.sz;
    int n = 0;
    // (a trunk cut: the disc goes round the BOLE as it is in the first row -- its wood's middle within 1.5 m of the
    //  model's -- not the model's own middle, which a lean or a wide crown puts off it)
    float mcx = 0.5f * float(sx), mcz = 0.5f * float(sz);
    if (radiusVox >= 0 && y0 >= 0 && y0 < sy) {
        double ax = 0.0, az = 0.0;
        int an = 0;
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                const uint8_t m = d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y0) * size_t(sx) * size_t(sz)];
                const float ddx = float(x) + 0.5f - 0.5f * float(sx), ddz = float(z) + 0.5f - 0.5f * float(sz);
                if (m == mat::AIR || palette.isFoliage(m) || ddx * ddx + ddz * ddz > 225.0f) continue;
                ax += x + 0.5, az += z + 0.5, ++an;
            }
        if (an > 0) mcx = float(ax / an), mcz = float(az / an);
        std::printf("  saw      bole: %d wood voxels in row %d, its middle (%.1f, %.1f) of the model's (%.1f, %.1f)%c", an, y0, double(mcx),
                    double(mcz), 0.5 * sx, 0.5 * sz, 10);
    }
    for (int y = std::max(0, y0); y <= std::min(sy - 1, y1); ++y)
        for (int z = 0; z < sz; ++z)
            for (int x = 0; x < sx; ++x) {
                if (radiusVox == -2 && palette.isFoliage(d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)]))
                    continue;   // (-2: every bit of WOOD in the rows, the leaves left -- a clean cut through bole and boughs)
                if (radiusVox >= 0) {   // (the trunk only: a disc round the model's middle column)
                    const float ddx = float(x) + 0.5f - mcx, ddz = float(z) + 0.5f - mcz;
                    if (ddx * ddx + ddz * ddz > float(radiusVox * radiusVox)) continue;
                }
                uint8_t &v = d.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)];
                if (v != mat::AIR) v = mat::AIR, ++n;
            }
    if (n == 0) return 0;
    startStreamMesh(handle, d);
    float wx = 0.0f, wz = 0.0f;
    solidWorldSpace(so, 0.5f * float(sx) * VOXEL_M, 0.5f * float(sz) * VOXEL_M, &wx, &wz);
    thawAt(Vec3{wx, so.baseY + 0.5f * float(y0 + y1 + 1) * VOXEL_M, wz}, 0.5f * float(std::max(sx, sz)) * VOXEL_M, /*world=*/true);
    return n;
}

void World::seatLevelOnItsFoundation() {
    if (levelVol_.empty()) return;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    long long filled = 0;
    int columns = 0;
    for (int z = 0; z < SZ; ++z)
        for (int x = 0; x < SX; ++x) {
            if (levelVol_[idx(x, 0, z)] == mat::AIR) continue;   // no foundation here
            // The top of the solid run that starts at the foundation.
            int top = 0;
            while (top + 1 < SY && levelVol_[idx(x, top + 1, z)] != mat::AIR) ++top;
            // ...and the next solid above it, if it is close enough to be a
            // gap rather than a gap on purpose.
            int next = -1;
            for (int d = 2; d <= kLevelSeatVox + 1 && top + d < SY; ++d)
                if (levelVol_[idx(x, top + d, z)] != mat::AIR) {
                    next = top + d;
                    break;
                }
            if (next < 0) continue;
            // FILLED WITH WHAT IS ALREADY UNDER IT, so the seam wears the
            // ground's own colour rather than inventing one. It is buried
            // either way, but a material nothing else in the map uses is
            // how an invisible fill becomes a visible stripe the first
            // time somebody digs near it.
            const uint8_t m = levelVol_[idx(x, top, z)];
            for (int y = top + 1; y < next; ++y) {
                levelVol_[idx(x, y, z)] = m;
                ++filled;
            }
            ++columns;
        }
    if (filled)
        std::printf("  level    seated on its foundation: %lld voxels filled under %d "
                    "columns (gaps up to %.2f m)\n",
                    filled, columns, double(kLevelSeatVox) * VOXEL_M);
}

void World::markLevelGrounded() {
    levelGrounded_.init(levelAsset_.sx, levelAsset_.sy, levelAsset_.sz);   // (sparse, 2026-11-10: all clear)
    if (levelVol_.empty()) return;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_[idx(x, y, z)] != mat::AIR;
    };
    static const int kN[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                 {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    // EACH COLUMN'S LOWEST SOLID IS ITS FOUNDATION (user 2026-11-14: the compound set into a 300 m patch of Diablo -- the
    // mountain is a shell a few voxels deep, 42 m of relief over the grid's floor, and "0 voxels stand on the
    // foundation": nothing could ever be cut loose). Row 0 was every map's slab; where a map has one it still is
    levelColBot_.assign(size_t(SX) * size_t(SZ), int16_t(-1));
    levelVol_.forEachBrick([&](int bx, int by, int bz, const uint8_t *d) {
        for (int c = 0; c < SparseGrid::kB3; ++c) {
            if (!d[c]) continue;
            const int x = bx * SparseGrid::kB + (c & 15), z = bz * SparseGrid::kB + ((c >> 4) & 15);
            const int y = by * SparseGrid::kB + (c >> 8);
            if (x >= SX || z >= SZ) continue;
            int16_t &b = levelColBot_[size_t(x) + size_t(z) * size_t(SX)];
            if (b < 0 || y < b) b = int16_t(y);
        }
    });
    std::vector<size_t> stack;
    long long n = 0;
    for (int z = 0; z < SZ; ++z)
        for (int x = 0; x < SX; ++x) {
            const int y0 = levelColBot_[size_t(x) + size_t(z) * size_t(SX)];
            if (y0 < 0 || !solid(x, y0, z) || levelGrounded_[idx(x, y0, z)]) continue;
            stack.clear();
            stack.push_back(idx(x, y0, z));
            levelGrounded_[idx(x, y0, z)] = true;
            while (!stack.empty()) {
                const size_t k = stack.back();
                stack.pop_back();
                ++n;
                const int yy = int(k / (size_t(SX) * size_t(SZ)));
                const int rem = int(k % (size_t(SX) * size_t(SZ)));
                const int zz = rem / SX, xx = rem % SX;
                for (const auto &nb : kN) {
                    const int ax = xx + nb[0], ay = yy + nb[1], az = zz + nb[2];
                    if (!solid(ax, ay, az)) continue;
                    const size_t nk = idx(ax, ay, az);
                    if (levelGrounded_[nk]) continue;
                    levelGrounded_[nk] = true;
                    stack.push_back(nk);
                }
            }
        }
    std::printf("  level    %lld voxels stand on the foundation -- only these can be "
                "cut loose\n", n);
}

void World::findLevelPosts(int minH, std::vector<Vec3> *out) const {
    if (!out) return;
    out->clear();
    if (levelVol_.empty()) return;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_[idx(x, y, z)] != mat::AIR;
    };
    SparseGrid claimed;   // (sparse, 2026-11-10 -- a byte a cell of a 9 G cell city was 9 GB)
    claimed.init(SX, SY, SZ);
    for (int z = 1; z < SZ - 1; ++z)
        for (int x = 1; x < SX - 1; ++x) {
            if (!solid(x, 0, z)) continue;
            int y = 0;
            while (y + 1 < SY && solid(x, y + 1, z)) ++y;
            int s = -1;
            for (int yy = y + 1; yy < SY; ++yy)
                if (solid(x, yy, z)) { s = yy; break; }
            if (s < 0) continue;
            int e = s;
            while (e + 1 < SY && solid(x, e + 1, z)) ++e;
            if (e - s + 1 < minH) continue;
            if (claimed[idx(x, s, z)]) continue;
            const int my = (s + e) / 2;
            int girth = 0;
            for (int dz = -4; dz <= 4; ++dz)
                for (int dx = -4; dx <= 4; ++dx)
                    if (solid(x + dx, my, z + dz)) ++girth;
            if (girth > 25) continue;   // a wall or a roof, not a post
            // CLAIM THE WHOLE POST, or every column of a 5x5 shaft is
            // reported as a post of its own and the test fires twenty-five
            // rounds into the same lamp.
            for (int yy = s; yy <= e; ++yy)
                for (int dz = -4; dz <= 4; ++dz)
                    for (int dx = -4; dx <= 4; ++dx)
                        if (solid(x + dx, yy, z + dz)) claimed[idx(x + dx, yy, z + dz)] = 1;
            out->push_back(Vec3{kLevelAtX + float(x) * VOXEL_M,
                                kLevelAtY + float(s) * VOXEL_M,
                                kLevelAtZ + float(z) * VOXEL_M});
        }
}

int World::levelHangingAbove(const Vec3 &at, int maxVox) const {
    if (levelVol_.empty()) return 0;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_[idx(x, y, z)] != mat::AIR;
    };
    const int cx = int((at.x - kLevelAtX) / VOXEL_M);
    const int cy = int((at.y - kLevelAtY) / VOXEL_M);
    const int cz = int((at.z - kLevelAtZ) / VOXEL_M);
    if (cx < 0 || cz < 0 || cx >= SX || cz >= SZ) return 0;
    int sy = -1;
    for (int y = maxi(0, cy); y < SY; ++y)
        if (solid(cx, y, cz)) { sy = y; break; }
    if (sy < 0) return 0;
    static const int kNb[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    // (64-bit cells, 2026-11-10: a 200 m city is 9 G cells -- a uint32 index wrapped past 4 G)
    std::unordered_set<size_t> seen;
    std::vector<size_t> stack;
    stack.push_back(idx(cx, sy, cz));
    seen.insert(idx(cx, sy, cz));
    int n = 0;
    while (!stack.empty()) {
        const size_t k = stack.back();
        stack.pop_back();
        ++n;
        if (n > maxVox) return 0;   // structure, not a hanger
        const int y = int(k / (size_t(SX) * size_t(SZ)));
        const int rem = int(k % (size_t(SX) * size_t(SZ)));
        const int z = rem / SX, x = rem % SX;
        if (y == 0) return 0;       // it reaches the foundation
        for (const auto &nb : kNb) {
            const int ax = x + nb[0], ay = y + nb[1], az = z + nb[2];
            if (!solid(ax, ay, az)) continue;
            const size_t nk = idx(ax, ay, az);
            if (seen.count(nk)) continue;
            seen.insert(nk);
            stack.push_back(nk);
        }
    }
    return n;
}

auto World::auditLevelFloaters() const -> FloatAudit {
    FloatAudit a;
    if (levelVol_.empty()) return a;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_[idx(x, y, z)] != mat::AIR ||
               levelDisplay_.a[idx(x, y, z)] != mat::AIR;
    };
    for (int y = 0; y < SY; ++y)
        for (int z = 0; z < SZ; ++z)
            for (int x = 0; x < SX; ++x)
                if (solid(x, y, z)) ++a.solid;

    // A BIT PER CELL. The map is 136 M cells, so this is 17 MB and a
    // vector<bool> is the right container for once -- a byte each would be
    // 136 MB to answer a question and throw the answer away.
    std::vector<bool> seen(size_t(SX) * size_t(SY) * size_t(SZ), false);
    std::vector<size_t> stack;
    static const int kN[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                 {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    auto flood = [&](int sx, int sy, int sz, int *count, int *loY, int *hiY) {
        stack.clear();
        stack.push_back(idx(sx, sy, sz));
        seen[idx(sx, sy, sz)] = true;
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back();
            const int y = int(k / (size_t(SX) * size_t(SZ)));
            const int rem = int(k % (size_t(SX) * size_t(SZ)));
            const int z = rem / SX, x = rem % SX;
            ++(*count);
            if (loY && y < *loY) *loY = y;
            if (hiY && y > *hiY) *hiY = y;
            for (const auto &nb : kN) {
                const int nx = x + nb[0], ny = y + nb[1], nz = z + nb[2];
                if (!solid(nx, ny, nz)) continue;
                const size_t nk = idx(nx, ny, nz);
                if (seen[nk]) continue;
                seen[nk] = true;
                stack.push_back(nk);
            }
        }
    };

    // ---- everything the foundation holds up --------------------------
    for (int z = 0; z < SZ; ++z)
        for (int x = 0; x < SX; ++x)
            if (solid(x, 0, z) && !seen[idx(x, 0, z)]) {
                int n = 0;
                flood(x, 0, z, &n, nullptr, nullptr);
                a.grounded += n;
            }

    // ---- and everything it does not ----------------------------------
    for (int y = 1; y < SY; ++y)
        for (int z = 0; z < SZ; ++z)
            for (int x = 0; x < SX; ++x) {
                if (!solid(x, y, z) || seen[idx(x, y, z)]) continue;
                int n = 0, loY = y, hiY = y;
                flood(x, y, z, &n, &loY, &hiY);
                a.floating += n;
                ++a.pieces;
                if (hiY - loY + 1 > a.tallest) a.tallest = hiY - loY + 1;
                if (n > a.largest) {
                    a.largest = n;
                    a.largestBaseY = loY;
                    // Straight down from this seed until something solid
                    // turns up. The seed is on the piece's own lowest row
                    // by construction -- the scan walks y upward -- so it
                    // is a fair place to measure the gap from.
                    a.largestGapY = -1;
                    for (int d = 1; d <= y; ++d)
                        if (solid(x, y - d, z)) {
                            a.largestGapY = d;
                            break;
                        }
                }
            }
    return a;
}

}  // namespace v2
