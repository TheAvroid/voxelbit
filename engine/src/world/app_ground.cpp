// ---------------------------------------------------------------------------
// app_ground.cpp -- the BODIES of the ForestApp methods declared in world/app_ground.inl.
//
// The class is still declared in platform/app.h with world/app_ground.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

namespace v2 {

void ForestApp::stepLoose(float dt) {
    simMs_ += double(dt) * 1000.0;
    // ...AND THE TURNED EARTH GROWS BACK OVER. v1'''s tillRevert, on the
    // same clock the rest of the loose world runs on -- it is the same kind
    // of thing: a change to the static world with a lifetime on it. Costs
    // one compare while nothing is tilled, which is nearly always.
    // -- ...AND ANY SEED THAT WAS IN IT COMES BACK OUT ------------------
    //
    // (user 2026-09-14: "when the tilled grass turns back to dirt/grass,
    // have the planted seeds pop out of the ground and start levitating".)
    //
    // A DROP, WHICH IS WHAT LEVITATING ALREADY IS IN THIS ENGINE. Drops
    // hover for kDropRestSec and are absorbed by walking over them, so a
    // seed that did not take is a seed you can pick up and try somewhere
    // wetter -- which is the whole of what the ask wants and needed no new
    // kind of object.
    //
    // World SAYS WHERE AND app.h SPILLS, because the drop pool is not the
    // world's to reach into. Same split as the spoil, one file over.
    seedsBack_.clear();
    world_.tillRevert(simMs_ * 0.001, &seedsBack_);
    if (!seedsBack_.empty() && seedsTool_ >= 0) {
        const Tool &st = held_.tool(seedsTool_);
        if (!st.models.empty())
            for (size_t k = 0; k < seedsBack_.size(); ++k)
                drops_.spill(seedsTool_, st.models[0], st.sx, st.sy, st.sz, seedsBack_[k],
                             float(k) * 1.7f);
    }
    if (physics_.available()) {
        hStart();
        lapBegin();
        // REBUILT WHEN THE GROUND MOVES, not only when the player does.
        // A dig changes the shape of the floor under everything that is
        // falling, and the patch is the only copy of it the solver has.
        maybeRebuildGroundPatch();
        lap(kLapGround);
        physics_.step(dt);
        lap(kLapSolver);
        hPhys_ += hStop();
        // Gathered ONCE for the whole band rather than per body: walkWorld
        // runs collidersNear, and asking it per chip per frame would be the
        // expensive part of a feature that is otherwise nearly free.
        // THE ROCKS ARE NOT HULLS ANY MORE. What a loose piece falls
        // against is built where the piece is, off the damaged voxels, and
        // has the hole in it -- see World::buildWindow. A hull of the whole
        // boulder standing beside that would put back exactly the shape
        // that buried every previous version of the chunk.
        // Gathered ONCE for the whole band: walkWorld runs collidersNear,
        // and asking it per chip per frame would be the expensive part of
        // a feature that is otherwise nearly free.
        hStart();
        const WalkWorld ww = walkWorld();
        world_.absorbPaused = player_.dead;   // (dead: their own meat stays put -- World::absorbPaused)
        world_.updateDebris(
            physics_, player_.eyePosition(), simMs_,
            [&](float x, float z) {
                // Terrain alone: the one floor nothing may ever be under.
                // ...AND IT HAS THE HOLES IN IT, for the same reason the
                // walk does now -- a chip that falls into a pit must not be
                // shoved back out of it by a floor the generator remembers
                // and the world no longer has.
                // ...AND THE LEVEL IS NOT HANDLED HERE ANY MORE.
                // It used to return levelGroundM(x, z) -- the top of the
                // column -- which indoors is the ROOF and teleported every
                // chip onto it. That question cannot be answered from
                // (x, z) alone, so updateDebris asks the level itself now,
                // downward from the body. See World::levelFloorBelowM.
                // ...WITHOUT THE BOULDERS' TOPS: a body lies on the stone in its window, not on the walk's
                // column over it (VoxelTerrain::bodyGroundTopVox)
                if (world_.terrain.bodyGroundTopVox && !world_.levelOn())
                    return float(world_.terrain.bodyGroundTopVox(int(floorf(x / VOXEL_M)), int(floorf(z / VOXEL_M))) + 1) * VOXEL_M;
                return walkGroundM(ww, x, z);
            });
        world_.flushDebrisInstances();
        lap(kLapDebris);
        hDebris_ += hStop();   // --fell-live reads it
        // -- WHATEVER A FELLED TREE WAS CARRYING, FALLING -----------------
        //
        // See World::dropHangers. A fruit becomes a pickable fruit while the
        // drops have a free slot -- the same spill a shot-down one makes --
        // and a falling body after that, so a laden oak does not push the
        // player's own dropped kit out of the drops' eight slots.
        {
            Vec3 fa{0.0f, 0.0f, 0.0f};
            int fk = 0, nth = 0, asBodies = 0;
            while (world_.takeFallenFruit(&fa, &fk)) {
                const int slot = (fk == 1) ? orangeTool_ : appleTool_;
                const bool room = drops_.count() < kDropSlots;
                if (slot >= 0 && room && !held_.tool(slot).models.empty()) {
                    const Tool &t = held_.tool(slot);
                    drops_.spill(slot, t.models[0], t.sx, t.sy, t.sz, fa,
                                 float(nth) * 2.39996f);   // the golden angle apart
                } else {
                    world_.spawnFruitBody(physics_, fa, fk, simMs_);
                    ++asBodies;
                }
                ++nth;
            }
            if (nth > 0) {
                std::printf("  fell     %d fruit came down with the tree: %d to pick up, "
                            "%d as bodies (the drops were full)\n",
                            nth, nth - asBodies, asBodies);
                std::fflush(stdout);
            }
        }
    }
}

void ForestApp::rebuildGroundPatch(bool recentre) {
    const int n = kGroundPatchCols;
    const int step = kGroundPatchStep;
    const bool keep = !recentre && groundHave_ &&
                      groundPatch_.size() == size_t(n) * size_t(n);
    const int i0 = keep ? groundI0_
                        : int(std::floor(player_.pos.x / VOXEL_M)) - (n / 2) * step;
    const int j0 = keep ? groundJ0_
                        : int(std::floor(player_.pos.z / VOXEL_M)) - (n / 2) * step;
    groundPatch_.resize(size_t(n) * size_t(n));
    // THE MEMO IS THE WHOLE COST HERE. heightVox is several octaves of
    // noise; asked cold, 16 384 columns is a chunk's worth of meshing on
    // the frame the player crosses the boundary. The memo is what the
    // chunk mesher uses for the same reason -- i on the inside, so a
    // lattice cell is reused across a run of columns.
    // ...AND IT HAS THE HOLES IN IT. See World::groundPatch: sampled
    // from heightVox alone this floor had a lid over every pit the player
    // had dug, and anything born under that lid was thrown out of it.
    // -- ONLY THE PART THAT MOVED, WHEN THE PATCH HAS NOT ---------------
    //
    // (user 2026-09-17: "keep pursuing the hoe glitch".)
    //
    // A hoe bite changes seven cells by seven and this re-sampled 25,600,
    // because the dirty FLAG could not say where. World::markGroundDirty
    // records the box now, so the common case -- standing and tilling,
    // where the patch origin does not move at all -- re-samples the bite
    // and leaves the rest of groundPatch_ alone.
    //
    // THE ORIGIN IS THE WHOLE PRECONDITION. A partial sample is only valid
    // OVER the previous one, so the moment the player walks far enough to
    // move i0/j0 the array means something else and the box is worthless:
    // that run has to be a full one. Same when nothing is pending, which is
    // the groundCovers path that gets here without an edit at all.
    int bi0 = 0, bj0 = 0, bi1 = 0, bj1 = 0;
    const bool box = world_.groundDirtyBox(&bi0, &bj0, &bi1, &bj1);
    const bool partial = box && groundHave_ && i0 == groundI0_ && j0 == groundJ0_;
    const auto gt0 = std::chrono::steady_clock::now();
    if (partial)
        world_.groundPatch(groundPatch_.data(), n, i0, j0, step, bi0, bj0, bi1, bj1);
    else
        world_.groundPatch(groundPatch_.data(), n, i0, j0, step);
    groundI0_ = i0;
    groundJ0_ = j0;
    groundHave_ = true;
    const auto gt1 = std::chrono::steady_clock::now();
    world_.takeGroundDirty();
    physics_.setGroundPatch(groundPatch_.data(), n, i0, j0, VOXEL_M, step);
    if (opt_.hitch) {
        const auto gt2 = std::chrono::steady_clock::now();
        std::printf("  [ground] %s sample %.2f ms   physx %.2f ms\n",
                    partial ? "part" : "FULL",
                    std::chrono::duration<double, std::milli>(gt1 - gt0).count(),
                    std::chrono::duration<double, std::milli>(gt2 - gt1).count());
        // (no flush: with the output going to a log file the flush itself was measured as a 50-70 ms frame -- the
        //  "ground patch" spikes of a --hitch flight, 2026-11-15, neither timer above holding any of it)
    }
}

auto ForestApp::wideWalkWorld(float reachM) -> WalkWorld { return walkWorldRound(player_.pos, reachM, &wideSolids_); }

// ...ROUND ANY POINT, into its own list (a stuck shaft's footing -- see Arrows::footingWorld)
auto ForestApp::walkWorldRound(const Vec3 &c, float reachM, std::vector<Solid> *out) -> WalkWorld {
    world_.collidersNear(c, reachM, out, /*withToolOnly=*/true);
    // ...AND THE STREAMED WOOD'S TRUNKS (user 2026-10-12: "the bullets are not taking chunks out of the environment
    // like it was done in v1.6"): the rounds and the arrows fly in THIS world, and it held only the chunk colliders --
    // none on the streamed map -- so every shot went through every Tahoe tree. walkWorld has always added them (6 m);
    // World::streamSolidsNear is the bodies' own: the trunks, a worked tree's carved voxels on it
    if (clip_.ok) {
        const size_t n0 = out->size();
        world_.streamSolidsNear(c, reachM, out, /*plants=*/false);   // (the shrubs come below, as bushes)
        for (size_t q = n0; q < out->size(); ++q) world_.decorateSwingTree((*out)[q]);   // (leaves and boughs)
    }
    // ...AND THE BOULDERS (user 2026-10-12: "the bullet needs to take chunks out of everything") -- carvable as the
    // trees are; here only: the walk keeps standing on their voxel tops (ClipGround::bodyTopVox)
    if (clip_.ok && trees_.ok)
        trees_.rocksNear(clip_.originX + double(c.x), clip_.originZ + double(c.z), reachM,
                         clip_.originX, clip_.originZ, clip_.datumY, out);
    // ...AND THE SHRUBS, as bushes (user 2026-10-13: "shrubs should be hittable though?"): Solid::toolOnly -- the fist
    // and every tool bite them, the walk and the bodies never meet them; a bitten one is its own voxels (decorate)
    if (clip_.ok && trees_.ok) {
        const size_t n0 = out->size();
        trees_.shrubsNear(clip_.originX + double(c.x), clip_.originZ + double(c.z), reachM, clip_.originX,
                          clip_.originZ, out);
        for (size_t q = n0; q < out->size(); ++q) world_.decorateStreamSolid((*out)[q]);
    }
    if (world_.levelOn()) {
        Solid lv;
        if (world_.levelSolid(&lv)) out->push_back(lv);
    }
    // ...AND [B]'S PLACED CABINS (user 2026-10-31: "arrows go straight through the cabin. fix this"): walkWorld has them
    // (6 m round the body) but this wide world -- the arrows', the rounds', a stuck shaft's footing -- did not
    houseSolids(out, reachM, &c);
    // ...AND THE MAP EDITOR'S OBJECTS AND THE CAR (fps.bat, user 2026-11-12: "everything should have a hitbox") -- rounds,
    // arrows and the bot's sight meet them (player/app_mapedit.cpp)
    editSolids(out, reachM, c, true);
    bridgeSolids(out, reachM, c);   // ...and the map's bridges (world/app_bridge.cpp)
    WalkWorld w;
    w.terrain = (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) ? nullptr : &world_.terrain;   // no ground: see VoxelTerrain::groundless   // see walkWorld
    w.edits = &world_.editStore();
    w.solids = out->data();
    w.solidCount = int(out->size());
    return w;
}

auto ForestApp::walkWorld() -> WalkWorld {
    world_.collidersNear(player_.pos, 6.0f, &solids_, /*withToolOnly=*/true);
    // THE LIDAR TREES' TRUNKS (world/treestream.h): solid, as v1.6's trees are
    if (clip_.ok) {
        const size_t t0 = solids_.size();
        trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 6.0f, clip_.originX, clip_.originZ,
                          clip_.datumY, &solids_);
        // ...a worked one's swing marches its carved voxels (World::decorateStreamSolid)
        // ...AND AN UNTOUCHED ONE ITS KIND'S OWN VOXELS (user 2026-10-19: "give the trees wood hitboxes that collide with
        // the player. the hitboxes of the wood of the tree needs to be very accurate. the hitbox needs to hug the
        // voxels"): without them blockedAt fell back to the trunk's circle (trunksNear's t.r, sky-high). With them it is
        // solidBoxWood on foot -- trunk and boughs stop you at the bark, the leaves are pushed through -- and
        // solidBoxTrunk in the air. The bullets' pristine copy (decorateSwingTree), cached a kind
        for (size_t q = t0; q < solids_.size(); ++q) world_.decorateSwingTree(solids_[q]);
        // ...AND THE MUSHROOMS, bouncy as v1.6's were (TreeStream::mushroomsNear)
        trees_.mushroomsNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 6.0f, clip_.originX, clip_.originZ, &solids_);
    }
    // THE LEVEL IS NOT IN A CHUNK, so collidersNear cannot find it: that
    // walk goes through the resident chunk map and this building is four
    // kilometres from the nearest chunk and 640 m over it. One solid,
    // appended by hand, which is the whole of the level's physics -- see
    // World::levelSolid and Solid::interior.
    if (world_.levelOn()) {
        Solid lv;
        if (world_.levelSolid(&lv)) solids_.push_back(lv);
    }
    // ...AND [B]'S PLACED COTTAGES, buildings the same way (ForestApp::houseSolids)
    houseSolids(&solids_, 6.0f);
    // ...AND THE MAP EDITOR'S OBJECTS AND THE CAR, stood on and walked into (not while flying in the editor; not the car
    // you sit in)
    if (!editOn_) editSolids(&solids_, 6.0f, player_.pos, !car_.on);
    // ...AND THE MAP'S BRIDGES, stood on as a building's floor (world/app_bridge.cpp)
    bridgeSolids(&solids_, 6.0f, player_.pos);
    // ...AND THE BOATS ON THE WATER, their decks stood on, their hulls walls (player/app_car.cpp)
    if (!world_.levelOn()) vehicleDeckSolids(&solids_, 6.0f);
    // ...AND THE CAVES, the same (ForestApp::caveSolids)
    caveSolids(&solids_, 6.0f);
    WalkWorld w;
    // -- NO WOOD UNDER THE ARCADE (user 2026-09-29: "in the arcade, im
    //    still spawning on top of the invisible cieling") ----------------
    // The note above assumed the level floats 640 m over the wood; the
    // joined world's exterior plain now stands at ~649 m under it, 8 m ABOVE
    // Nuketown's floor (641 m) -- an invisible sheet of wood ground the walk
    // stood you on. In the level the level is the whole ground.
    w.terrain = (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) ? nullptr : &world_.terrain;   // no ground: see VoxelTerrain::groundless
    // ...AND WHERE THE HOLES ARE. The ground is the generator plus the
    // edits, and a swing that asked only the first could not see a pit it
    // had dug a moment ago -- see TerrainProbe.
    w.edits = &world_.editStore();
    w.solids = solids_.data();
    w.solidCount = int(solids_.size());
    // REFILLED EVERY CALL: 256 lookups, and a model set loaded mid-game
    // (the level, the editor's stage) adds classified ids.
    for (int q = 0; q < 256; ++q) foliageIds_[q] = world_.palette.isFoliage(uint8_t(q)) ? 1 : 0;
    w.foliage = foliageIds_;
    return w;
}

