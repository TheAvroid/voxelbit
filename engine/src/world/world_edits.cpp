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
    const int r = maxi(1, int(std::ceil(radiusM / VOXEL_M)));
    const int ci = int(std::floor(p.x / VOXEL_M));
    const int cj = int(std::floor(p.z / VOXEL_M));
    TerrainProbe probe(&terrain, &mesher_.edits);
    TerrainMemo memo;
    std::vector<std::pair<std::array<int, 3>, uint8_t>> cells;
    const int r2 = r * r;
    size_t columns = 0;
    for (int dz = -r; dz <= r; ++dz)
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dz * dz > r2) continue;
            const int i = ci + dx, j = cj + dz;
            // THE TOP AS IT IS NOW, edits included -- so a pit dug beside
            // the patch is tilled at its own floor rather than at the
            // height the generator still thinks this column has.
            int h = terrain.heightVox(i, j, memo);
            while (h > 1 && probe.material(i, j, h) == mat::AIR) --h;
            if (h < 2) continue;
            const uint8_t top = probe.material(i, j, h);
            // ONE LAYER ONLY. v1 keeps a `tillSet` of the voxels that ARE
            // tilled earth and tests THAT rather than the colour -- here
            // the material is the record, because the edit layer is the
            // only thing that can have put it there.
            // ...OR A SEED LYING ON ONE. Both materials are this
            // feature's own: a column wearing either has already been
            // turned, and turning it again would bury the seed and start
            // a second record for ground that is already in one.
            if (top == mat::TILLED || isSeed(top)) continue;
            // A BEACH IS NOT A SEED BED, and neither is bare granite or a
            // snowfield -- see isTillableMat, which is where that list
            // lives now that the shovel's has grown past it.
            if (!isTillableMat(top)) continue;
            // ...and there has to be something under it to turn into.
            const uint8_t below = probe.material(i, j, h - 1);
            if (below == mat::AIR) continue;
            cells.push_back({{i, j, h}, mat::AIR});
            cells.push_back({{i, j, h - 1}, mat::TILLED});
            tilled_.push_back({i, j, h, top, below, float(nowSec)});
            ++columns;
        }
    if (cells.empty()) return 0;
    remesh(mesher_.edits.writeCells(cells));
    // The bite, not the wood -- see markGroundDirty. One voxel of margin
    // because the patch's own cells straddle the edge of it.
    markGroundDirty(ci - r - 1, cj - r - 1, ci + r + 1, cj + r + 1);
    // ...AND THE SCATTER THAT WAS STANDING ON IT. Recorded against the
    // FIRST column of this bite, which is the one the revert will reach
    // first -- see tillRevert, which shows them again when it does.
    if (columns && !tilled_.empty())
        hideScatterOn(p, radiusM, &tilled_[tilled_.size() - columns].hidden);
    return columns;
}

size_t World::plantAt(const Vec3 &p, float radiusM, bool keep) {
    const int r = maxi(1, int(std::ceil(radiusM / VOXEL_M)));
    const int ci = int(std::floor(p.x / VOXEL_M));
    const int cj = int(std::floor(p.z / VOXEL_M));
    const int r2 = r * r;
    std::vector<std::pair<std::array<int, 3>, uint8_t>> cells;
    // FOUND FIRST, WRITTEN AFTER. The bed is refused whole or sown whole;
    // marking columns as the sweep meets them and then meeting a sown one
    // would leave half a bed planted and no seed on it.
    std::vector<Till *> bed;
    for (Till &t : tilled_) {
        const int dx = t.i - ci, dz = t.j - cj;
        if (dx * dx + dz * dz > r2) continue;
        // ALREADY SOWN IS NOT SOWN AGAIN. Without this a held stack drains
        // into one square metre of dirt a seed at a time, and the bed ends
        // up wearing as many seeds as you were carrying.
        if (t.seeded || t.planted) return 0;
        bed.push_back(&t);
    }
    const size_t n = bed.size();
    if (keep)
        for (Till *t : bed) t->planted = true;
    // -- THREE SEEDS, LYING ON THE BED --------------------------------
    //
    // (user 2026-09-14: "planting grass turns the tilled dirt to regular
    // dirt. this is wrong. I should see 3 seeds in the form of 3 voxels on
    // the tilled dirt when planting".)
    //
    // THE FIRST CUT WROTE THE SEED OVER THE TILLED VOXEL, which is why it
    // read as the bed un-tilling itself: a sown bed was a DIFFERENT BROWN
    // where a tilled one had been, so the turned earth you had just made
    // went away the moment you planted in it.
    //
    // SO A SEED GOES ON TOP, at t.y -- the voxel the till emptied. Lowering
    // a column is exactly "the old surface becomes air", so every tilled
    // column already has a free voxel over it and a seed needs no room made
    // for it.
    //
    // SPREAD RATHER THAN PILED: three at one spot is one seed drawn three
    // times. Taken at a quarter, a half and three quarters of the way
    // through the bed's own column list -- a disc walked in scan order --
    // so they land apart without a second idea of where the middle is.
    //
    // AND THE FIRST OF THEM CARRIES THE SEED THAT IS OWED BACK: a bed that
    // grows back over hands ONE seed to the player, however many voxels of
    // it you can see. See Till::seeded and the pop-out in tillRevert.
    // ...AND EACH ONE WEARS A DIFFERENT SHADE OF THE HELD MODEL, which
    // is what makes three voxels read as three seeds rather than as one
    // seed drawn three times. See mat::SEED_0.
    for (int k = 1; k <= 3 && !bed.empty(); ++k) {
        Till *t = bed[(bed.size() * size_t(k)) / 4u % bed.size()];
        cells.push_back({{t->i, t->j, t->y}, uint8_t(mat::SEED_0 + (k - 1))});
        if (k == 1) t->seeded = true;
    }
    if (!cells.empty()) {
        remesh(mesher_.edits.writeCells(cells));
        // A seed is one voxel and there are three of them, but they sit in
        // a bed this call already walked -- so the bed's own box is what
        // moved, and cells carries exactly it.
        int pi0 = cells.front().first[0], pj0 = cells.front().first[1];
        int pi1 = pi0, pj1 = pj0;
        for (const auto &cm : cells) {
            pi0 = mini(pi0, cm.first[0]);
            pj0 = mini(pj0, cm.first[1]);
            pi1 = maxi(pi1, cm.first[0]);
            pj1 = maxi(pj1, cm.first[1]);
        }
        markGroundDirty(pi0 - 1, pj0 - 1, pi1 + 1, pj1 + 1);
    }
    return n;
}

