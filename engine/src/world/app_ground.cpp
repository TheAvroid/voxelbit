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
        std::fflush(stdout);
    }
}

auto ForestApp::wideWalkWorld(float reachM) -> WalkWorld {
    world_.collidersNear(player_.pos, reachM, &wideSolids_, /*withToolOnly=*/true);
    // ...AND THE STREAMED WOOD'S TRUNKS (user 2026-10-12: "the bullets are not taking chunks out of the environment
    // like it was done in v1.6"): the rounds and the arrows fly in THIS world, and it held only the chunk colliders --
    // none on the streamed map -- so every shot went through every Tahoe tree. walkWorld has always added them (6 m);
    // World::streamSolidsNear is the bodies' own: the trunks, a worked tree's carved voxels on it
    if (clip_.ok) {
        const size_t n0 = wideSolids_.size();
        world_.streamSolidsNear(player_.pos, reachM, &wideSolids_);
        for (size_t q = n0; q < wideSolids_.size(); ++q) world_.decorateSwingTree(wideSolids_[q]);   // (leaves and boughs)
    }
    // ...AND THE BOULDERS (user 2026-10-12: "the bullet needs to take chunks out of everything") -- carvable as the
    // trees are; here only: the walk keeps standing on their voxel tops (ClipGround::bodyTopVox)
    if (clip_.ok && trees_.ok)
        trees_.rocksNear(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), reachM,
                         clip_.originX, clip_.originZ, clip_.datumY, &wideSolids_);
    // ...AND THE SHRUBS, as bushes (user 2026-10-13: "shrubs should be hittable though?"): Solid::toolOnly -- the fist
    // and every tool bite them, the walk and the bodies never meet them; a bitten one is its own voxels (decorate)
    if (clip_.ok && trees_.ok) {
        const size_t n0 = wideSolids_.size();
        trees_.shrubsNear(clip_.originX + double(player_.pos.x), clip_.originZ + double(player_.pos.z), reachM, clip_.originX,
                          clip_.originZ, &wideSolids_);
        for (size_t q = n0; q < wideSolids_.size(); ++q) world_.decorateStreamSolid(wideSolids_[q]);
    }
    if (world_.levelOn()) {
        Solid lv;
        if (world_.levelSolid(&lv)) wideSolids_.push_back(lv);
    }
    WalkWorld w;
    w.terrain = (world_.levelOn() || (world_.terrain.groundless && !world_.terrain.groundTopVox)) ? nullptr : &world_.terrain;   // no ground: see VoxelTerrain::groundless   // see walkWorld
    w.edits = &world_.editStore();
    w.solids = wideSolids_.data();
    w.solidCount = int(wideSolids_.size());
    return w;
}

auto ForestApp::walkWorldWithLife() -> WalkWorld {
    WalkWorld w = walkWorld();
    if (gLifeIgnoresPlayer || player_.dead) return w;   // (cinema walks through, as the life cannot see it)
    const size_t n0 = solids_.size();
    // EACH ANIMAL A ROW OF PILLARS DOWN ITS OWN SPINE (user 2026-10-13: "the hitboxes are broken on the life when colliding
    // with the player"): a Solid without voxels is an ellipse in a WORLD-axis box, so the first cut -- the drawn box's
    // world bounds, and those turned a second time (flyerBox's half is already |m| * h) -- gave a deer at 45 degrees a
    // circle twice its width and swapped a sideways one's length for its breadth. Now the box as it is turned
    // (flyerAxes): its longer level half axis is the spine, its other the half width, and round pillars that wide
    // stand along the spine end to end -- one for a rabbit, three or four for a deer, its heading whatever it is.
    for (const auto &band : {std::pair<int, int>{kMarchSlot0, kMarchSlots}, std::pair<int, int>{kBunnySlot0, kBunnySlots}})
        for (int s = band.first; s < band.first + band.second; ++s) {
            Vec3 mid, ax[3];
            if (!world_.flyerAxes(s, &mid, ax)) continue;
            const float dx = mid.x - player_.pos.x, dz = mid.z - player_.pos.z;
            if (dx * dx + dz * dz > 8.0f * 8.0f) continue;
            // the two level half axes (the model's x and z) and the height (its up)
            const float lx = std::sqrt(ax[0].x * ax[0].x + ax[0].z * ax[0].z), lz = std::sqrt(ax[2].x * ax[2].x + ax[2].z * ax[2].z);
            const float ey = std::fabs(ax[0].y) + std::fabs(ax[1].y) + std::fabs(ax[2].y);
            const Vec3 &spineV = lx >= lz ? ax[0] : ax[2];
            const float spine = std::max(lx, lz), halfW = std::min(lx, lz);
            if (spine < 0.12f) continue;   // (an ant-sized thing is stepped over)
            // ON YOUR LEVEL: a pillar is a wall at every height (see Solid), so an animal up a tree or down a bank is left out
            if (std::fabs((mid.y - ey) - player_.pos.y) > 1.5f) continue;
            // (its BODY: a little inside the box -- a box round legs, a tail, a neck is air at its edges)
            const float r = std::max(0.1f, 0.85f * halfW);
            const float ux = spineV.x / std::max(spine, 1e-4f), uz = spineV.z / std::max(spine, 1e-4f);
            const float reach = std::max(0.0f, 0.9f * spine - r);   // the end pillars' middles, out from the box's
            const int n = 1 + int(std::ceil(reach / r));             // pillars a radius apart: no gap a body slips through
            for (int k = 0; k < n; ++k) {
                const float f = n > 1 ? -reach + 2.0f * reach * float(k) / float(n - 1) : 0.0f;
                Solid so;
                so.cx = mid.x + ux * f, so.cz = mid.z + uz * f;
                // ...NOT ONE YOU ARE ALREADY IN: an animal that walked into you would wall you in on every side (each step
                // out tests as inside it too) -- you step out of it, you never step into it
                const float px = player_.pos.x - so.cx, pz = player_.pos.z - so.cz, rr = r + player_.halfWidth;
                if (px * px + pz * pz < rr * rr) continue;
                so.hx = so.hz = r;
                so.top = mid.y + ey;
                so.baseY = mid.y - ey;
                so.standable = false;
                solids_.push_back(so);
            }
        }
    if (solids_.size() != n0) {   // (the vector may have moved)
        w.solids = solids_.data();
        w.solidCount = int(solids_.size());
    }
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
        for (size_t q = t0; q < solids_.size(); ++q) world_.decorateStreamSolid(solids_[q]);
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

}  // namespace v2