// THE LIFE AS WALLS, VOXEL FOR VOXEL -- see walkWorldWithLife
namespace {
struct LifeWallCtx {
    const World *world;
    const std::vector<int> *slots;
};
int lifeWallIn(const void *ctx, float x, float z, float feetY, float headY, float w) {
    const LifeWallCtx &c = *static_cast<const LifeWallCtx *>(ctx);
    const Vec3 lo(x - w, feetY, z - w), hi(x + w, headY, z + w);
    int n = 0;
    for (int s : *c.slots) {
        Vec3 mid, half;
        if (!c.world->flyerBox(s, &mid, &half)) continue;
        if (mid.x + half.x < lo.x || mid.x - half.x > hi.x || mid.z + half.z < lo.z || mid.z - half.z > hi.z ||
            mid.y + half.y < lo.y || mid.y - half.y > hi.y)
            continue;   // (its drawn box misses: no voxel of it can be in)
        n += c.world->flyerBoxCount(s, lo, hi, 1 << 20);
    }
    return n;
}
}  // namespace

auto ForestApp::walkWorldWithLife() -> WalkWorld {
    WalkWorld w = walkWorld();
    lifeWalls_.clear();
    if (gLifeIgnoresPlayer || player_.dead) return w;   // (cinema walks through, as the life cannot see it)
    // the ground life: the rabbits, the marchers (deer, bears, wolves, the farm ...) and the critters
    for (const auto &band : {std::pair<int, int>{kBunnySlot0, kBunnySlots}, std::pair<int, int>{kMarchSlot0, kMarchSlots},
                             std::pair<int, int>{kCritterSlot0, kCritterSlots}})
        for (int s = band.first; s < band.first + band.second; ++s) {
            Vec3 mid, half;
            if (!world_.flyerBox(s, &mid, &half)) continue;
            const float dx = mid.x - player_.pos.x, dz = mid.z - player_.pos.z;
            if (dx * dx + dz * dz > 8.0f * 8.0f) continue;
            // (an ant, a ladybug: stepped on, not walked into)
            // ...AND EVERY SMALL ANIMAL (user 2026-10-21: "dont let the player collide with the smaller animals/life"):
            // under kLifeWallMinTallM drawn -- a rabbit, a hen, a fox, a raccoon, a frog -- you walk through; the deer,
            // elk, horses, bears and moose stay walls
            static constexpr float kLifeWallMinTallM = 1.0f;
            if (2.0f * half.y < kLifeWallMinTallM) continue;
            // (the horse you are riding: you are on it, not in it)
            if (bunnies_.ridden() >= 0 && s == kMarchSlot0 + bunnies_.ridden()) continue;
            // (one you are already in stays a wall: the walk lets you step OUT of it, by depth -- Player::moveAxis --
            //  and pushOutOfLife moves you out; leaving it out here was how a bear became walk-through)
            lifeWalls_.push_back(s);
        }
    // ...AND THE BOT AND THE OTHER PLAYERS (user 2026-11-01: "make sure that the bot has a hitbox compared to the player.
    // make sure players have hitboxes between eachother"): their bodies' limbs are walls the same way, voxel for voxel.
    // Each other player's own game does the same with yours (your body is a peer there), so it holds both ways
    const auto bodyWalls = [&](int slot0) {
        for (int s = slot0; s < slot0 + kPlayerBodySlots; ++s) {
            Vec3 mid, half;
            if (!world_.flyerBox(s, &mid, &half)) continue;
            const float dx = mid.x - player_.pos.x, dz = mid.z - player_.pos.z;
            if (dx * dx + dz * dz <= 8.0f * 8.0f) lifeWalls_.push_back(s);
        }
    };
    // ...AND THE VEHICLE YOU ARE NOT IN (user 2026-11-17: "the boat should have a hitbox to the player so the player cant
    // stand on it" -> "same goes for the plane and jet and any future vehicle" -> "Im still clipping through the boat"):
    // its body's own voxels, a wall as an animal is. The first try was a row of circle solids down the hull -- and the
    // walk lets a body already IN a solid step anywhere (Player::moveAxis's `stuck`), so once a shoulder was in one
    // circle the chain of them let you walk the boat's length. A life wall lets a step only go OUT of it, by depth, and
    // pushOutOfLife moves you clear. Every kind: the car, the boat, the planes, whatever is added later
    if (car_.placed && car_.world && !car_.on && car_.shown) {
        Vec3 mid, half;
        if (world_.flyerBox(kCarSlot0, &mid, &half)) {
            const float dx = mid.x - player_.pos.x, dz = mid.z - player_.pos.z;
            const float reach = std::max(half.x, half.z) + 8.0f;
            if (dx * dx + dz * dz <= reach * reach) lifeWalls_.push_back(kCarSlot0);
        }
    }
    if (bot_.on) bodyWalls(kBotSlot0);
    for (int z = 0; z < kZombieMax; ++z)   // (the zombies too -- you cannot walk through one)
        if (zombies_[z].on && zombies_[z].deadUntilMs < 0.0) bodyWalls(kZombieSlot0 + z * kPlayerBodySlots);
    for (const NetPeer &p : peers_)
        if (p.slot >= 0 && p.drawn) bodyWalls(kNetSlot0 + p.slot * kPlayerBodySlots);
    if (lifeWalls_.empty()) return w;
    static LifeWallCtx ctx;
    ctx.world = &world_;
    ctx.slots = &lifeWalls_;
    w.lifeIn = &lifeWallIn;
    w.lifeCtx = &ctx;
    return w;
}