void World::tillRevert(double nowSec, std::vector<Vec3> *seedsBack) {
    if (tilled_.empty()) return;
    TerrainProbe probe(&terrain, &mesher_.edits);
    std::vector<std::array<int, 3>> back;
    size_t n = 0;
    while (n < tilled_.size() && double(tilled_[n].at) + kTillSec <= nowSec) {
        const Till &q = tilled_[n];
        ++n;
        // A PLANTED BED DOES NOT GROW BACK. The record is dropped from the
        // list all the same -- it has nothing left to do, and leaving it
        // would walk it again on every frame for the rest of the session.
        if (q.planted) continue;
        if (!q.hidden.empty()) showScatter(q.hidden);
        // THE SEED COMES BACK OUT. Before the two material tests below,
        // because it is owed whatever state the ground is in -- a bed
        // somebody dug through still had a seed in it.
        if (q.seeded && seedsBack)
            seedsBack->push_back(Vec3((float(q.i) + 0.5f) * VOXEL_M,
                                      (float(q.y) + 0.5f) * VOXEL_M,
                                      (float(q.j) + 0.5f) * VOXEL_M));
        // AIR, OR THIS TILL'S OWN SEED LYING IN IT. The seed sits in the
        // voxel the till emptied -- see plantAt -- and refusing the column
        // because of it would leave a seed hovering over a crater, which is
        // worse than either outcome on its own. Anything ELSE up there is
        // somebody's build and the column is left alone.
        {
            const uint8_t above = probe.material(q.i, q.j, q.y);
            if (above != mat::AIR && !isSeed(above)) continue;
        }
        {
            const uint8_t below = probe.material(q.i, q.j, q.y - 1);
            if (below != mat::TILLED) continue;
        }
        // ERASED, NOT OVERWRITTEN. The generator's own answer is what was
        // there before -- putting `prevTop` back as an EDIT would leave the
        // column marked for ever, and a marked column grows no grass. See
        // EditStore::eraseCells.
        back.push_back({q.i, q.j, q.y});
        back.push_back({q.i, q.j, q.y - 1});
    }
    if (n) tilled_.erase(tilled_.begin(), tilled_.begin() + long(n));
    if (back.empty()) return;
    remesh(mesher_.edits.eraseCells(back));
    int ri0 = back.front()[0], rj0 = back.front()[1], ri1 = ri0, rj1 = rj0;
    for (const std::array<int, 3> &c : back) {
        ri0 = mini(ri0, c[0]);
        rj0 = mini(rj0, c[1]);
        ri1 = maxi(ri1, c[0]);
        rj1 = maxi(rj1, c[1]);
    }
    markGroundDirty(ri0 - 1, rj0 - 1, ri1 + 1, rj1 + 1);
}

size_t World::mow(const Vec3 &p, float radiusM, std::vector<uint8_t> *spoil,
               int *spoilN, Vec3 *spoilAt,
               bool (*only)(uint8_t)) {
    // -- ONE VOXEL OF SLACK, AND IT IS NOT A FUDGE (user 2026-09-14:
    //    "sometimes if a strand of wheat is too big, it doesnt dissapsear
    //    in one hit ... one strand of wheat was left") ------------------
    //
    // THE TWO TESTS MEASURE FROM DIFFERENT POINTS. VoxelTerrain::tuftAt
    // decides a blade is tall by the distance from the tuft's SITE, which
    // is a float anywhere inside its cell; this walks VOXELS, from the
    // voxel the site falls in. Those differ by up to a voxel in each axis,
    // so a stalk right on the rim passes the first test and fails the
    // second -- and one stalk left standing in a cut patch is exactly what
    // that looks like.
    //
    // The slack is a whole voxel rather than a half because the offset is
    // in x AND z: sqrt(2) voxels at worst. Over-cutting by a voxel takes
    // nothing that was not going to be cut anyway -- outside the tuft the
    // blades are short grass, and the swing went through them.
    const int radiusVox = maxi(1, int(std::ceil(radiusM / VOXEL_M)) + 1);
    const int ci = int(std::floor(p.x / VOXEL_M));
    const int cj = int(std::floor(p.z / VOXEL_M));
    TerrainProbe probe(&terrain, &mesher_.edits);
    TerrainMemo memo;
    std::vector<std::array<int, 3>> cells;
    // THE BLADE'S BOTTOM ROW FOR EACH CELL. The shade a stalk voxel wears
    // is a gradient measured from its own column's `lo` (see
    // bladeShadeFor), and two columns in one cut have different `lo`s
    // wherever the ground is not flat -- so it is carried, not recovered.
    std::vector<int> cellLo;
    const int r2 = radiusVox * radiusVox;
    for (int dz = -radiusVox; dz <= radiusVox; ++dz)
        for (int dx = -radiusVox; dx <= radiusVox; ++dx) {
            if (dx * dx + dz * dz > r2) continue;
            const int i = ci + dx, j = cj + dz;
            const int h = terrain.heightVox(i, j, memo);
            const uint8_t top = terrain.topMaterial(i, j, h, memo);
            const int sr = terrain.strandRows(i, j, top);
            if (sr <= 0) continue;
            int lo = 0, hi = 0;
            VoxelTerrain::bladeSpan(h, sr, &lo, &hi);
            for (int y = lo; y <= hi; ++y) {
                // ALREADY CUT is not cut again. The probe reads the edit
                // layer, so a second swing at the same tuft finds air and
                // this returns zero -- which is what stops one plant paying
                // out for ever.
                const uint8_t bm = probe.material(i, j, y);
                if (!isBlade(bm)) continue;
                if (only && !only(bm)) continue;
                cells.push_back({i, j, y});
                cellLo.push_back(lo);
            }
        }
    if (cells.empty()) return 0;
    // GATHERED BEFORE THE CARVE, because after it the probe answers AIR --
    // the same ordering dig() keeps for the same reason.
    if (spoil && spoilN) {
        int lo[3] = {cells[0][0], cells[0][1], cells[0][2]};
        int hi[3] = {cells[0][0], cells[0][1], cells[0][2]};
        for (const auto &c : cells)
            for (int k = 0; k < 3; ++k) {
                lo[k] = mini(lo[k], c[k]);
                hi[k] = maxi(hi[k], c[k]);
            }
        // A CUBE, because that is the shape spawnDebris reads. A tuft is
        // taller than it is wide, so the side is the longest axis and the
        // rest is air -- which costs a few hundred bytes and keeps one
        // layout in the engine instead of two.
        //
        // -- A CELL IS {X, Z, Y} AND THE CUBE IS {X, Y, Z} ------------
        //
        // (user 2026-09-20, the THIRD report: "the wheat IS STILL not
        //  breaking into chunks".)
        //
        // THAT TRANSPOSE IS THE WHOLE BUG, and it was silent because it
        // produced a perfectly valid body somewhere else. carveCells is
        // what fixes the cell's order -- it reads c as (i, j, y), the
        // column first and the height last, because that is the order a
        // COLUMN is addressed in. spawnDebris reads a cube in the order
        // the world is: x, then y up, then z.
        //
        // Unpacked as if they agreed, the height went into the cube's Z
        // and the world's Z became the body's HEIGHT -- so spoilAt.y was
        // the tuft's world z in metres. Cut wheat at z = 3,000 m and the
        // sheaves were born three kilometres straight up, fell out of the
        // body pool's reach and were gone before a frame drew them. On
        // screen that is indistinguishable from nothing being spawned at
        // all, which is why two rounds of fixing the SPAWN changed
        // nothing: the spawn was never the part that was wrong.
        const int n = maxi(1, maxi(hi[0] - lo[0], maxi(hi[1] - lo[1], hi[2] - lo[2])) + 1);
        *spoilN = n;
        spoil->assign(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        for (size_t k = 0; k < cells.size(); ++k) {
            const std::array<int, 3> &c = cells[k];
            const int x = c[0] - lo[0], y = c[2] - lo[2], z = c[1] - lo[1];
            if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
            // THE SHADE, NOT THE RAMP'S BASE -- see bladeShadeFor. A
            // loose body is drawn from the id stored in its mesh and
            // nothing resolves a gradient for it afterwards, so a cut
            // stalk stored as its base wears the base for its whole
            // length. That is the green.
            (*spoil)[size_t(x) + size_t(z) * size_t(n) + size_t(y) * size_t(n) * size_t(n)] =
                bladeShadeFor(probe.material(c[0], c[1], c[2]), cellLo[k], c[2]);
        }
        if (spoilAt)
            *spoilAt = Vec3{(float(lo[0]) + 0.5f * float(n)) * VOXEL_M,
                            (float(lo[2]) + 0.5f * float(n)) * VOXEL_M,
                            (float(lo[1]) + 0.5f * float(n)) * VOXEL_M};
    }
    remesh(mesher_.edits.carveCells(cells));
    return cells.size();
}

size_t World::dig(const Vec3 &p, int radiusVox, std::vector<uint8_t> *spoil,
               int *spoilN, Vec3 *spoilAt) {
    thawAt(p, float(radiusVox) * VOXEL_M, /*world=*/true);   // see kFreezeAfterMs -- nothing floats
    // ASK AGAIN ABOUT THIS PLACE, LATER AND WIDER. dropTerrainHangers below
    // answers for the 2.7 m around the bite in this frame; the watch
    // answers for 9.6 m of it a fraction of a second from now, which is the
    // only way a piece bigger than the box is ever seen. See the block over
    // kFloatRegionVox -- and note this is INSIDE dig rather than at its
    // call sites, for the reason carveLevelToBody was fused: a rule that
    // depends on every caller remembering a second line is a rule that has
    // already been deleted once.
    markFloatDirty(p);
    const int ci = int(std::floor(p.x / VOXEL_M));
    const int cj = int(std::floor(p.z / VOXEL_M));
    const int cy = int(std::floor(p.y / VOXEL_M));
    // Snapped to the voxel that was actually carved, so the piece leaves
    // the hole rather than the point the ray happened to cross.
    if (spoilAt)
        *spoilAt = Vec3{(float(ci) + 0.5f) * VOXEL_M, (float(cy) + 0.5f) * VOXEL_M,
                        (float(cj) + 0.5f) * VOXEL_M};

// WHAT CAME OUT, AS VOXELS. A chip has to be made of the same cubes the
// thing it came off is made of -- the boulders carry their own minted
// palette entries, so a chip built out of mat::ROCK is terrain-coloured
// stone flying off a rock that is not that colour. Filled with the material
// of every voxel actually removed, in the same (2r+1) cube layout
// meshVolume reads.
    // Sampled BEFORE the carve, because after it they are all air.
    if (spoil && spoilN) {
        const int n = radiusVox * 2 + 1;
        const int r2 = radiusVox * radiusVox;
        *spoilN = n;
        spoil->assign(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        // GENERATED, THEN DUG -- and the second term is what stops a pit
        // paying out twice. The sphere of a second bite overlaps the first,
        // and asking the generator alone reports those voxels as the soil
        // they were BORN as rather than the air they are now: the chunk
        // that came out was bigger than the hole that appeared, and a
        // shovel working one pit is nothing but overlapping bites. One
        // probe for the whole sphere, so the generator's octave cache is
        // shared across the columns -- see TerrainProbe.
        TerrainProbe probe(&terrain, &mesher_.edits);
        for (int dz = -radiusVox; dz <= radiusVox; ++dz)
            for (int dx = -radiusVox; dx <= radiusVox; ++dx) {
                const int i = ci + dx, j = cj + dz;
                for (int dy = -radiusVox; dy <= radiusVox; ++dy) {
                    if (dx * dx + dy * dy + dz * dz > r2) continue;
                    const uint8_t m = probe.material(i, j, cy + dy);
                    if (m == mat::AIR) continue;
                    const size_t x = size_t(dx + radiusVox), y = size_t(dy + radiusVox),
                                 z = size_t(dz + radiusVox);
                    (*spoil)[x + z * size_t(n) + y * size_t(n) * size_t(n)] = m;
                }
            }
    }
    const std::vector<std::pair<int, int>> touched =
        mesher_.edits.carve(ci, cj, cy, radiusVox);
    // The bite, not the wood -- see markGroundDirty. The dig is a sphere of
    // radiusVox about (ci, cj), so its footprint is that square.
    markGroundDirty(ci - radiusVox - 1, cj - radiusVox - 1, ci + radiusVox + 1,
                    cj + radiusVox + 1);   // the floor the solver stands on has moved
    // ...AND NOTHING THE BITE CUT LOOSE IS LEFT IN THE AIR.
    dropTerrainHangers(ci, cj, cy, radiusVox, spoil, spoil && spoilN ? *spoilN : 0);
    size_t asked = 0;
    for (const auto &c : touched) {
        const long long k = chunkKey(c.first, c.second);
        // NOT RESIDENT IS NOT A PROBLEM. The edit is already stored, so a
        // chunk that streams in later meshes WITH the hole in it.
        if (!chunks_.count(k)) continue;
        requested_.insert(k);
        mesher_.request(c.first, c.second);
        ++asked;
    }
    return asked;
}

void World::dropTerrainHangers(int ci, int cj, int cy, int radiusVox, std::vector<uint8_t> *spoil,
                            int spoilN) {
    const int r = kHangBoxVox;
    const int n = r * 2 + 1;
    const int i0 = ci - r, j0 = cj - r, y0 = cy - r;
    TerrainMemo memo;
    hangSolid_.assign(size_t(n) * size_t(n) * size_t(n), 0);
    hangSeen_.assign(hangSolid_.size(), 0);
    // A NEW ANSWER EVERY BITE. Cleared here rather than after the spawn so
    // a blow that frees nothing cannot hand the caller the last one's.
    hangHave_ = false;
    auto ix = [&](int a, int b, int c) {
        return size_t(a) + size_t(c) * size_t(n) + size_t(b) * size_t(n) * size_t(n);
    };
    // THE EDIT SETS ONCE PER CHUNK, NOT ONCE PER VOXEL. EditStore::get
    // takes a lock, and this box holds 6,859 of them on every blow -- which
    // would be a new hitch bolted onto the one that was just measured out.
    // A 1.9 m box touches four chunks at worst.
    std::shared_ptr<const ChunkEdits> ceCache[4];
    long long ceKey[4] = {0, 0, 0, 0};
    int ceN = 0;
    auto editsAt = [&](int wi, int wj) -> const ChunkEdits * {
        const int cx = floorDiv(wi, CHUNK_VOX), cz = floorDiv(wj, CHUNK_VOX);
        const long long k = chunkKey(cx, cz);
        for (int e = 0; e < ceN; ++e)
            if (ceKey[e] == k) return ceCache[e].get();
        if (ceN < 4) {
            ceKey[ceN] = k;
            ceCache[ceN] = mesher_.edits.get(cx, cz);
            return ceCache[ceN++].get();
        }
        return mesher_.edits.get(cx, cz).get();   // never reached for this box size
    };
    size_t solid = 0;
    for (int c = 0; c < n; ++c)
        for (int a = 0; a < n; ++a) {
            const int wi = i0 + a, wj = j0 + c;
            const int h = terrain.heightVox(wi, wj, memo);
            const ChunkEdits *ce = editsAt(wi, wj);
            for (int b = 0; b < n; ++b) {
                const int wy = y0 + b;
                if (wy > h) continue;
                if (ce) {
                    uint8_t m = mat::AIR;
                    if (ce->voxel(wi, wj, wy, &m) && m == mat::AIR) continue;
                }
                hangSolid_[ix(a, b, c)] = 1;
                ++solid;
            }
        }
    if (!solid) return;

    // SEEDED FROM WHAT IS PROVABLY STANDING ON BEDROCK: the lowest solid
    // voxel of each column inside the box, and the whole floor of the box.
    // A column that is solid at the bottom of the box is solid from there
    // down, because nothing above has been dug out below it.
    hangStack_.clear();
    for (int c = 0; c < n; ++c)
        for (int a = 0; a < n; ++a) {
            if (!hangSolid_[ix(a, 0, c)]) continue;
            hangSeen_[ix(a, 0, c)] = 1;
            hangStack_.push_back(int(ix(a, 0, c)));
        }
    size_t reached = hangStack_.size();
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    while (!hangStack_.empty()) {
        const int p = hangStack_.back();
        hangStack_.pop_back();
        const int a = p % n, c = (p / n) % n, b = p / (n * n);
        for (const int *o : off) {
            const int x = a + o[0], y = b + o[1], z = c + o[2];
            if (x < 0 || y < 0 || z < 0 || x >= n || y >= n || z >= n) continue;
            const size_t q = ix(x, y, z);
            if (!hangSolid_[q] || hangSeen_[q]) continue;
            hangSeen_[q] = 1;
            ++reached;
            hangStack_.push_back(int(q));
        }
    }
    if (reached == solid) return;   // the ordinary case, and it costs nothing more

    // The cube's centre in world metres, for the body the caller spawns --
    // the same point dig reports for the spoil, because it is the same box.
    hangAt_ = Vec3{(float(ci) + 0.5f) * VOXEL_M, (float(cy) + 0.5f) * VOXEL_M,
                   (float(cj) + 0.5f) * VOXEL_M};
    hangN_ = n;
    hangYaw_ = 0.0f;   // terrain stands in the world's own frame

    // ...AND OUT THEY COME. A voxel on the box's WALL is not judged: the
    // flood could not see the stone next to it, so it may be perfectly well
    // supported from outside. Only the interior is decided here.
    for (int b = 1; b < n - 1; ++b)
        for (int c = 1; c < n - 1; ++c)
            for (int a = 1; a < n - 1; ++a) {
                const size_t q = ix(a, b, c);
                if (!hangSolid_[q] || hangSeen_[q]) continue;
                const int wi = i0 + a, wj = j0 + c, wy = y0 + b;
                // Into the spoil, if the piece the blow freed reaches it.
                if (spoil && spoilN > 0) {
                    const int dx = wi - ci + radiusVox, dy = wy - cy + radiusVox,
                              dz = wj - cj + radiusVox;
                    if (dx >= 0 && dy >= 0 && dz >= 0 && dx < spoilN && dy < spoilN &&
                        dz < spoilN) {
                        const int h = terrain.heightVox(wi, wj, memo);
                        const uint8_t top = terrain.topMaterial(wi, wj, h);
                        const uint8_t m = terrain.materialAt(wi, wj, wy, h, top);
                        if (m != mat::AIR)
                            (*spoil)[size_t(dx) + size_t(dz) * size_t(spoilN) +
                                     size_t(dy) * size_t(spoilN) * size_t(spoilN)] = m;
                    }
                }
                // ---------------------------------------------------
                // IT FALLS. IT DOES NOT SIMPLY STOP EXISTING.
                //
                // This used to carve the voxel and nothing else, so ground
                // a bite cut loose VANISHED -- unless it happened to land
                // inside the spoil cube above, which is only the handful
                // of voxels within the bite's own radius. Everything
                // further out was deleted in place. A tree does not do
                // this: a severed trunk becomes a real body, and that is
                // the behaviour the terrain was missing.
                //
                // The material comes from the generator, sampled BEFORE
                // the carve below, exactly as the spoil is -- after it
                // they are all air.
                //
                // Same cube layout spawnDebris wants, so the caller can
                // hand it straight over. See takeHangers.
                {
                    if (hangVol_.size() != hangSolid_.size())
                        hangVol_.assign(hangSolid_.size(), mat::AIR);
                    else if (!hangHave_)
                        std::fill(hangVol_.begin(), hangVol_.end(), mat::AIR);
                    const int hh = terrain.heightVox(wi, wj, memo);
                    const uint8_t tp = terrain.topMaterial(wi, wj, hh);
                    const uint8_t mm = terrain.materialAt(wi, wj, wy, hh, tp);
                    if (mm != mat::AIR) {
                        // meshVolume's layout is x + z*n + y*n*n, which is
                        // what ix() already gives.
                        hangVol_[q] = mm;
                        hangHave_ = true;
                    }
                }
                for (const auto &t : mesher_.edits.carve(wi, wj, wy, 0)) {
                    const long long k = chunkKey(t.first, t.second);
                    if (!chunks_.count(k)) continue;
                    requested_.insert(k);
                    mesher_.request(t.first, t.second);
                }
            }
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
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    while (!hangStack_.empty()) {
        const int p = hangStack_.back();
        hangStack_.pop_back();
        const int a = p % n, c = (p / n) % n, b = p / (n * n);
        for (const int *o : off) {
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
    if (so.decorSlot < 0 || so.modelKind < 0) return false;
    joinPrep();
    const auto ch = chunks_.find(so.ownerChunk);
    if (ch == chunks_.end()) return false;
    Chunk &c = ch->second;
    if (size_t(so.decorSlot) >= c.decorDesc.size()) return false;

    const ModelTemplate &t = templateFor(so.modelKind, so.modelIndex);
    if (t.volume.empty() || t.sx <= 0) return false;

    // THE COPY IS NOT MADE YET, and that is deliberate. A big boulder's
    // volume is nine megabytes; taking it on every swing that turns out to
    // MISS would spend that on nothing, over and over, for as long as
    // somebody kept swinging at thin air beside a rock. So the march below
    // reads whatever this instance already has -- its private copy if it has
    // been hit before, the shared template if it has not -- and the copy is
    // only taken once a bite is known to land.
    const std::pair<long long, int> key{so.ownerChunk, int(so.decorSlot)};
    auto it = damaged_.find(key);
    const std::vector<uint8_t> &src = (it == damaged_.end()) ? t.volume : it->second.vol;

    // WALK THE RAY UNTIL IT MEETS THE ROCK -- the SAME walk the swing made.
    //
    // Literally the same function over literally the same array, which is
    // the point. The swing decided a rock was hit by marching these voxels;
    // if the carve then went looking with a different rule it could come
    // back empty on a blow the player was told had landed, and that is
    // exactly what "it does not break on every hit" was. One march, one
    // answer.
    //
    // A `probe` rather than `so` itself because `so` is a COPY taken when
    // the ray was cast, and its pointer could in principle be a frame stale;
    // `src` below is what this function is about to edit. Pointing the march
    // at that removes the question.
    //
    // Bounded by the tool's own reach, so a rock whose real surface is
    // further away than the tool can stretch is still a miss.
    //
    // Read from whatever this instance currently is, so a second blow
    // marches through the hole the first one made and bites deeper.
    auto voxelOn = [&](const Vec3 &w, int *ox, int *oy, int *oz) -> uint8_t {
        float px = 0.0f, pz = 0.0f;
        solidModelSpace(so, w.x, w.z, &px, &pz);
        *ox = int(std::floor(px / VOXEL_M));
        *oz = int(std::floor(pz / VOXEL_M));
        *oy = int(std::floor((w.y - so.baseY) / VOXEL_M));
        if (*ox < 0 || *oy < 0 || *oz < 0 || *ox >= t.sx || *oy >= t.sy || *oz >= t.sz)
            return mat::AIR;
        return src[size_t(*ox) + size_t(*oz) * size_t(t.sx) +
                   size_t(*oy) * size_t(t.sx) * size_t(t.sz)];
    };
    Solid probe = so;
    probe.vol = src.data();
    probe.msx = int16_t(t.sx);
    probe.msz = int16_t(t.sz);
    probe.vsy = int16_t(t.sy);

    int mx = 0, my = 0, mz = 0;
    bool found = false;
    {
        float th = 0.0f;
        int hv[3] = {0, 0, 0};
        if (rayModelVoxels(probe, eye, dir, maxf(0.0f, reach), VOXEL_M, &th, hv)) {
            mx = hv[0];
            my = hv[1];
            mz = hv[2];
            found = true;
        }
    }
    // EVERY BLOW TAKES SOMETHING. NO EXCEPTIONS.
    //
    // If the march found nothing, the swing still LANDED -- swingRay said
    // so, the animation played and the tool rang. Refusing to carve then is
    // the engine arguing with the player about whether they hit the rock
    // they can see they hit, and it loses that argument every time: the
    // collider is a coarse cylinder and the disagreement is its fault, not
    // theirs.
    //
    // Since the swing and the carve now walk the same voxels, this should
    // never fire -- but "should never" is what the last four versions of
    // this said. So the ray is walked once more with the reach limit lifted
    // -- a tall boulder read as hit at its crown is still a hit -- and if
    // even that finds nothing, the bite goes to the nearest solid COLUMN.
    // colTop is the model's own column heightfield, one entry per (x, z)
    // and already loaded, so this is a walk over 40,000 int16s rather than
    // a search through nine million voxels. It cannot fail on a model that
    // has any solid voxel at all -- and one that does not has no collider
    // and was never hittable.
    if (!found) {
        // NOT `far`: windows.h still defines that as a 16-bit-era macro that expands to nothing,
        // and the error it causes names the type, not the name.
        const float farM = reach + float(t.sx + t.sy + t.sz) * VOXEL_M;
        float th = 0.0f;
        int hv[3] = {0, 0, 0};
        if (rayModelVoxels(probe, eye, dir, farM, VOXEL_M, &th, hv)) {
            mx = hv[0];
            my = hv[1];
            mz = hv[2];
            found = true;
        }
    }
    if (!found && !t.colTop.empty()) {
        // Where the swing was pointed, as a column: the ray's closest
        // approach to the collider's own centre.
        const float ccx = so.cx, ccz = so.cz;
        const float ty = ((ccx - eye.x) * dir.x + (ccz - eye.z) * dir.z);
        const float tc = maxf(0.0f, ty);
        int ax = 0, ay = 0, az = 0;
        voxelOn(Vec3{eye.x + dir.x * tc, eye.y + dir.y * tc, eye.z + dir.z * tc}, &ax, &ay,
                &az);
        ax = mini(maxi(ax, 0), t.sx - 1);
        az = mini(maxi(az, 0), t.sz - 1);
        int best = -1, bestD = 0;
        for (int z = 0; z < t.sz; ++z)
            for (int x = 0; x < t.sx; ++x) {
                const int h = int(t.colTop[size_t(x) + size_t(z) * size_t(t.sx)]);
                if (h <= 0) continue;
                const int d = (x - ax) * (x - ax) + (z - az) * (z - az);
                if (best < 0 || d < bestD) { best = x + z * t.sx; bestD = d; mx = x; mz = z; my = h - 1; }
            }
        found = best >= 0;
    }
    if (!found) return false;   // a model with no solid voxel in it at all

    // IT BITES. Now the instance leaves the template it was sharing.
    const auto hT0 = std::chrono::steady_clock::now();
    if (it == damaged_.end()) {
        Damaged nd;
        if (fell_.prepKey_ == key && fell_.prepCopy_.size() == t.volume.size()) {
            nd.vol = std::move(fell_.prepCopy_);   // made in the wind-up -- see prepareCarve
            fell_.prepCopy_.clear();
            fell_.prepKey_ = {0, -1};
        } else
            nd.vol = t.volume;
        it = damaged_.emplace(key, std::move(nd)).first;
    }
    Damaged &d = it->second;
    const double hCopy = msSince(hT0);

// WHAT CAME OUT, AS VOXELS. A chip has to be made of the same cubes the
// thing it came off is made of -- the boulders carry their own minted
// palette entries, so a chip built out of mat::ROCK is terrain-coloured
// stone flying off a rock that is not that colour. Filled with the material
// of every voxel actually removed, in the same (2r+1) cube layout
// meshVolume reads.
    const int sn = radiusVox * 2 + 1;
    if (spoil && spoilN) {
        *spoilN = sn;
        spoil->assign(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
    }

    const int r2 = radiusVox * radiusVox;
    size_t removed = 0;
    for (int dy = -radiusVox; dy <= radiusVox; ++dy)
        for (int dz = -radiusVox; dz <= radiusVox; ++dz)
            for (int dx = -radiusVox; dx <= radiusVox; ++dx) {
                if (dx * dx + dy * dy + dz * dz > r2) continue;
                const int x = mx + dx, y = my + dy, z = mz + dz;
                if (x < 0 || y < 0 || z < 0 || x >= t.sx || y >= t.sy || z >= t.sz) continue;
                uint8_t &v = d.vol[size_t(x) + size_t(z) * size_t(t.sx) +
                                   size_t(y) * size_t(t.sx) * size_t(t.sz)];
                if (v == mat::AIR) continue;
                if (spoil && spoilN)
                    (*spoil)[size_t(dx + radiusVox) + size_t(dz + radiusVox) * size_t(sn) +
                             size_t(dy + radiusVox) * size_t(sn) * size_t(sn)] = v;
                v = mat::AIR;
                ++removed;
            }
    if (removed == 0) return false;   // the swing missed the model's own voxels

    // ...AND NOTHING THE BITE CUT LOOSE IS LEFT IN THE AIR EITHER.
    const auto hT1 = std::chrono::steady_clock::now();
    dropModelHangers(d.vol, t.sx, t.sy, t.sz, mx, my, mz, spoil, spoil && spoilN ? *spoilN : 0,
                     radiusVox);
    const double hHang = msSince(hT1);

    // WHERE THE BITE ACTUALLY LANDED, in world metres.
    //
    // NOT the point the swing reported: that is where the ray met the
    // collider's CYLINDER, and the march above walked on from there to find
    // the first real voxel -- which on a big rock is metres further in. A
    // chunk spawned at the reported point breaks off somewhere the hole is
    // not, which reads as it teleporting.
    // Which way this model stands, so the piece can be born wearing it.
    if (spoilYaw) *spoilYaw = float(so.yaw & 3) * 1.57079633f;
    // A MIRRORED TREE's chips are born under the plain turn, so their own
    // voxels flip -- both cubes are centred on the bitten voxel, so the
    // flip keeps them where they are. See kYawMirror.
    if (so.yaw & kYawMirror) {
        if (spoil && spoilN && *spoilN > 0) flipVolumeX(*spoil, *spoilN, *spoilN, *spoilN);
        if (hangHave_) flipVolumeX(hangVol_, hangN_, hangN_, hangN_);
    }
    if (spoilAt) {
        const float pmx = (float(mx) + 0.5f) * VOXEL_M;
        const float pmz = (float(mz) + 0.5f) * VOXEL_M;
        float wx = 0.0f, wz = 0.0f;
        solidWorldSpace(so, pmx, pmz, &wx, &wz);
        *spoilAt = Vec3{wx, so.baseY + (float(my) + 0.5f) * VOXEL_M, wz};
    }
    // The cut-loose piece is centred on the same voxel and stands in the
    // same frame, so it takes the same place and the same turn.
    if (hangHave_) {
        const float pmx = (float(mx) + 0.5f) * VOXEL_M;
        const float pmz = (float(mz) + 0.5f) * VOXEL_M;
        float hwx = 0.0f, hwz = 0.0f;
        solidWorldSpace(so, pmx, pmz, &hwx, &hwz);
        hangAt_ = Vec3{hwx, so.baseY + (float(my) + 0.5f) * VOXEL_M, hwz};
        hangYaw_ = float(so.yaw & 3) * 1.57079633f;
    }

    // ---- THE COLLIDER NOW, THE MESH SHORTLY --------------------------
    //
    // What you can WALK INTO is updated on this frame, because it is cheap
    // and because being stopped by stone that is no longer there is felt
    // immediately. What you can SEE is queued -- see Remesher, and the
    // measurements in the note above it. The instance keeps drawing its
    // previous mesh for a frame or two, which nobody has ever noticed,
    // because the thing that makes a blow feel like it landed is the chunk
    // flying at you and that is meshed from the spoil and appears now.
    const auto hT2 = std::chrono::steady_clock::now();
    refitSolid(c, so, t, d);
    const double hRefit = msSince(hT2);
    const auto hT3 = std::chrono::steady_clock::now();

    ++d.seq;
    // SMALL ONES STAY ON THE FRAME. A pebble meshes in a tenth of a
    // millisecond, and going through a worker for that would only add a
    // frame of latency to the one case that never needed it.
    if (size_t(t.sx) * size_t(t.sy) * size_t(t.sz) <= kInlineMeshVox) {
        const VoxMesh mesh = meshVolume(d.vol, t.sx, t.sy, t.sz, VOXEL_M);
        adoptMesh(&c, key, d, mesh);
    } else {
        Remesher::Job j;
        j.key = key;
        if (const std::vector<uint32_t> *six = solidIndexOf(t)) {
            j.ix = t.solidIx;   // a byte per wood voxel, not the 33 MB box
            j.mats.resize(six->size());
            for (size_t k = 0; k < six->size(); ++k) j.mats[k] = d.vol[(*six)[k]];
        } else
            j.vol = d.vol;   // a copy: the volume keeps being edited behind it
        j.sx = t.sx;
        j.sy = t.sy;
        j.sz = t.sz;
        j.seq = d.seq;
        remesh_.submit(std::move(j));
    }
    const double hMesh = msSince(hT3);
    const auto hT4 = std::chrono::steady_clock::now();
    rebuildTlas();
    if (hitTiming())
        std::printf("  hit      model %d.%d  %d x %d x %d (%.1f M voxels): copy %.1f  hangers %.1f  refit %.1f  "
                    "mesh/submit %.1f  tlas %.1f ms\n",
                    int(so.modelKind), int(so.modelIndex), t.sx, t.sy, t.sz,
                    double(t.sx) * t.sy * t.sz / 1e6, hCopy, hHang, hRefit, hMesh, msSince(hT4));
    return true;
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
    levelGrounded_.assign(levelVol_.size(), false);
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
    std::vector<size_t> stack;
    long long n = 0;
    for (int z = 0; z < SZ; ++z)
        for (int x = 0; x < SX; ++x) {
            if (!solid(x, 0, z) || levelGrounded_[idx(x, 0, z)]) continue;
            stack.clear();
            stack.push_back(idx(x, 0, z));
            levelGrounded_[idx(x, 0, z)] = true;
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
    std::vector<uint8_t> claimed(levelVol_.size(), 0);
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
    std::unordered_set<uint32_t> seen;
    std::vector<int> stack;
    stack.push_back(int(idx(cx, sy, cz)));
    seen.insert(uint32_t(idx(cx, sy, cz)));
    int n = 0;
    while (!stack.empty()) {
        const int k = stack.back();
        stack.pop_back();
        ++n;
        if (n > maxVox) return 0;   // structure, not a hanger
        const int y = int(size_t(k) / (size_t(SX) * size_t(SZ)));
        const int rem = int(size_t(k) % (size_t(SX) * size_t(SZ)));
        const int z = rem / SX, x = rem % SX;
        if (y == 0) return 0;       // it reaches the foundation
        for (const auto &nb : kNb) {
            const int ax = x + nb[0], ay = y + nb[1], az = z + nb[2];
            if (!solid(ax, ay, az)) continue;
            const uint32_t nk = uint32_t(idx(ax, ay, az));
            if (seen.count(nk)) continue;
            seen.insert(nk);
            stack.push_back(int(nk));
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