// AN ANIMAL THAT WALKS INTO YOU MOVES YOU (user 2026-10-19, the bear walked through): after the step, a body left in
// an animal's voxels -- it stepped into you, or a pose put a leg in you -- is moved straight out, away from the ones it
// is in, to the nearest spot clear of them that is not in a tree or a wall. A bear shoulders you aside; it is never
// a thing you end up inside, and so never one you walk through.
void ForestApp::pushOutOfLife(const WalkWorld &w) {
    if (!w.lifeIn || player_.fly || player_.dead) return;
    const float tall = player_.eyeHeight(), hw = player_.halfWidth, y = player_.pos.y;
    const auto depth = [&](float x, float z) { return w.lifeIn(w.lifeCtx, x, z, y + 0.05f, y + tall, hw); };
    if (depth(player_.pos.x, player_.pos.z) == 0) return;
    const Vec3 lo(player_.pos.x - hw, y + 0.05f, player_.pos.z - hw), hi(player_.pos.x + hw, y + tall, player_.pos.z + hw);
    float ax = 0.0f, az = 0.0f;
    for (int s : lifeWalls_) {
        Vec3 mid;
        if (!world_.flyerBodyMid(s, &mid) || !world_.flyerBoxBody(s, lo, hi)) continue;
        const float dx = player_.pos.x - mid.x, dz = player_.pos.z - mid.z, l = std::sqrt(dx * dx + dz * dz);
        if (l > 1e-3f) ax += dx / l, az += dz / l;
        else ax += 1.0f;
    }
    const float l = std::sqrt(ax * ax + az * az);
    if (l < 1e-4f) return;
    ax /= l, az /= l;
    // straight away first, then fanned 30 / 60 degrees either side -- whichever clears in the shortest move
    static const float kFan[5] = {0.0f, 0.5236f, -0.5236f, 1.0472f, -1.0472f};
    // (to 3 m, not 1: a boat's hull is 3.5 m across -- a body dropped onto its deck is clear of it only past its side)
    for (float d = 0.02f; d <= 3.0f; d += d < 1.0f ? 0.02f : 0.05f)
        for (float f : kFan) {
            const float c = cosf(f), s = sinf(f);
            const float x = player_.pos.x + (ax * c - az * s) * d, z = player_.pos.z + (ax * s + az * c) * d;
            if (depth(x, z) == 0 && !player_.blocked(w, x, z)) {
                player_.pos.x = x, player_.pos.z = z;
                return;
            }
        }
}

}  // namespace v2
