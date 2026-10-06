// ---------------------------------------------------------------------------
// world_build.cpp -- World's synchronous builds, generated models, the trees.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

void World::loadModelSet(const std::vector<std::string> &paths, std::vector<ModelTemplate> *out,
                      bool multiModel, bool quiet, uint32_t mossSeed,
                      bool perches, int upscale,
                      // Every colour these models actually use, for the caller
                      // that wants to paint something else in the same stone.
                      std::vector<std::array<uint8_t, 4>> *colourSink,
                      // NON-ZERO REPLACES THIS MODEL'S GREENS with that
                      // material instead of minting palette entries for them.
                      // A flower's stem is grass, and saying so here means it
                      // wears the grass RAMP -- the same six shades, picked per
                      // voxel on the device -- rather than one authored green
                      // that matches nothing it is standing in.
                      uint8_t stemId,
                      // ...AND THIS ONE IS LAST FOR A REASON. Inserting it into
                      // the middle of this list renumbered every positional
                      // argument after it, and the rock loaders pass colourSink
                      // and stemId positionally -- which the compiler caught,
                      // but only because the types happened to disagree.
                      bool solidify,
                      // ...AND SO IS THIS ONE, for the same reason. See above.
                      //
                      // HOW HARD THIS SET FOLDS ITS COLOURS ONTO THE TABLE.
                      // Zero is what every set shipped with: each colour gets
                      // its own entry, subject only to the quantised bucket
                      // forModelColor already dedupes on. Non-zero lets a colour
                      // SHARE an entry already in the table within that
                      // distance.
                      //
                      // ONLY THE OAK PASSES ONE, and only because the table has
                      // no room -- see the note at its call. Folding is not free
                      // and it is not a default: a shared entry carries the
                      // MATERIAL of whatever minted it, so a set that folds is
                      // a set that has agreed to wear another's surface.
                      int matchTol,
                      // -- ...AND THE OTHER HALF OF stemId, 2026-09-19 -----
                      //
                      // (user: "make all the flowers in the cherry forest
                      //  pink", "make the mushrooms in the cherry forest pink.
                      //  keep the white base of the mushroom the same".)
                      //
                      // stemId catches a model's GREEN and hands it to a ramp.
                      // This catches its COLOUR -- the bloom of a flower, the
                      // cap of a mushroom -- and hands it to another, so the
                      // cherry wood's decorations are pink with no second set
                      // of .vox files existing anywhere.
                      //
                      // WHAT IT LEAVES ALONE IS THE POINT. The test is
                      // "chromatic, and not green", so a mushroom's white stem
                      // and a flower's grey are exactly as authored -- which is
                      // the ask in the user's own words.
                      //
                      // BY LUMINANCE over the set, the rule the crowns use --
                      // see tools/cherry_from_oak.py. A nearest-colour match
                      // would collapse every petal onto one pink.
                      //
                      // APPENDED, NOT INSERTED. See the two notes above about
                      // what putting a parameter in the middle of this list
                      // did to the rock loaders.
                      uint8_t bloomBase,
                      uint8_t bloomCount,
                      // ...AND WHICH RAMP THE MOSS ON THESE ROCKS IS GROWN
                      // FROM. See growMoss: the cherry wood's copy of the rock
                      // set passes mat::CPINK_0 and is otherwise the same load.
                      uint8_t mossBase,
                      // WHICH KIND OF 2x `upscale` MEANS. False duplicates
                      // every voxel into a 2x2x2 block (upscale2x) -- the same
                      // shape drawn coarser, which is what the big mushrooms
                      // want. True RESAMPLES the shape at the finer grain
                      // (revoxel2x), which is what "revoxelise it at 2x" means
                      // and what the cacti take. Appended, never inserted --
                      // see the two notes above about this list.
                      bool revoxel,
                      // -- IS THIS SET A CONIFER? ----------------------------
                      //
                      // (user 2026-09-20: "the cactus shrub pallete is
                      //  rendering the wrong color", "reload their color
                      //  palette completely".)
                      //
                      // TRUE FOR EVERY SET SINCE THIS FUNCTION WAS WRITTEN, and
                      // for a wood that is right: forModelColor's `conifer`
                      // turns any GREEN-DOMINANT colour into pine foliage --
                      // albedo x1.7, translucency 0.45, a floor under the blue
                      // -- which is what stops a needle crown reading as a
                      // black mass under its own shadow.
                      //
                      // A CACTUS IS NOT A CONIFER. Its authored greens are
                      // olive (106,123,46 down to 83,107,36 -- read out of the
                      // .vox), and the needle treatment lifts them into a pale,
                      // washed green that matches nothing in the file. That is
                      // the "wrong colour", and it is not the palette being
                      // stale: the art has no black and no pale green in it.
                      //
                      // APPENDED, NOT INSERTED -- see the two notes above.
                      bool conifer) {
    // -- TOLERANCE REUSE IS THE DEFAULT NOW --------------------------
    //
    // (user 2026-09-17, on adding the cherry forest and the desert:
    //  "ok go ahead and do tolerance reuse".)
    //
    // THE WORLD USED TO MINT EVERY SHADE IT ASKED FOR. This defaulted to 0
    // -- "zero for the world, which mints what it asks for" -- while the
    // LIFE band had been folding at kModelMatch for weeks. So the trees,
    // the rocks and the decor each took an entry per distinct authored
    // colour, and the 255-entry table filled up: it read 255 of 255 on the
    // build this landed in, with nothing left for another biome.
    //
    // v1 runs the SAME 256 ceiling with five biomes in it, and this is how:
    // its PAL_TOL reuses an entry that is already close enough rather than
    // minting a neighbour of it. MEASURED over v2's own .vox files, what
    // the world costs and what the cherry forest and the desert would add:
    //
    //     tol  0   world 205   + 80   -- over the ceiling
    //     tol 16   world 103   + 18   <- here
    //     tol 20   world  87   + 13
    //
    // kModelMatch RATHER THAN A SECOND NUMBER, because 16 is already the
    // engine's answer to "how close is the same colour" -- the flyer band
    // has used it since the life was imported. One constant is one thing to
    // tune.
    //
    // WHAT STILL MINTS EXACTLY: anything registered with `exact` -- the
    // held kit and the flyer band's own frames -- because that path takes
    // the exact key and never reaches the tolerance branch. And the private
    // materials (the firefly's glow, the sparks, the smoke) ask
    // resolveModelColor and PRINT how many entries share them, so if this
    // ever folds one of them onto the world the load line says so.
    // -- EVERY FILE READ BEFORE ANY IS PREPARED ----------------------
    //
    // (user 2026-09-20: "can you optimize the initial load time".)
    //
    // `models` used to live INSIDE this loop, so it held one file's worth
    // -- usually exactly one model. That is why the first attempt at
    // parallelising the voxel prep bought nothing: it started a thread pool
    // per FILE and handed it a single item. Measured, 2.03 s before and
    // 2.03 s after.
    //
    // Reading the whole set first gives the pool the whole set. The read
    // itself is 0.15 s for 148 models and is left serial, because it is I/O
    // against a warm page cache and is not where the time is.
    std::vector<VoxModel> models;
    for (const std::string &path : paths) {
        std::string err;
        // A GENERATED MODEL IS ASKED FOR BY NAME, like a file -- see
        // genModels_. Everything after this loop (solidify, palette fold,
        // perches, footprints) treats it exactly as it would the .vox.
        if (const auto g = genModels_.find(path); g != genModels_.end()) {
            if (multiModel) models.insert(models.end(), g->second.begin(), g->second.end());
            else if (!g->second.empty()) models.push_back(g->second.front());
            continue;
        }
        if (multiModel) {
            if (!voxLoadAll(path, &models, &err)) {
                if (!quiet) std::fprintf(stderr, "v2: %s\n", err.c_str());
                continue;
            }
        } else {
            const auto rA = std::chrono::steady_clock::now();
            VoxModel mo;
            const bool rOk = voxLoad(path, &mo, &err);
            loadReadMs_ += std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - rA).count();
            if (!rOk) {
                if (!quiet) std::fprintf(stderr, "v2: %s\n", err.c_str());
                continue;
            }
            models.push_back(std::move(mo));
        }
    }
    {
        // -- THE VOXEL WORK, ON EVERY CORE --------------------------
        //
        // (user 2026-09-20: "can you optimize the initial load time".)
        //
        // MEASURED FIRST. Of the 6.5 s this phase costs on a warm start,
        // toWorld is 0.45 and fillCavities is 1.53 -- two seconds of pure
        // per-model arithmetic over a set's worth of volumes, on one core.
        //
        // IT IS THE ONLY PART THAT CAN GO WIDE, and the reason is order.
        // Everything after this touches the SHARED palette, where "whatever
        // registers LAST is what you cannot see" ([[v2-palette-is-full]])
        // and markBirchStart depends on the exact model the loop is on. So
        // the parallel part stops where the palette begins: this runs the
        // models concurrently and the loop below consumes the results in
        // the order it always did, registering colours in the order it
        // always did. Nothing downstream can tell the difference.
        //
        // THE SET IS THE BATCH, not the whole world, which bounds the peak:
        // one set's assets are held at once rather than all 148 models'.
        // The pines are the biggest at about 107 MB.
        std::vector<VoxAsset> prepped(models.size());
        // Which palette entries each model wears -- read off the prepped
        // asset on the pool, where the palette loop below used to walk
        // every voxel of it on the load thread (1.4 GB of trees, ~1 s).
        std::vector<std::array<uint8_t, 256>> usedOf(models.size());
        {
            const auto vA = std::chrono::steady_clock::now();
            std::atomic<long long> fills{0};
            const int hw = int(std::thread::hardware_concurrency());
            const int nT = maxi(1, mini(hw > 0 ? hw - 1 : 3, int(models.size())));
            std::atomic<size_t> next{0};
            std::vector<std::thread> pool;
            for (int t = 0; t < nT; ++t)
                pool.emplace_back([&] {
                    for (;;) {
                        const size_t i = next.fetch_add(1);
                        if (i >= models.size()) return;
                        VoxAsset b = toWorld(models[i], 0, models[i].sx);
                        if (b.sx <= 0) { prepped[i] = std::move(b); continue; }
                        // NOT HOLLOW. See vox.h::fillCavities -- the gaps
                        // between a pine's branches are not cavities.
                        if (solidify) fills.fetch_add(fillCavities(&b));
                        // A COUNT, NOT A FLAG: each pass is 2x on a side.
                        for (int u = 0; u < upscale; ++u)
                            b = revoxel ? revoxel2x(b) : upscale2x(b);
                        usedOf[i].fill(0);
                        for (uint8_t v : b.a) usedOf[i][v] = 1;
                        prepped[i] = std::move(b);
                    }
                });
            for (std::thread &th : pool) th.join();
            solidVox += int(fills.load());
            loadVoxMs_ += std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - vA).count();
        }

        // IN BATCHES, THE PURE WORK IN PARALLEL (user 2026-09-27: "speed up
        // ... the initial loading screen"). The palette mapping stays serial --
        // it registers colours in load order into one shared table -- and so do
        // the upload and the BLAS, in the original order; the mesh, perches,
        // column tops, volume copy and collider are pure functions of one model
        // and ran one model at a time: ~6 s of the --tahoe boot. Batches of 16
        // keep the meshes held at once to a few hundred MB, not the whole set.
        struct LoadJob {
            VoxAsset a;
            std::vector<uint8_t> idOfEntry;
            std::vector<std::pair<uint8_t, MaterialLook>> priv;
            bool live = false;
            VoxMesh mesh;
            ModelTemplate t;
        };
        // 32, NOT 16 (2026-09-28, "make the game load faster"): the mesh pool
        // runs hw - 1 workers -- 27 on the i7-14700K this was measured on --
        // and a batch of 16 can never busy more than 16 of them, fewer once
        // the small models in it are done and the batch waits on its biggest.
        constexpr size_t kLoadBatch = 32;
        // PIPELINED (2026-09-28, "make the game load faster"): batch k+1 is
        // prepared on this thread and meshed on the pool WHILE batch k is
        // uploaded and built here -- the upload and the BLAS used to wait for
        // the next batch's meshing to finish, and the pool sat idle through
        // them. `pendingAhead` is how many of the batch in flight are still
        // to be pushed, so the birch-start test below sees the index the old
        // strictly-serial loop saw.
        size_t pendingAhead = 0;
        auto prepBatch = [&](size_t b0) {
        const size_t b1 = std::min(models.size(), b0 + kLoadBatch);
        std::vector<LoadJob> jobs(b1 - b0);
        for (size_t mi = b0; mi < b1; ++mi) {
            const VoxModel &mo = models[mi];
            VoxAsset a = std::move(prepped[mi]);
            if (a.sx <= 0) continue;
            // A COUNT, NOT A FLAG. Each pass is 2x on a side, so 8x the
            // voxels and about 4x the surface a mesher has to emit. One
            // pass is the large mushrooms and the mid stones; two is the
            // big five, which are meant to read as landmarks rather than
            // as rocks you walk past.
            // ...and the upscale passes already ran in the pool above.

            // ONLY THE ENTRIES THE MODEL USES. Registering all 255 of a
            // file's palette floods the shared table, and past 255
            // forModelColor returns AIR and real voxels stop being drawn.
            const auto pA = std::chrono::steady_clock::now();
            std::vector<uint8_t> idOfEntry(256, mat::AIR);
            // Decor and trees mint exactly too, and
            // what the wood cannot hold goes in this model's own table --
            // see World::privateModelEntry, which also explains why the
            // slot it picks has to agree with the wood about foliage.
            bool entryRefused[256] = {};
            std::vector<std::pair<uint8_t, MaterialLook>> priv;
            std::vector<bool> used(256, false);
            for (int e = 0; e < 256; ++e) used[size_t(e)] = usedOf[mi][size_t(e)] != 0;
            // The entries a bloom ramp will claim -- see bloomBase. Filled
            // by the loop below and ranked after it, because the rank of a
            // colour is a fact about the whole SET and not about the
            // colour: the darkest petal in this model is shade 0, and
            // which colour that is cannot be known until they are all in.
            std::vector<uint8_t> bloomWanted;
            // THE BIRCHES BEGIN HERE. loadPines() fills one vector with
            // both species -- pines below birchBase, birches at and above
            // it -- so this is the only moment the palette can be told
            // which greens belong to which wood. See markBirchStart.
            if (&pines_ == out && int(out->size() + pendingAhead) == mesher_.birchBase)
                palette.markBirchStart();
            for (int e = 1; e <= 255; ++e)
                if (used[e]) {
                    const std::array<uint8_t, 4> &pc = mo.pal[e - 1];
                    // Green-dominant is the stem and its leaves; the bloom
                    // is not, and keeps its authored colour -- unless a
                    // bloom ramp was handed in, which is the cherry wood.
                    const bool green = pc[1] > pc[0] && pc[1] > pc[2];
                    // CHROMATIC, by the same span test the stone ramp uses:
                    // a colour whose channels are close together is a grey,
                    // however light or dark, and a mushroom's stem is a
                    // grey. Anything under a third of its own maximum stays
                    // as authored, which is what keeps the white base white.
                    const int mx = maxi(maxi(pc[0], pc[1]), pc[2]);
                    const int mn = mini(mini(pc[0], pc[1]), pc[2]);
                    const bool chromatic = mx > 0 && (mx - mn) > mx / 3;
                    if (stemId != mat::AIR && green)
                        idOfEntry[e] = stemId;
                    else if (bloomBase != mat::AIR && chromatic && !green)
                        bloomWanted.push_back(uint8_t(e));
                    else if (privateOnly_) {
                        // A SET THAT TAKES NOTHING FROM THE WOOD: every
                        // colour is refused on purpose and minted into the
                        // model's own table below, the snap here being only
                        // the fallback that step overwrites. See
                        // loadChaparral for why.
                        idOfEntry[e] = palette.nearestModelColor(pc, 1 << 15);
                        entryRefused[e] = true;
                    }
                    else
                        // THE FOLIAGE LIFT IS NOT TOUCHED HERE. `conifer`
                        // stays true, so a green-dominant colour is still
                        // lifted 1.7x with a floor under its blue -- that
                        // is a deliberate art decision with measurements
                        // behind it (see forModelColor), not an accident of
                        // the tolerance. What changes is only whether the
                        // colour is APPROXIMATED onto a neighbour.
                        {
                            const int tol = World::exactModels() ? 0 : matchTol;
                            idOfEntry[e] = palette.forModelColor(
                                pc, conifer, /*exact=*/tol == 0, tol,
                                /*avoidFoliage=*/false, &entryRefused[e]);
                        }
                }

            // -- ...AND THE BLOOMS, RANKED DARK TO LIGHT ---------------
            //
            // The ramp is walked in the same order the colours are, which
            // is the rule tools/cherry_from_oak.py states for the crowns:
            // "the leaves are ranked by LUMINANCE and the ramp is walked in
            // the same order, dark to light, so the crown keeps its own
            // shading". A flower is three petal shades and a mushroom cap
            // is four; matching them by hue instead would put all of them
            // on one pink and flatten the model.
            //
            // FEWER COLOURS THAN SHADES IS THE COMMON CASE and it must not
            // bunch them at the dark end: three petals over six shades take
            // 0, 2 and 5, so a small model still spans the whole ramp.
            if (bloomBase != mat::AIR && !bloomWanted.empty() && bloomCount > 0) {
                std::sort(bloomWanted.begin(), bloomWanted.end(),
                          [&mo](uint8_t x, uint8_t y) {
                              const auto &p0 = mo.pal[x - 1];
                              const auto &p1 = mo.pal[y - 1];
                              return (p0[0] * 2 + p0[1] * 5 + p0[2]) <
                                     (p1[0] * 2 + p1[1] * 5 + p1[2]);
                          });
                const int n = int(bloomWanted.size());
                for (int k = 0; k < n; ++k) {
                    const int shade =
                        (n == 1) ? int(bloomCount) / 2
                                 : (k * (int(bloomCount) - 1)) / (n - 1);
                    idOfEntry[size_t(bloomWanted[size_t(k)])] =
                        uint8_t(bloomBase + shade);
                }
            }

            // The moss goes into the ASSET, before anything reads it, so
            // the mesh and the collider below cannot disagree about where
            // the rock's surface is.
            {
                const auto gA = std::chrono::steady_clock::now();
                growMoss(&a, &idOfEntry, mossSeed, mossBase);
                loadMossMs_ += std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - gA).count();
            }
            // BEFORE the moss, in spirit: only entries the file itself
            // used, so an unused palette slot cannot tint the ramp.
            if (colourSink)
                for (int e = 1; e <= 255; ++e)
                    if (idOfEntry[size_t(e)] != mat::AIR)
                        colourSink->push_back(mo.pal[size_t(e) - 1]);

            loadPalMs_ += std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - pA).count();
            // -- ...AND WHAT THE WOOD REFUSED GOES IN THIS MODEL'S OWN --
            //
            // BEFORE meshAsset, which bakes idOfEntry into the triangles.
            // After it, the entry would exist and nothing would wear it.
            {
                std::vector<uint8_t> mine(256, 0);
                for (int e = 1; e <= 255; ++e)
                    if (idOfEntry[size_t(e)] != mat::AIR)
                        mine[size_t(idOfEntry[size_t(e)])] = 1;
                for (int e = 1; e <= 255; ++e) {
                    if (!entryRefused[e]) continue;
                    const uint8_t pid = privateModelEntry(
                        mo.pal[size_t(e) - 1], conifer,
                        /*exact=*/World::exactModels(), mine, &priv);
                    if (pid == mat::AIR) continue;   // no agreeing slot: keep the snap
                    idOfEntry[size_t(e)] = pid;
                    mine[size_t(pid)] = 1;
                }
            }
            // -- WHAT EACH AUTHORED COLOUR BECAME, FOR DECOR -----------
            //
            // (user 2026-09-20: "the black is on the cactus shrub itself".)
            //
            // `--pal-probe` has existed for the flyer band since the cobra
            // and never for decor, which is why a black shrub voxel could
            // not be traced to an id. Same output, same flag: authored
            // colour -> id -> what that id actually holds.
            if (!palProbe.empty() &&
                !paths.empty() && paths.front().find(palProbe) != std::string::npos) {
                const auto s8 = [](float v) {
                    return int(std::lround(std::pow(maxf(v, 0.0f), 1.0f / 2.2f) * 255.0f));
                };
                for (int e = 1; e <= 255; ++e) {
                    if (!used[size_t(e)]) continue;
                    const auto &pc = mo.pal[size_t(e) - 1];
                    const uint8_t id = idOfEntry[size_t(e)];
                    const Vec3 ca = palette[id].albedo;
                    std::printf("  PAL decor e %3d (%3u,%3u,%3u) -> id %3u (%3d,%3d,%3d)\n",
                                e, unsigned(pc[0]), unsigned(pc[1]), unsigned(pc[2]),
                                unsigned(id), s8(ca.x), s8(ca.y), s8(ca.z));
                }
                std::fflush(stdout);
            }
            // -- AND SAY SO IF ANY OF IT WILL NOT BE DRAWN ------------
            //
            // (user 2026-09-20: "the cactus shrub pallete is rendering the
            //  wrong color/missing color (black)".)
            //
            // Same gap the flyer band had: a colour that resolves to
            // mat::AIR is not meshed, so the model comes out with holes in
            // it and nothing says a word. Decor is the last of the three
            // loaders to get this line; addHeldVox has had it since the
            // bow.
            {
                int airLost = 0;
                for (int e = 1; e <= 255; ++e)
                    if (used[size_t(e)] && idOfEntry[size_t(e)] == mat::AIR) ++airLost;
                if (airLost)
                    std::fprintf(stderr,
                                 "v2: %s -- %d of its colours resolved to AIR; those voxels "
                                 "are NOT DRAWN.\n",
                                 // `path` is NOT in scope here: `models`
                                 // accumulates across every file in the set,
                                 // so this loop sits OUTSIDE the per-file one.
                                 // The set's first path names it well enough
                                 // to act on.
                                 paths.empty() ? "(model set)"
                                               : paths.front().c_str(),
                                 airLost);
            }
            LoadJob &job = jobs[mi - b0];
            job.a = std::move(a);
            job.idOfEntry = std::move(idOfEntry);
            job.priv = std::move(priv);
            job.live = true;
        }
        return jobs;
        };
        auto meshBatch = [&](std::vector<LoadJob> &jobs) {
            const auto mA = std::chrono::steady_clock::now();
            const bool hiveCandidates = perches && &pines_ == out;
            std::atomic<size_t> nextJob{0};
            const int hw = int(std::thread::hardware_concurrency());
            const int nT = maxi(1, mini(hw > 0 ? hw - 1 : 3, int(jobs.size())));
            std::vector<std::thread> workers;
            for (int w = 0; w < nT; ++w)
                workers.emplace_back([&] {
                    for (;;) {
                        const size_t j = nextJob.fetch_add(1);
                        if (j >= jobs.size()) return;
                        LoadJob &jb = jobs[j];
                        if (!jb.live) continue;
                        using SC = std::chrono::steady_clock;
                        auto us = [](SC::time_point &t0) {
                            const auto n = SC::now();
                            const long long d = std::chrono::duration_cast<std::chrono::microseconds>(n - t0).count();
                            t0 = n;
                            return d;
                        };
                        auto sT = SC::now();
                        jb.mesh = meshAsset(jb.a, jb.idOfEntry, VOXEL_M);
                        loadCpuMeshUs_ += us(sT);
                        if (jb.mesh.triCount() == 0) { jb.live = false; continue; }
                        ModelTemplate &t = jb.t;
                        t.priv = std::move(jb.priv);
                        if (perches) {
                            t.perches = collectPerches(jb.a, jb.idOfEntry);
                            // the birches' hive anchors: which models ARE birches
                            // is only known at the push, so every tree gets them
                            // here and the push drops what is not a birch's
                            if (hiveCandidates) t.hivePerches = collectPerches(jb.a, jb.idOfEntry, 5);
                        }
                        loadCpuPerchUs_ += us(sT);
                        t.colTop = columnTops(jb.a, jb.idOfEntry);
                        loadCpuColTopUs_ += us(sT);
                        t.volume.assign(jb.a.a.size(), mat::AIR);
                        long long solidN = 0;
                        for (size_t k = 0; k < jb.a.a.size(); ++k) {
                            const uint8_t vv = jb.idOfEntry[size_t(jb.a.a[k])];
                            t.volume[k] = vv;
                            solidN += vv ? 1 : 0;
                        }
                        t.solidCount = solidN;
                        loadCpuVolUs_ += us(sT);
                        t.sx = jb.a.sx;
                        t.sy = jb.a.sy;
                        t.sz = jb.a.sz;
                        t.col = measureCollider(jb.a, VOXEL_M, kBodyHeightM);
                        loadCpuColliderUs_ += us(sT);
                        t.tris = jb.mesh.triCount();
                    }
                });
            for (std::thread &th : workers) th.join();
            // one wall-clock figure for what used to be mesh + side data
            loadMeshMs_ += std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - mA).count();
        };
        // -- THE STRUCTURES, RECORDED TOGETHER AND WAITED FOR ONCE ------
        //
        // (user 2026-09-29: "go ahead and implement everything" -- the
        // boot-time pass.) Each model went through buildBlas: record,
        // drain, WAIT, compact, wait again -- two full device round trips
        // per model, 2.31 s for the --tahoe boot's 363. Now a run of them
        // is recorded into the same compaction groups a chunk uses and the
        // drain waits once per run. `direct` hands each its compacted
        // structure exactly as buildBlas did, so the Blas a template ends
        // up holding is the same object either way.
        //
        // A RUN IS CAPPED BY TRIANGLES, not by count: every model in it
        // holds its vertex, index, scratch and uncompacted buffers until
        // the drain, and the biggest crowns are ~1 M triangles each.
        //
        // 2 M, NOT 4 M: a run's vertices and indices are staged through the
        // 128 MB upload ring, and 4 M triangles is ~140 MB of them -- the
        // overflow fell back to updateBuffer's single-threaded staging copy
        // (0.71 s of "upload" measured either way). 2 M fits.
        constexpr size_t kBlasRunTris = size_t(2) << 20;
        auto finishBatch = [&](std::vector<LoadJob> &jobs) {
        std::vector<Blas> built(jobs.size());
        size_t runTris = 0;
        auto closeRun = [&] {
            if (runTris == 0) return;
            const auto dA = std::chrono::steady_clock::now();
            drainCompactions(true);
            syncPoint();
            loadBlasDrainMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dA).count();
            runTris = 0;
        };
        const auto mB = std::chrono::steady_clock::now();
        double upMs = 0.0;
        for (size_t j = 0; j < jobs.size(); ++j) {
            LoadJob &jb = jobs[j];
            if (!jb.live) continue;
            ModelTemplate &t = jb.t;
            const auto mU = std::chrono::steady_clock::now();
            t.triOffset = pool_.upload(ctx_, jb.mesh.tri);
            upMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mU).count();
            // NOT blasMinimize_: measured 2026-09-27, it saved 0.5 GB of
            // VRAM and cost the trace -- a smaller, worse tree of boxes
            // under the crowns every camera ray walks through. See
            // blasMinimize_.
            CompactGroup &grp = openGroup();
            PendingCompact p;
            p.staged = recordBuild(jb.mesh, &grp);
            p.direct = &built[j];
            grp.epoch = epoch_;
            grp.items.push_back(std::move(p));
            runTris += jb.mesh.triCount();
            uniqueTris += jb.mesh.triCount();
            jb.mesh = VoxMesh{};   // recorded: the device has its own copy now
            if (runTris >= kBlasRunTris) closeRun();
        }
        closeRun();
        // The upload's share is taken back out of the same clock.
        loadUploadMs_ += upMs;
        loadBlasMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mB).count() - upMs;
        for (size_t j = 0; j < jobs.size(); ++j) {
            LoadJob &jb = jobs[j];
            if (!jb.live) continue;
            ModelTemplate &t = jb.t;
            // 5 for the 5 x 5 x 5 beehive. Only the birches carry them,
            // and they are the models loaded at or past birchBase --
            // out_ is being appended to, so its CURRENT size is the
            // index this model is about to take.
            if (!(int(out->size()) >= mesher_.birchBase && &pines_ == out)) t.hivePerches.clear();
            t.blas = std::move(built[j]);
            out->push_back(std::move(t));
        }
        };
        if (!models.empty()) {
            std::vector<LoadJob> cur = prepBatch(0);
            meshBatch(cur);
            for (size_t b0 = kLoadBatch;; b0 += kLoadBatch) {
                pendingAhead = 0;
                for (const LoadJob &jb : cur) pendingAhead += jb.live ? 1 : 0;
                std::vector<LoadJob> next;
                std::thread meshing;
                if (b0 < models.size()) {
                    next = prepBatch(b0);
                    meshing = std::thread([&] { meshBatch(next); });
                }
                finishBatch(cur);
                pendingAhead = 0;
                {
                    const auto wA = std::chrono::steady_clock::now();
                    if (meshing.joinable()) meshing.join();
                    loadMeshWaitMs_ += std::chrono::duration<double, std::milli>(
                                           std::chrono::steady_clock::now() - wA).count();
                }
                if (b0 >= models.size()) break;
                cur = std::move(next);
            }
        }
    }
}

bool World::loadPines() {
    // ONE VECTOR, TWO RANGES. Pines occupy [0, birchBase) and birches
    // [birchBase, size) -- so the scatter picks a SPECIES by choosing which
    // range to index, and everything downstream stays exactly as it was.
    // templateFor, the footprints, the colliders and the perch lists are
    // all positional into this one array and none of them needs to know a
    // species exists.
    //
    // Both are loaded whenever the bands are live, because a chunk near a
    // seam contains both. --birch and --pine pin the world to one, and then
    // only that one is worth the load time and the triangles.
    std::vector<std::string> paths;
    const bool wantPine = !terrain.forced || terrain.biome == Biome::Pine;
    const bool wantBirch = terrain.birch();   // a measured forest with a birch wood too -- see BirchMap
    if (wantPine)
        // FIFTY, all grown at load (pinegen.h, kPgSlots): pine_1..9 are the
        // paths the hand-made set filled, pine_10..50 exist only in
        // genModels_. The loader looks there first, so no file is needed.
        for (int i = 1; i <= pinegen::kPgPineCount; ++i)
            paths.push_back(pineDir + "/pine_" + std::to_string(i) + ".vox");
    // THE SNOW-DRESSED FIFTY, straight after the pines and before the
    // birches (see pgSnowDressed): pines [0, 50), snowy pines [50, 100),
    // birches from 100. ChunkMesher::snowSwap moves a pine into its copy
    // where the ground under it carries snow.
    const bool snowy = wantPine && treeSnowWanted();
    if (snowy)
        for (int i = 1; i <= pinegen::kPgPineCount; ++i)
            paths.push_back(pineDir + "/pine_snow_" + std::to_string(i) + ".vox");
    mesher_.snowBase_ = snowy ? pinegen::kPgPineCount : 0;
    mesher_.snowCount_ = snowy ? pinegen::kPgPineCount : 0;
    mesher_.birchBase = wantPine ? pinegen::kPgPineCount + mesher_.snowCount_ : 0;
    // the snags are pinegen's last slots -- see ChunkMesher::snagFor
    mesher_.snagBase_ = wantPine ? pinegen::kPgLiveCount : 0;
    mesher_.snagCount_ = wantPine ? pinegen::kPgSnagCount : 0;
    if (wantBirch)
        // 1.vox .. 16.vox, authored at 10 cm like everything else -- 18.2 m
        // to 30.5 m, the tallest a 100 ft tree exactly. The set was scaled by
        // ONE factor so the saplings stayed saplings in proportion, which makes
        // the spread wide: the shortest birch is barely half the tallest and
        // stands well under the pines, which run 22.7 to 30.5 m (75-100 ft),
        // every one a slender pine shrunk whole -- see SLOT_SOURCE in
        // tools/voxelize_pine9.py.
        //
        // Anything past 25.5 m is TWO STACKED MODELS in one file, that being
        // the tallest a .vox coordinate byte can address -- see the scene-graph
        // note at the top of scene/vox.h, and tools/revoxel_trees_tall.py,
        // which writes them.
        // THE HAND-MADE SIXTEEN AGAIN (user 2026-09-27: "remove the current
        // birch trees and implement the old birch trees"). birchgen's set
        // (17.vox .. 64.vox, generated into genModels_) is no longer grown or
        // loaded; its code stays for the record. These are the files on
        // disk, at their authored size -- not grown past it (treeGrow 1).
        for (int i = 1; i <= kOldBirchCount; ++i)
            paths.push_back(birchDir + "/" + std::to_string(i) + ".vox");
    // -- AND THE OAKS (user 2026-09-16: "import the oak forest from v1") --
    //
    // SEVEN, AND THEY ARE A DIFFERENT SHAPE OF TREE. Measured off the
    // files: 2.1 m to 17.1 m tall, and 3.4 m to 17.0 m ACROSS -- the
    // biggest is as wide as it is high, where a birch is 30 m of near
    // vertical trunk and a pine is a spire. oak_1 is a bush at 2.1 m and is
    // kept in the set deliberately: v1 has it, and a wood whose smallest
    // member is waist-high is what makes the rest read as old.
    //
    // AFTER THE BIRCHES, so the three ranges are contiguous and positional:
    // pine [0, birchBase), birch [birchBase, oakBase), oak [oakBase, size).
    // templateFor, the footprints, the colliders and the perch lists are
    // all positional into this one array and none of them needs to know a
    // third species exists.
    // /*solidify=*/true -- the trees are the set this was asked for.
    loadModelSet(paths, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                 /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true);
    loadMark("    trees: pines, snowy pines, birches");

    // -- HALF THE BIRCHES IN YELLOW-GREEN (user 2026-09-29: "recolor 50% of
    //    the birch trees leaves to a yellow/green color") ------------------
    // The hand-made sixteen again, their four leaf greens swapped for
    // yellow-greens of the same lightness, loaded straight after the
    // originals so they stay INSIDE the birch range [birchBase, oakBase):
    // everything positional (footprints, colliders, perches, felling)
    // takes them for the birches they are. Green still leads red and blue
    // in every one, so Palette's foliage test (and a felled crown's
    // collider) still reads them as leaves. Their OWN tables, because the
    // palette is full and a shared entry would snap them back to green.
    // Half the trees wear them -- see ChunkMesher::birchLeaf.
    mesher_.yellowBirchBase = 0;
    if (wantBirch && int(pines_.size()) - mesher_.birchBase == kOldBirchCount) {
        static const uint8_t kLeaf[4][6] = {
            {82, 115, 47, 116, 124, 36}, {105, 143, 51, 150, 158, 42},
            {107, 141, 77, 146, 152, 66}, {134, 167, 89, 180, 188, 78}};
        std::vector<std::string> yp;
        for (int i = 1; i <= kOldBirchCount; ++i) {
            VoxModel mo;
            std::string err;
            if (!voxLoad(birchDir + "/" + std::to_string(i) + ".vox", &mo, &err)) break;
            for (auto &c : mo.pal)
                for (const auto &lf : kLeaf)
                    if (c[0] == lf[0] && c[1] == lf[1] && c[2] == lf[2]) {
                        c[0] = lf[3], c[1] = lf[4], c[2] = lf[5];
                        break;
                    }
            const std::string yPath = birchDir + "/yellow_" + std::to_string(i) + ".vox";
            genModels_[yPath] = {std::move(mo)};
            yp.push_back(yPath);
        }
        if (int(yp.size()) == kOldBirchCount) {
            privateOnly_ = true;
            loadModelSet(yp, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                         /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true);
            privateOnly_ = false;
            if (int(pines_.size()) - mesher_.birchBase == 2 * kOldBirchCount)
                mesher_.yellowBirchBase = mesher_.birchBase + kOldBirchCount;
        }
        std::printf("  birch    %s yellow-green leaf copies\n", mesher_.yellowBirchBase ? "16" : "NO");
    }

    // -- AND THE OAKS, AS THEIR OWN SET AND FOLDED ---------------------
    //
    // A SECOND CALL RATHER THAN MORE PATHS IN THE FIRST, because this set
    // and only this set is asked to share entries. loadModelSet appends, so
    // the ranges stay contiguous exactly as the rocks' two calls do.
    //
    // THE FOLD IS NOT A PREFERENCE, IT IS THE TABLE BEING FULL. The oak
    // brings seven colours -- three barks and four greens, measured across
    // all seven files -- and the palette stood at 252 of 255 before it
    // arrived. Registered plainly they took the last three and then the
    // HELD WHEAT starved, losing two of its own and drawing as a single
    // voxel. That is the fourth time this table has taken something away
    // silently; see the note over Palette::forModelColor.
    //
    // 30 IS CHOSEN OFF THE OAK'S OWN SEVEN COLOURS, measured rather than
    // picked. They are three barks and four greens:
    //
    //     bark   (87,77,54) (99,89,66) (109,100,82)   each ~21 apart
    //     green  (82,115,47) (105,143,51) (107,141,77) (134,167,89)
    //
    // At 22 the three barks collapse to one and not a single green moves --
    // the nearest pair of those is 36 apart -- which recovered two entries
    // and left the wheat one short. At 30 the two middle greens join as
    // well, and the oak keeps a DARK, a MID and a LIGHT canopy shade, which
    // is all the variation a crown reads at.
    //
    // AND A LEAF SHARING A LEAF'S ENTRY IS SHARING THE FOLIAGE MATERIAL --
    // the translucency and the waxy roughness -- which is the right surface
    // for it and is what conifer=true hands any green-dominant colour here
    // anyway. This is the one case where sharing is not a compromise.
    // -- ...AND THE OAK WEARS THE PINE'S BARK ON PURPOSE ---------------
    //
    // (user 2026-09-17: "the oak tree color looks terrible. match the
    //  pine trees wood color for the oak trees.")
    //
    // MEASURED, all three of the oak's authored barks fold onto entries
    // the PINES minted, and they are the nearest thing in the table by a
    // long way:
    //
    //     oak (101, 89, 67) -> pine (112, 86, 63)
    //     oak (113,104, 88) -> pine (129, 99, 72)
    //     oak ( 84, 76, 51) -> pine ( 94, 73, 53)
    //
    // SO THE FOLD IS THE FEATURE HERE, NOT A COMPROMISE. It was briefly
    // treated as one: the oak was given its own three entries, lifted
    // x1.25 to answer "use a lighter brown on the oak trees wood", and
    // the answer was rejected on sight. The lift is gone and so are the
    // three entries -- one wood colour for every trunk in the world, which
    // is what was asked for and is also what the table would prefer.
    //
    // The LEAVES fold too and always did, onto the birches' greens, which
    // the note above calls "the one case where sharing is not a
    // compromise". Both halves of this set now share, for two different
    // reasons that happen to agree.
    mesher_.oakBase = int(pines_.size());
    // THE BIRCH WOOD'S CLASSES, for the scatter's groves -- see
    // ChunkMesher::birchModel. Only when the whole set loaded in order.
    mesher_.birchClasses.clear();
    // THE HAND-MADE SIXTEEN have no species table: every one of them is the
    // paper birch AND the aspen -- the groves draw from the same set -- and
    // none is a sapling (the shortest is 18.2 m).
    if ((mesher_.oakBase - mesher_.birchBase == kOldBirchCount ||
         (mesher_.yellowBirchBase && mesher_.oakBase - mesher_.birchBase == 2 * kOldBirchCount)) &&
        mesher_.birchBase == pinegen::kPgPineCount + mesher_.snowCount_) {
        ChunkMesher::BirchClasses &bc = mesher_.birchClasses;
        for (int i = 0; i < kOldBirchCount; ++i) {
            bc.paper.push_back(mesher_.birchBase + i);
            bc.aspen.push_back(mesher_.birchBase + i);
        }
        std::printf("  birch    the %d hand-made birches\n", kOldBirchCount);
    } else if (mesher_.oakBase - mesher_.birchBase == birchgen::kCount &&
        mesher_.birchBase == pinegen::kPgPineCount + mesher_.snowCount_) {
        ChunkMesher::BirchClasses &bc = mesher_.birchClasses;
        for (int i = 0; i < birchgen::kCount; ++i) {
            const birchgen::Slot &sl = birchgen::kSlots[size_t(i)];
            const int idx = mesher_.birchBase + i;
            if (sl.age < 1.0f) bc.young.push_back(idx);
            else (sl.kind == birchgen::kAspen ? bc.aspen : bc.paper).push_back(idx);
        }
        // NO CONIFERS (user 2026-09-27: "the birch and the pine trees need to
        // be in their own seperate biomes. not mixed in") -- the birch wood is
        // birch and aspen only; BirchClasses::conifer stays empty.
        std::printf("  birch    %zu paper, %zu aspen, %zu young\n", bc.paper.size(), bc.aspen.size(),
                    bc.young.size());
    }
    // terrain.oak() rather than the biome test that was here: a forced
    // CHERRY wants the oaks loaded too, because the cherries are built out
    // of exactly these three models and the scatter indexes both ranges.
    if (terrain.oak()) {
        // -- THREE OAKS, ALL THE SAME HEIGHT, AND THAT IS A DECISION -----
        //
        // (user 2026-09-19: "wipe the current oak trees on the field ...
        // voxelize those files into our 10cm voxel format and put the 3
        // trees in the oak forest biome. make sure when you voxelize oak
        // trees, they are around 17 meters tall.")
        //
        // What was here was SEVEN models and they were a size LADDER --
        // oak_1 was 3.4 x 3.2 x 2.1 m, a sapling, and oak_7 was 25.5 x 25 x
        // 25.6 m. The picker below is a uniform hash over a species' range,
        // so the ladder was the only source of height variety in the wood
        // and there is no per-instance scale to replace it with. Three
        // models cut at one height means a stand of trees that are all
        // 17.1 m, distinguished by crown shape and the four yaws. That is
        // what was asked for; if the wood wants saplings back, the answer
        // is more entries in this list voxelised at other heights, not a
        // scale in the scatter.
        //
        // The models come out of tools/fbx2vox.cpp; the three FBX sources
        // are source/fbx/oak_trees/oak_tree_{1,2,3}.fbx -- same order as
        // these .vox, and originally Oak-tree0301/0302/0303_Corona2016 --
        // and the set they replace is parked in the asset folder beside
        // them.
        std::vector<std::string> oaks;
        // THE MEASURED OAK WOOD grows its own (oakgen.h): forty-four
        // individual oaks, hickories and hardwoods, in slot order, so the
        // scatter can ask for a species at a height -- see OakClasses.
        const bool genOaks = terrain.hasOakMap() && genModels_.count(oakDir + "/oak_gen_1.vox");
        if (genOaks)
            for (int i = 1; i <= oakgen::kCount; ++i)
                oaks.push_back(oakDir + "/oak_gen_" + std::to_string(i) + ".vox");
        else
            for (int i = 1; i <= 3; ++i)
                oaks.push_back(oakDir + "/oak_" + std::to_string(i) + ".vox");
        const int oak0 = int(pines_.size());
        loadModelSet(oaks, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true,
                     /*matchTol=*/30);
        loadMark("    trees: oaks");
        mesher_.oakClasses.clear();
        if (genOaks && int(pines_.size()) - oak0 == oakgen::kCount) {
            for (int i = 0; i < oakgen::kCount; ++i)
                mesher_.oakClasses.byKind[size_t(oakgen::kindOf(i))].push_back(oak0 + i);
            mesher_.oakClasses.base = oak0;
            std::printf("  oak      %d generated (white %zu, bur %zu, red %zu, black %zu, hickory %zu, other %zu)\n",
                        oakgen::kCount, mesher_.oakClasses.byKind[0].size(), mesher_.oakClasses.byKind[1].size(),
                        mesher_.oakClasses.byKind[2].size(), mesher_.oakClasses.byKind[3].size(),
                        mesher_.oakClasses.byKind[4].size(), mesher_.oakClasses.byKind[5].size());
        }
    }
    // WHAT EACH TREE WAS GROWN AT, for the scatter's height matching -- see
    // ChunkMesher::treeGrow. Only the generated sets are grown: pinegen's
    // live trees, snags and their snowy copies, birchgen's, oakgen's.
    {
        std::vector<float> &tg = mesher_.treeGrow;
        tg.assign(pines_.size(), 1.0f);
        if (genModels_.count(pineDir + "/pine_1.vox"))
            for (int i = 0; i < mesher_.birchBase && i < int(tg.size()); ++i) tg[size_t(i)] = pinegen::kPgGrow;
        if (genModels_.count(birchDir + "/17.vox"))   // birchgen's, which are grown; the hand-made are not
            for (int i = mesher_.birchBase; i < mesher_.oakBase && i < int(tg.size()); ++i)
                tg[size_t(i)] = birchgen::kGrow;
        if (mesher_.oakClasses.base > 0)
            for (int i = mesher_.oakClasses.base; i < mesher_.oakClasses.base + oakgen::kCount && i < int(tg.size()); ++i)
                tg[size_t(i)] = oakgen::kGrow;
        mesher_.pineGrow = (!tg.empty() && mesher_.birchBase > 0) ? tg[0] : 1.0f;
        mesher_.birchGrow = (mesher_.birchBase < mesher_.oakBase && mesher_.birchBase < int(tg.size()))
                                ? tg[size_t(mesher_.birchBase)] : 1.0f;
        mesher_.oakGrow = (mesher_.oakClasses.base > 0 && mesher_.oakClasses.base < int(tg.size()))
                              ? tg[size_t(mesher_.oakClasses.base)] : 1.0f;
    }

    // -- AND THE CHERRIES, WHICH ARE THOSE OAKS WITH PINK CROWNS -------
    //
    // (user 2026-09-19: "create a cherry forest biome ... the trees leaves
    //  are pink instead of green", "the cherry forest uses the same trees
    //  as the oak forest, except recolor them to pink".)
    //
    // A FOURTH RANGE IN THE SAME ARRAY, appended exactly as the oaks were
    // appended to the birches, so pine [0, birchBase), birch [birchBase,
    // oakBase), oak [oakBase, cherryBase), cherry [cherryBase, size) stays
    // one positional rule. The scatter does not roll a fourth species -- it
    // rolls an oak and then shifts the index by this offset, which is what
    // makes a cherry wood the same wood with a different palette in it.
    //
    // THE FOUR PINKS ARE DECLARED BLOSSOM FIRST AND THAT IS NOT OPTIONAL.
    // forModelColor classifies green-dominant as foliage and everything
    // else on a tree as bark, so without this the crowns would register as
    // WOOD: no translucency, and -- far worse -- Palette::isFoliage is what
    // builds a felled tree's collider, and a crown counted as wood is the
    // fat cone that cannot lie down. See Palette::addBlossom, which also
    // takes them out of the fold so a flower's pink cannot swallow them.
    //
    // THE BARK STILL FOLDS. It is the pines' five browns already (see
    // tools/oak_bark_ramp.py), so at matchTol 30 every one of them is an
    // exact bucket hit and the whole set costs four entries, not nine.
    mesher_.cherryBase = int(pines_.size());
    if (terrain.cherry() && mesher_.cherryBase > mesher_.oakBase) {
        static const uint8_t kBlossom[4][3] = {
            {208, 110, 143}, {220, 126, 159}, {238, 150, 183}, {248, 168, 195}};
        for (const auto &c : kBlossom) palette.addBlossom(c[0], c[1], c[2]);
        std::vector<std::string> cherries;
        for (int i = 1; i <= 3; ++i)
            cherries.push_back(cherryDir + "/cherry_" + std::to_string(i) + ".vox");
        loadModelSet(cherries, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true,
                     /*matchTol=*/30);
        std::printf("  cherry   %d models, the oaks in blossom (4 pink entries)\n",
                    int(pines_.size()) - mesher_.cherryBase);

        // -- AND THE PALER HALF OF THE WOOD ---------------------------
        //
        // (user 2026-09-19: "create a light pink variant of half the
        //  cherry trees".)
        //
        // A FIFTH RANGE on the same positional rule, loaded the same way
        // and for the same reasons -- blossom first so the crowns are not
        // bark, matchTol 30 so the bark itself folds into the pines'
        // browns. Four more pink entries, and no geometry: these are the
        // same three oaks again.
        //
        // MISSING IS NOT FATAL. loadModelSet warns per file, so a tree tree
        // that has not been generated yet leaves cherryLightBase equal to
        // the array size and the scatter quietly plants an ordinary cherry
        // -- which is the wood this was before today.
        mesher_.cherryLightBase = int(pines_.size());
        {
            static const uint8_t kBlossomLight[4][3] = {
                {240, 182, 203}, {246, 196, 214}, {251, 212, 226}, {255, 226, 237}};
            for (const auto &c : kBlossomLight) palette.addBlossom(c[0], c[1], c[2]);
            std::vector<std::string> light;
            for (int i = 1; i <= 3; ++i)
                light.push_back(cherryDir + "/cherry_light_" + std::to_string(i) + ".vox");
            loadModelSet(light, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                         /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true,
                         /*matchTol=*/30);
            std::printf("  cherry   %d of them the PALE blossom (4 more pink entries)\n",
                        int(pines_.size()) - mesher_.cherryLightBase);
        }
    }
    // -- ...AND THE MEASURED DESERT'S TREES, LAST (2026-09-28) ---------
    //
    // Foothill palo verde, ironwood and velvet mesquite (desertgen.h), a
    // sixth range on the same positional rule: [desertTreeBase,
    // desertTreeBase + desertTreeCount). The lidar's crowns in the desert
    // take them -- see ChunkMesher::desertLidarPlant. Own colour tables.
    mesher_.desertTreeBase = int(pines_.size());
    mesher_.desertTreeCount = 0;
    if (terrain.hasDesertMap() && genModels_.count(desertTreePath(0))) {
        std::vector<std::string> dt;
        for (int i = 0; i < desertgen::kTreeCount; ++i) dt.push_back(desertTreePath(i));
        privateOnly_ = true;
        loadModelSet(dt, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true,
                     /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::AIR,
                     /*bloomCount=*/mat::CPINK_COUNT, /*mossBase=*/mat::GRASS_0, /*revoxel=*/false,
                     /*conifer=*/false);
        privateOnly_ = false;
        if (int(pines_.size()) - mesher_.desertTreeBase == desertgen::kTreeCount)
            mesher_.desertTreeCount = desertgen::kTreeCount;
        std::printf("  desert   %d trees (palo verde, ironwood, mesquite)\n", mesher_.desertTreeCount);
        loadMark("    trees: desert");
    }
    // -- ...AND THE SWAMP'S, LAST (2026-09-28) -----------------------------
    // [swampTreeBase, + swampTreeCount), slot order (swampgen::kTreeSlots),
    // their own tables. Spanish moss is grey-GREEN, so it classes as crown.
    mesher_.swampTreeBase = int(pines_.size());
    mesher_.swampTreeCount = 0;
    if (terrain.hasSwampMap() && genModels_.count(swampTreePath(0))) {
        std::vector<std::string> st;
        for (int i = 0; i < swampgen::kTreeCount; ++i) st.push_back(swampTreePath(i));
        privateOnly_ = true;
        loadModelSet(st, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true,
                     /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::AIR,
                     /*bloomCount=*/mat::CPINK_COUNT, /*mossBase=*/mat::GRASS_0, /*revoxel=*/false,
                     /*conifer=*/false);
        privateOnly_ = false;
        if (int(pines_.size()) - mesher_.swampTreeBase == swampgen::kTreeCount)
            mesher_.swampTreeCount = swampgen::kTreeCount;
        std::printf("  swamp    %d trees (bald cypress, water tupelo, live oak, bottomland, red maple, willow)\n",
                    mesher_.swampTreeCount);
        loadMark("    trees: swamp");
    }
    // -- ...AND THE ISLAND'S (2026-10-01) -----------------------------------------
    // [tropicsPalmBase, + tropicsPalmCount) palmgen's slots, then [tropicsTreeBase,
    // + tropicsTreeCount) islandgen's; their own colour tables, the oaks' foliage.
    mesher_.tropicsPalmBase = mesher_.tropicsTreeBase = int(pines_.size());
    mesher_.tropicsPalmCount = mesher_.tropicsTreeCount = 0;
    if (terrain.hasTropicsMap() && genModels_.count(tropicsPalmPath(0))) {
        std::vector<std::string> pp, tp;
        for (int i = 0; i < palmgen::kCount; ++i) pp.push_back(tropicsPalmPath(i));
        for (int i = 0; i < islandgen::kCount; ++i) tp.push_back(tropicsTreePath(i));
        privateOnly_ = true;
        loadModelSet(pp, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true, /*matchTol=*/30);
        if (int(pines_.size()) - mesher_.tropicsPalmBase == palmgen::kCount) mesher_.tropicsPalmCount = palmgen::kCount;
        mesher_.tropicsTreeBase = int(pines_.size());
        loadModelSet(tp, &pines_, false, false, 0u, /*perches=*/true, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/true, /*matchTol=*/30);
        if (int(pines_.size()) - mesher_.tropicsTreeBase == islandgen::kCount) mesher_.tropicsTreeCount = islandgen::kCount;
        privateOnly_ = false;
        std::printf("  island   %d palms (coconut, silver, thatch, cabbage), %d broadleaves (red and black mangrove, "
                    "sea grape, gumbo limbo, buttonwood)\n",
                    mesher_.tropicsPalmCount, mesher_.tropicsTreeCount);
        loadMark("    trees: island");
    }
    // -- ...AND A DESERT HAS NO TREES, WHICH IS NOT A FAILURE ---------
    //
    // Every other pinned world loads one set and this one loads none, so
    // the guard below -- written when "no trees" could only mean a missing
    // asset -- would refuse to start. It is still right for every other
    // case: an empty set anywhere else IS a missing folder, and starting
    // into a bald world is a worse answer than saying so.
    // ...AND THE ARCTIC, the other pinned world with no wood in it.
    if (pines_.empty() && terrain.forced &&
        (terrain.biome == Biome::Desert || terrain.biome == Biome::Arctic)) {
        mesher_.birchBase = mesher_.oakBase = mesher_.cherryBase = 0;
        mesher_.cherryLightBase = 0;
        loadedPines = 0;
        return true;
    }
    if (pines_.empty()) {
        std::fprintf(stderr, "v2: no pine models loaded from %s -- pass --pines\n",
                     pineDir.c_str());
        return false;
    }
    loadedPines = int(pines_.size());
    if (solidVox > 0)
        std::printf("  trees    %d sealed-in voxels filled with their own walls\n",
                    solidVox);
    return true;
}

void World::loadRocks() {
    // THE ORDER OF THESE TWO LISTS IS LOAD-BEARING. decorSink in
    // scene/collide.h decides how deep a rock sits from its INDEX -- big
    // below kRockBigEnd, mid below kRockBigMidEnd -- so the big five have
    // to land at 0..4 and the mid six at 5..10. loadModelSet appends, so
    // two calls in this order give exactly that.
    static const char *kBigNames[] = {
        "BIG_1_BiG_0", "Big_2_BiG_0", "Big_3_BiG_0", "Big_4_BiG_0", "Big_5_BiG_0"};
    // THE MID SIX ARE THEIR OWN LIST NOW, purely so they can be loaded at a
    // different scale from the ones after them. The ORDER and the POSITION
    // are unchanged and must stay that way: decorSink reads the index, so
    // mid still has to occupy 5..10 with Runic_1 landing at 11.
    static const char *kMidNames[] = {"Mid_1_MID_0",     "Mid_2_MID_0", "Mid_3_MID_0",
                                      "Mid_4_MID_0",     "Mid_4_MID_0_001", "Mid_5_MID_0"};
    static const char *kRestNames[] = {
        "Runic_1_Runic_0", "Runic_2_Runic_0",
        "Runic_3_Runic_0", "Runic_4_Runic_0", "Runic_5_Runic_0", "Runic_6_Runic_0",
        "Runic_7_Runic_0", "Small_1_SMall_0", "Small_2_SMall_0", "Small_3_SMall_0",
        "Small_4_SMall_0", "Small_5_SMall_0", "Small_6_SMall_0", "Small_7_SMall_0",
        "Small_8_SMall_0"};

    std::vector<std::string> big, mid, rest;
    for (const char *n : kBigNames) big.push_back(decorDir + "/rocks/" + n + ".vox");
    for (const char *n : kMidNames) mid.push_back(decorDir + "/rocks/" + n + ".vox");
    for (const char *n : kRestNames) rest.push_back(decorDir + "/rocks/" + n + ".vox");

    // NOTHING IS UPSCALED HERE ANY MORE, and that is the point.
    //
    // Big and mid used to be grown with upscale2x -- 4x and 2x on a side --
    // which is not the same thing as making them bigger, however much it
    // looks like it. That call replaces each voxel with a block of copies
    // of itself: the mesh stays at 10 cm, but the SHAPE still only has the
    // detail the source had, so at 4x every surface feature was 40 cm and
    // the boulders were visibly built from blocks four times the size of
    // the terrain they stood on.
    //
    // They are now revoxelised from the sculpt instead, by
    // tools/revoxel_rocks_scaled.py, which samples the SAME mesh on a
    // finer grid and ships the result. The detail was always in the .glb;
    // it was the .vox that was too coarse to carry it.
    //
    //     big  122-228 voxels tall  (12.2-22.8 m)  from a 4x sampling
    //     mid   57- 77              ( 5.7- 7.7 m)  from a 2x sampling
    //     rest   7- 23              ( 0.7- 2.3 m)  untouched
    //
    // Two of the big five are sampled slightly under 4x -- Big_2 at 3.42
    // and Big_5 at 3.78 -- because a .vox XYZI record packs each coordinate
    // in a single byte and no axis may exceed 255. That is a limit of the
    // file format, and the tool clamps to it rather than silently wrapping.
    //
    // The only model set that grows moss -- see mossFace in voxelworld.h.
    // THE STONE THE GROUND IS MADE OF COMES FROM THESE FILES. Terrain rock
    // used to be one flat grey beside boulders carrying real stone tones,
    // so every hole dug into a hillside looked like a slab. The ramp is
    // filled from the same palettes the rocks are drawn with -- see
    // Palette::setStoneBand and mat::STONE_0.
    std::vector<std::array<uint8_t, 4>> rockCols;
    loadModelSet(big, &rocks_, false, false, 0x4D055EEDu, false, 0, &rockCols);
    loadModelSet(mid, &rocks_, false, false, 0x4D055EEDu, false, 0, &rockCols);
    // WHERE THE BOULDERS STOP AND THE PEBBLES START -- the desert halves
    // the big ones and this is the line it halves at. Recorded rather than
    // written as an 11, because the three lists above are named by size
    // and a model added to any of them moves it.
    mesher_.rockSmall0 = int(rocks_.size());
    loadModelSet(rest, &rocks_, false, false, 0x4D055EEDu, false, 0, &rockCols);

    // -- ...AND THE SAME STONES AGAIN, MOSSED PINK ---------------------
    //
    // (user 2026-09-19: "have the moss on the rocks in the cherry biome
    //  pink".)
    //
    // A TRAILING RANGE, which is the rule the cherry TREES already follow:
    // everything before rockCherry0 is the ordinary set, everything from it
    // is the same models with mat::CPINK_0 grown on them instead of the
    // grass ramp, and the scatter shifts the index by exactly that when the
    // column is cherry. One positional rule, and a k that was valid before
    // the shift is valid after it because this is a FULL duplicate.
    //
    // WHY A SECOND COPY AT ALL: growMoss runs at LOAD and writes the moss
    // into the VoxAsset as real voxels, before the mesh and the collider
    // are built off it -- that is the whole design, and its note says why.
    // A rock therefore cannot decide its moss when it is placed, so the
    // wood that wants different moss needs a different rock.
    //
    // IT COSTS GEOMETRY, NOT PALETTE. The pinks are mat::CPINK_0, which the
    // flowers and the mushrooms are already paying for; this is ~32 MB of
    // duplicated volume against a 7 GB budget.
    //
    // NO colourSink. rockCols feeds Palette::setStoneBand, and these are
    // the same stones -- handing them in twice would weight the stone ramp
    // toward whatever the rocks happen to be made of, for no new colour.
    if (terrain.cherry()) {
        mesher_.rockCherry0 = int(rocks_.size());
        for (const std::vector<std::string> *g : {&big, &mid, &rest})
            loadModelSet(*g, &rocks_, false, /*quiet=*/true, 0x4D055EEDu, false, 0,
                         /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/false,
                         /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::AIR,
                         /*bloomCount=*/mat::CPINK_COUNT, /*mossBase=*/mat::CPINK_0);
        std::printf("  cherry   %d stones again, mossed pink\n",
                    int(rocks_.size()) - mesher_.rockCherry0);
    }

    // -- ...AND A THIRD SET WITH NO MOSS AT ALL, FOR THE SAND ----------
    //
    // (user 2026-09-19: "remove the moss from the rocks in the desert".)
    //
    // `mossSeed` 0 is growMoss's own early return -- there is no separate
    // switch and no branch inside the grower, the seed simply is not there.
    // Everything else about the load is the ordinary set's.
    //
    // THE THIRD COPY IS THE PRICE OF BAKING MOSS INTO THE ASSET. growMoss
    // writes it as real voxels before the mesh and the collider are built,
    // which is the design and its note says why; the cost is that "which
    // moss" is decided at LOAD and a placed stone cannot change its mind.
    // Three woods want three answers, so three sets: green, pink, none.
    //
    // AND IT ONLY LOADS WHERE IT CAN BE REACHED. terrain.desert() is false
    // in a world pinned to any other band, and there this would be 32 MB
    // of duplicated volume for ground you cannot stand on.
    // ...AND THE ARCTIC WANTS THE BARE SET TOO -- see scatterSmall -- so a
    // world pinned to the ice loads it as well.
    if (terrain.hasDesertMap() && genModels_.count(desertStonePath(0))) {
        // THE MEASURED DESERT'S OWN STONES (2026-09-28): desertstone.h --
        // jointed volcanic blocks, talus, tuff ledges under varnish -- in the SAME
        // 26 size classes and order, so the scatter's shift by rockDesert0
        // picks the same class of stone. Their own colour tables: the
        // palette is full, and folded they would come out granite.
        mesher_.rockDesert0 = int(rocks_.size());
        std::vector<std::string> ds;
        for (int i = 0; i < stonegen::kSgSlots; ++i) ds.push_back(desertStonePath(i));
        privateOnly_ = true;
        loadModelSet(ds, &rocks_, false, /*quiet=*/true, /*mossSeed=*/0u, false, 0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/false,
                     /*matchTol=*/Palette::kModelMatch);
        privateOnly_ = false;
        std::printf("  desert   %d generated volcanic stones\n", int(rocks_.size()) - mesher_.rockDesert0);
        if (int(rocks_.size()) - mesher_.rockDesert0 != stonegen::kSgSlots) mesher_.rockDesert0 = 0;
    } else if (terrain.desert() || terrain.arctic()) {
        mesher_.rockDesert0 = int(rocks_.size());
        for (const std::vector<std::string> *g : {&big, &mid, &rest})
            loadModelSet(*g, &rocks_, false, /*quiet=*/true, /*mossSeed=*/0u, false, 0,
                         /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/false,
                         /*matchTol=*/Palette::kModelMatch);
        std::printf("  desert   %d stones again, bare\n",
                    int(rocks_.size()) - mesher_.rockDesert0);
    }
    // A DUG HOLE IN GRANITE SHOWS FRESH GRANITE: the generated stones'
    // surfaces carry lichen, stain and biotite flecks that belong on a
    // boulder's skin, not in the ramp the ground is dug from -- so their
    // band is stonegen's own twelve fresh-granite colours.
    // THE OAK WOOD'S STONES: glacial erratics (erraticgen.h), a copy in the
    // granite's own 26 size classes, so the scatter's roll over the
    // ordinary set and a shift by rockOak0 pick the same class of stone.
    // Their moss and lichen are grown in, so no moss pass (mossSeed 0).
    mesher_.rockOak0 = 0;
    if (terrain.hasOakMap() && genModels_.count(decorDir + "/rocks/erratic_1.vox")) {
        mesher_.rockOak0 = int(rocks_.size());
        std::vector<std::string> errs;
        for (int i = 1; i <= 26; ++i) errs.push_back(decorDir + "/rocks/erratic_" + std::to_string(i) + ".vox");
        loadModelSet(errs, &rocks_, false, /*quiet=*/true, /*mossSeed=*/0u, false, 0,
                     /*colourSink=*/nullptr, /*stemId=*/mat::AIR, /*solidify=*/false,
                     /*matchTol=*/Palette::kModelMatch);
        std::printf("  oak      %d glacial erratics\n", int(rocks_.size()) - mesher_.rockOak0);
        if (int(rocks_.size()) - mesher_.rockOak0 != 26) mesher_.rockOak0 = 0;   // not the set: no shift
    }
    if (genModels_.count(decorDir + "/rocks/BIG_1_BiG_0.vox")) rockCols = stoneGenBandColours();
    palette.setStoneBand(rockCols);
    std::printf("v2: stone ramp from %zu rock colours (%d usable)\n",
                rockCols.size(), palette.stoneSampleCount());
    loadedRocks = int(rocks_.size());
}

void World::loadFlowers() {
    loadModelSet({decorDir + "/flowers.vox"}, &flowers_, true, false, 0u, false, 0, nullptr,
                 mat::GRASS_0);
    mesher_.flowerBirch0 = int(flowers_.size());
    loadModelSet({decorDir + "/flowers.vox"}, &flowers_, true, false, 0u, false, 0, nullptr,
                 mat::BGRASS_0);
    // -- ...AND A THIRD SET, IN BLOSSOM --------------------------------
    //
    // (user 2026-09-19: "I want you to make all the flowers in the cherry
    //  forest pink. recolor the flowers in the cherry forest pink".)
    //
    // ALL of them, which is why this is a ramp and not a species filter:
    // every bloom in the file, whatever it was authored, lands on
    // mat::CPINK_0..5 by luminance. The stem stays the broadleaf grass it
    // already was -- a cherry wood's ground is the oak's by construction
    // and its flowers stand in the same green.
    //
    // A FULL DUPLICATE of both halves above, so the scatter's shift is the
    // trees' one-line rule: any k that was valid is valid plus this base.
    // The pine-stemmed half is unreachable in a cherry band and is copied
    // anyway, because a set that is a duplicate needs no arithmetic and a
    // set that is half a duplicate needs some.
    mesher_.flowerCherry0 = int(flowers_.size());
    for (uint8_t stem : {mat::GRASS_0, mat::BGRASS_0})
        loadModelSet({decorDir + "/flowers.vox"}, &flowers_, true, /*quiet=*/true, 0u, false, 0,
                     nullptr, stem, /*solidify=*/false,
                     /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::CPINK_0);
    loadedFlowers = int(flowers_.size());
}

void World::loadMushrooms() {
    // NOT HOLLOW EITHER (user 2026-09-14: "fill in the hollow mushroom with
    // the same red pixels that make up the surface"). The trees got this on
    // the same ask and the mushrooms were left out of it; they are the one
    // decoration a tool can now cut into, so the inside is visible.
    //
    // /*solidify=*/true is vox.h::fillCavities, and the "same red" falls out
    // of it rather than being named here: a sealed voxel takes the commonest
    // palette entry among its solid neighbours, so the cap's air fills with
    // cap and the stem's with stem. MEASURED on the shipped asset -- the big
    // cap is 1053 sealed voxels against 1615 solid, which is to say it was
    // very nearly all shell.
    //
    // BEFORE THE UPSCALE, which is the order loadModelSet already runs in:
    // filling the authored 23^3 model is 12k voxels of flood, filling the 2x
    // one would be 93k, and upscale2x of a solid interior is solid anyway.
    //
    // IT COSTS NO TRIANGLES -- it SAVES them. A cavity wall is solid meeting
    // air, so the mesher was emitting the inside of every cap; sealing it
    // deletes those faces.
    loadModelSet({decorDir + "/mushroom.vox"}, &mushrooms_, true, false, 0u, false, 0,
                 nullptr, mat::AIR, /*solidify=*/true);
    mushroomBig0 = int(mushrooms_.size());
    loadModelSet({decorDir + "/mushroom.vox"}, &mushrooms_, true, false, 0u, false,
                 /*upscale=*/1, nullptr, mat::AIR, /*solidify=*/true);
    // -- ...AND BOTH SIZES AGAIN WITH PINK CAPS ------------------------
    //
    // (user 2026-09-19: "make the mushrooms in the cherry forest pink. keep
    //  the white base of the mushroom the same".)
    //
    // THE SECOND HALF OF THAT ASK IS WHY bloomBase TESTS FOR CHROMA rather
    // than simply "not green". A mushroom is a red cap on a white stem, and
    // a rule of "recolour what is not the stem material" would have taken
    // the stem too -- it is not green, so stemId never claimed it, and it
    // would have fallen through to the ramp and come out pink. The test is
    // `(max - min) > max / 3`, so the cap is chromatic and claimed and the
    // white base is a grey and left exactly as authored.
    //
    // A FULL DUPLICATE OF BOTH SIZES, so the scatter's shift stays the
    // trees' one line -- and so the big/small draw above it keeps working
    // unchanged inside the cherry copy, at the same offsets.
    mesher_.mushroomCherry0 = int(mushrooms_.size());
    loadModelSet({decorDir + "/mushroom.vox"}, &mushrooms_, true, /*quiet=*/true, 0u, false, 0,
                 nullptr, mat::AIR, /*solidify=*/true,
                 /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::CPINK_0);
    loadModelSet({decorDir + "/mushroom.vox"}, &mushrooms_, true, /*quiet=*/true, 0u, false,
                 /*upscale=*/1, nullptr, mat::AIR, /*solidify=*/true,
                 /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::CPINK_0);
    // -- ...AND THE SWAMP'S BROWN BOLETE, BOTH SIZES (2026-09-28) --------
    // Its own tables (privateOnly_), the swamp trees' reason: the shared
    // palette is full and a snapped chestnut would come out some other
    // wood's brown. See ChunkMesher::mushroomSwamp0.
    mesher_.mushroomSwamp0 = 0;
    if (terrain.hasSwampMap() && genModels_.count(decorDir + "/mushroom_brown.vox")) {
        const int base = int(mushrooms_.size());
        privateOnly_ = true;
        loadModelSet({decorDir + "/mushroom_brown.vox"}, &mushrooms_, true, /*quiet=*/true, 0u, false, 0,
                     nullptr, mat::AIR, /*solidify=*/true);
        loadModelSet({decorDir + "/mushroom_brown.vox"}, &mushrooms_, true, /*quiet=*/true, 0u, false,
                     /*upscale=*/1, nullptr, mat::AIR, /*solidify=*/true);
        privateOnly_ = false;
        if (int(mushrooms_.size()) - base == 2 * mesher_.mushroomBig0) mesher_.mushroomSwamp0 = base;
        std::printf("  swamp    %d brown boletes\n", int(mushrooms_.size()) - base);
    }
    loadedMushrooms = int(mushrooms_.size());
}

void World::loadChaparral() {
    if (!terrain.sierraShrubs) return;
    privateOnly_ = true;
    loadModelSet({decorDir + "/chaparral.vox"}, &chaparral_, true, false, 0u, false, 0, nullptr,
                 mat::AIR, /*solidify=*/true, /*matchTol=*/Palette::kModelMatch,
                 /*bloomBase=*/mat::AIR, /*bloomCount=*/mat::CPINK_COUNT,
                 /*mossBase=*/mat::GRASS_0, /*revoxel=*/false, /*conifer=*/false);
    privateOnly_ = false;
    mesher_.chaparralSpecies.clear();
    mesher_.borealBase_ = 0;
    mesher_.padBase_ = 0, mesher_.padCount_ = 0;
    const int nSg = shrubgen::kSgShrubCount;
    const int oakFloor0 = nSg + chapBoreal_ + chapLily_;
    const int tropicsFloor0 = oakFloor0 + chapOak_;
    const bool laidOut = int(chaparral_.size()) == tropicsFloor0 + chapTropics_;
    for (size_t i = 0; i < chaparral_.size(); ++i) {
        const int k = int(i);
        mesher_.chaparralSpecies.push_back(k < nSg                         ? shrubgen::sgSpeciesOf(k)
                                           : k < nSg + chapBoreal_        ? borealgen::bgSpeciesOf(k - nSg)
                                           : k < oakFloor0                 ? ChunkMesher::kPadSpecies
                                           : k < tropicsFloor0              ? oakfloorgen::ofSpeciesOf(k - oakFloor0)
                                                                           : islandfloorgen::ifSpeciesOf(k - tropicsFloor0));
    }
    mesher_.oakFloorBase_ = (laidOut && chapOak_ > 0) ? oakFloor0 : 0;
    mesher_.oakFloorCount_ = (laidOut && chapOak_ > 0) ? chapOak_ : 0;
    mesher_.tropicsFloorBase_ = (laidOut && chapTropics_ > 0) ? tropicsFloor0 : 0;
    mesher_.tropicsFloorCount_ = (laidOut && chapTropics_ > 0) ? chapTropics_ : 0;
    if (laidOut && chapBoreal_ > 0) mesher_.borealBase_ = nSg;
    mesher_.sierraDeadSlots_.clear();
    if (laidOut && chapBoreal_ > 0)
        for (int i = nSg; i < nSg + chapBoreal_; ++i)
            if (mesher_.chaparralSpecies[size_t(i)] == borealgen::kBgSierraLog ||
                mesher_.chaparralSpecies[size_t(i)] == borealgen::kBgSierraStump)
                mesher_.sierraDeadSlots_.push_back(i);
    mesher_.sierraDeadCount_ = int(mesher_.sierraDeadSlots_.size());
    if (laidOut && chapLily_ > 0) mesher_.padBase_ = nSg + chapBoreal_, mesher_.padCount_ = chapLily_;
    // -- HALF THE BIRCH WOOD'S BUSHES IN YELLOW-GREEN TOO (user 2026-09-29:
    //    "have the bushes in the birch forest to also be the same greenish-
    //    yellow color as the trees. 50% of them") ------------------------
    // A copy of every leafy boreal model, its greens turned the way the
    // birches' were (green still leads, so they stay foliage), appended at
    // the END of the set with the same species. ChunkMesher::borealSlot
    // picks among every model of a species from borealBase_ on, so each
    // bush is now the green one or its copy, half and half, and no index
    // range anything else relies on moves.
    if (laidOut && chapBoreal_ > 0) {
        const auto g = genModels_.find(decorDir + "/chaparral.vox");
        std::vector<std::string> yp;
        std::vector<int> ySpecies;
        if (g != genModels_.end() && int(g->second.size()) == int(chaparral_.size()))
            for (int k = nSg; k < nSg + chapBoreal_; ++k) {
                VoxModel mo = g->second[size_t(k)];
                bool leafy = false;
                for (auto &c : mo.pal) {
                    if (!(c[1] > c[0] && c[1] > c[2])) continue;
                    const int gg = mini(255, int(float(c[1]) * 1.02f));
                    const int rr = mini(gg - 2, int(0.5f * float(c[0]) + 0.55f * float(c[1])));
                    c = {uint8_t(maxi(0, rr)), uint8_t(gg), uint8_t(float(c[2]) * 0.55f), c[3]};
                    leafy = true;
                }
                if (!leafy) continue;
                const std::string yPath = decorDir + "/boreal_yellow_" + std::to_string(k) + ".vox";
                genModels_[yPath] = {std::move(mo)};
                yp.push_back(yPath);
                ySpecies.push_back(mesher_.chaparralSpecies[size_t(k)]);
            }
        if (!yp.empty()) {
            const size_t before = chaparral_.size();
            privateOnly_ = true;
            loadModelSet(yp, &chaparral_, false, false, 0u, false, 0, nullptr, mat::AIR, /*solidify=*/true,
                         /*matchTol=*/Palette::kModelMatch, /*bloomBase=*/mat::AIR,
                         /*bloomCount=*/mat::CPINK_COUNT, /*mossBase=*/mat::GRASS_0, /*revoxel=*/false,
                         /*conifer=*/false);
            privateOnly_ = false;
            if (chaparral_.size() - before == yp.size())
                for (int sp : ySpecies) mesher_.chaparralSpecies.push_back(sp);
            else
                chaparral_.resize(before);   // all or nothing: species and models must stay paired
            std::printf("  boreal   %zu yellow-green bush copies\n", chaparral_.size() - before);
        }
    }
    std::printf("  chaparral %d shrubs, 6 Sierra species%s\n", int(chaparral_.size()),
                mesher_.borealBase_ ? " + the Boundary Waters' understory (13 species)" : "");
}

void World::loadDesert() {
    if (!terrain.desert()) return;
    std::vector<std::string> cacti, shrubs;
    // THE MEASURED DESERT GROWS ITS OWN (desertgen.h, 2026-09-28: "make
    // sure that the cactus and any shrubs are procedurally generated") --
    // saguaro, organ pipe, the chollas, prickly pear, barrel, ocotillo;
    // creosote, bursage, brittlebush, jojoba, galleta -- in place of v1's
    // nine and six, each with its own colour table.
    const bool gen = terrain.hasDesertMap() && genModels_.count(desertCactusPath(0));
    mesher_.cactusSpecies.clear();
    mesher_.shrubSpecies.clear();
    if (gen) {
        for (int i = 0; i < desertgen::kCactusCount; ++i) cacti.push_back(desertCactusPath(i));
        for (int i = 0; i < desertgen::kShrubCount; ++i) shrubs.push_back(desertShrubPath(i));
        privateOnly_ = true;
    } else {
        for (int i = 1; i <= 9; ++i)
            cacti.push_back(cactusDir + "/cactus_" + std::to_string(i) + ".vox");
        for (int i = 1; i <= 6; ++i)
            shrubs.push_back(shrubDir + "/" + std::to_string(i) + ".vox");
    }
    // -- ...AND THE CACTI ARE REVOXELISED AT TWICE THE SIZE ----------
    //
    // (user 2026-09-19: "revoxelize the cactus in the desert. make them
    //  2x bigger".)
    //
    // `upscale` 1 is one pass of upscale2x -- the same machinery the big
    // mushrooms use. Every voxel becomes eight, so the saguaro grows in
    // world metres without the art being redrawn and without a second set
    // of files. It is a REVOXELISATION and not a scale on the instance:
    // the model really is twice as many voxels, so it meshes, collides and
    // can be cut at the same 10 cm grain as everything else.
    //
    // AFTER solidify, which is the order loadModelSet already runs in and
    // is the cheap way round -- filling the authored model floods an
    // eighth of the voxels, and upscaling a solid interior keeps it solid.
    //
    // ITS FOOTPRINT DOUBLES WITH IT, and the scatter reads that footprint
    // both for its own spacing and for the rock keep-out, so a 2x cactus
    // takes 2x the clearance without anything here saying so.
    // NO UPSCALE ANY MORE, AND THAT IS THE POINT. The nine .vox files ARE
    // the 2x set now -- revoxelised from source/glb/cactus.glb by
    // tools/glb2vox at twice the original height (4.4 m -> 8.8 m for the
    // tallest, the rest in proportion). Doubling them again here would
    // give 17 m cacti built out of 2x2x2 blocks, which is both halves of
    // what the ask was against.
    // -- NOT CONIFERS. See the `conifer` note on loadModelSet -----------
    //
    // The desert's greens are olive -- (106,123,46) down to (83,107,36),
    // read straight out of desert_shrub/*.vox -- and the needle treatment
    // lifts them 1.7x with a floor under the blue, which is what made them
    // render as a pale washed green that is in none of the art. A cactus
    // is a waxy succulent, not a backlit needle: it wants its own colour,
    // flat, which is what `false` here gives it.
    //
    // EVERY TRAILING ARGUMENT HAS TO BE NAMED to reach the last one, which
    // is the price of the append-only rule this signature is under.
    loadModelSet(cacti, &cacti_, true, false, 0u, false, /*upscale=*/0, nullptr, mat::AIR,
                 /*solidify=*/true, /*matchTol=*/Palette::kModelMatch,
                 /*bloomBase=*/mat::AIR, /*bloomCount=*/mat::CPINK_COUNT,
                 /*mossBase=*/mat::GRASS_0, /*revoxel=*/false, /*conifer=*/false);
    loadModelSet(shrubs, &shrubs_, true, false, 0u, false, 0, nullptr, mat::AIR,
                 /*solidify=*/true, /*matchTol=*/Palette::kModelMatch,
                 /*bloomBase=*/mat::AIR, /*bloomCount=*/mat::CPINK_COUNT,
                 /*mossBase=*/mat::GRASS_0, /*revoxel=*/false, /*conifer=*/false);
    privateOnly_ = false;
    // A CACTUS IS A WAXY SUCCULENT, NOT A BACKLIT LEAF: its greens mint
    // as foliage, and foliage is translucent, which lit a saguaro against
    // the sun as pale lime. Opaque and a little glossy, like the skin is.
    if (gen)
        for (ModelTemplate &t : cacti_)
            for (auto &pe : t.priv) {
                pe.second.translucency = 0.0f;
                pe.second.roughness = minf(pe.second.roughness, 0.7f);
            }
    // slot -> species, so the scatter can ask for a plant by what grows here
    if (gen && int(cacti_.size()) == desertgen::kCactusCount && int(shrubs_.size()) == desertgen::kShrubCount) {
        for (int i = 0; i < desertgen::kCactusCount; ++i) mesher_.cactusSpecies.push_back(desertgen::cactusSpeciesOf(i));
        for (int i = 0; i < desertgen::kShrubCount; ++i) mesher_.shrubSpecies.push_back(desertgen::shrubSpeciesOf(i));
    }
    std::printf("  desert   %d cacti, %d shrubs%s\n", int(cacti_.size()), int(shrubs_.size()),
                mesher_.cactusSpecies.empty() ? "" : " (generated, Sonoran species)");
}

void World::loadStructures() {
    // conifer = FALSE (user 2026-10-04, a shot of glowing voxels on the
    // foundation: "what are these lit up voxels on the cottage house? remove
    // those"). With it on, every green-dominant colour is minted as FOLIAGE
    // -- translucency 0.45 and 1.7x albedo, which is how a leaf lets the
    // sun through -- so the moss on the cottage's stone shone like a lamp
    // wherever the sun was behind the wall. A building's greens are paint.
    // ...AND ITS COLOURS ARE ITS OWN (user 2026-10-04: "the spark voxel still
    // isnt correct" -- against 6c0ab94). Loaded like any model set, the
    // cottage's few hundred colours took the wood's last free palette
    // entries, so the behaviour reservations that come after (app_load:
    // "reserve spark/ember/smoke/glow (exact minting)") found none and fell
    // back to the nearest -- spark and firefly glow both on 147, smoke on
    // 141 -- and the spark lost its own shade. privateOnly_ mints every one
    // into the cottage's own table, as the chaparral and the desert trees do.
    privateOnly_ = true;
    loadModelSet({asset("game/assets/build/cottage.vox")}, &structures_, false, true, 0u, false, /*upscale=*/0,
                 nullptr, mat::AIR, /*solidify=*/false, Palette::kModelMatch, mat::AIR, mat::CPINK_COUNT,
                 mat::GRASS_0, /*revoxel=*/false, /*conifer=*/false);
    privateOnly_ = false;
    structureGround_.clear();
    for (const ModelTemplate &t : structures_) {
        // ITS OWN GROUND: the highest layer at least 80% solid across the
        // footprint -- a diorama's plinth. That layer goes level with the
        // terrain's top, so the base is buried and the paving sits flush.
        int ground = -1;
        const size_t plane = size_t(t.sx) * size_t(t.sz);
        for (int y = 0; y < t.sy && !t.volume.empty(); ++y) {
            size_t solid = 0;
            const uint8_t *row = t.volume.data() + size_t(y) * plane;
            for (size_t k = 0; k < plane; ++k) solid += row[k] != 0;
            if (solid * 10 >= plane * 8) ground = y;
        }
        structureGround_.push_back(ground);
        std::printf("  build    structure %d: %d x %d x %d voxels, ground layer %d\n", int(structureGround_.size()) - 1,
                    t.sx, t.sy, t.sz, ground);
    }
}

void World::appendStructure(Chunk &c, PlacedStructure &ps) {
    V6Instance info{};
    Solid s;
    const RtInstanceDesc d = makeInstance(ps.p, &info, &s);
    ps.slot = int(c.decorDesc.size());
    c.decorDesc.push_back(d);
    c.decorInfo.push_back(info);
    const ModelTemplate &t = templateFor(ps.p.kind, ps.p.index);
    DecorAt q;
    q.kind = uint8_t(kStructureKind);
    q.index = uint16_t(ps.p.index);
    const int fx = (ps.p.yaw & 1) ? t.sz : t.sx, fz = (ps.p.yaw & 1) ? t.sx : t.sz;
    q.hx = 0.5f * float(fx) * VOXEL_M;
    q.hz = 0.5f * float(fz) * VOXEL_M;
    // the model's middle through the instance transform, then back half a footprint
    const float mx = 0.5f * float(t.sx) * VOXEL_M, mz = 0.5f * float(t.sz) * VOXEL_M;
    q.x = d.transform[0][0] * mx + d.transform[0][2] * mz + d.transform[0][3] - q.hx;
    q.z = d.transform[2][0] * mx + d.transform[2][2] * mz + d.transform[2][3] - q.hz;
    q.y = d.transform[1][3];
    c.decorAt.push_back(q);
    if (s.hx > 0.0f) {
        s.ownerChunk = ps.key;
        s.decorSlot = ps.slot;
        s.standable = true;
        s.interior = true;   // a BUILDING: its floors under you, its walls around you -- see Solid::interior
        c.solids.push_back(s);
    }
}

auto World::genCodeStamp() -> const std::string & {
    static const std::string s = [] {
        std::string st = sourceStamp({{"engine/src/world/pinegen.h", "", ""},
                                      {"engine/src/world/birchgen.h", "", ""},
                                      {"engine/src/world/borealgen.h", "", ""},
                                      {"engine/src/world/erraticgen.h", "", ""},
                                      {"engine/src/world/oakfloorgen.h", "", ""},
                                      {"engine/src/world/oakgen.h", "", ""},
                                      {"engine/src/world/shrubgen.h", "", ""},
                                      {"engine/src/world/plantgen.h", "", ""},
                                      {"engine/src/world/stonegen.h", "", ""},
                                      {"engine/src/world/desertgen.h", "", ""},
                                      {"engine/src/world/desertstone.h", "", ""},
                                      {"engine/src/world/swampgen.h", "", ""},
                                      {"engine/src/world/palmgen.h", "", ""},
                                      {"engine/src/world/islandgen.h", "", ""},
                                      {"engine/src/world/islandfloorgen.h", "", ""},
                                      {"engine/src/world/arcticgen.h", "", ""},
                                      {"engine/src/voxel/vox.h", "", ""},
                                      {"engine/src/core/noise.h", "", ""},
                                      {"engine/src/core/vecmath.h", "", ""},
                                      // "\n" FIRST, BOTH OF THEM: these two literals are
                                      // in this file too, and without a line start the
                                      // search found THEM -- a region of the six bytes
                                      // between them, so the registration code below
                                      // never reached the key. A literal holds a
                                      // backslash-n, never a newline, so it cannot match.
                                      {"engine/src/world/world.h", "\n    std::string genCacheKey() const {",
                                       "\n    // THE ASSET EDITOR'S STAGE"}});
        std::printf("  gencache keyed on %s\n", st.empty() ? "the build stamp (source not vouched for)" : st.c_str());
        if (st.empty()) st = __DATE__ " " __TIME__;
        return st;
    }();
    return s;
}

void World::saveGenCache() const {
    std::vector<uint8_t> b;
    const std::string key = genCacheKey();
    genPut32(b, uint32_t(key.size()));
    b.insert(b.end(), key.begin(), key.end());
    genPut32(b, uint32_t(chapBoreal_)), genPut32(b, uint32_t(chapLily_)), genPut32(b, uint32_t(chapOak_));
    genPut32(b, uint32_t(chapTropics_));
    genPut32(b, uint32_t(genModels_.size()));
    for (const auto &kv : genModels_) {
        genPut32(b, uint32_t(kv.first.size()));
        b.insert(b.end(), kv.first.begin(), kv.first.end());
        genPut32(b, uint32_t(kv.second.size()));
        for (const VoxModel &m : kv.second) {
            genPut32(b, uint32_t(m.sx)), genPut32(b, uint32_t(m.sy)), genPut32(b, uint32_t(m.sz));
            for (const auto &c : m.pal) b.insert(b.end(), c.begin(), c.end());
            // runs of (count, value), count up to 65535
            size_t i = 0;
            const size_t n = m.m.size();
            std::vector<uint8_t> rle;
            while (i < n) {
                const uint8_t v = m.m[i];
                size_t j = i + 1;
                while (j < n && m.m[j] == v && j - i < 65535) ++j;
                const uint32_t run = uint32_t(j - i);
                rle.push_back(uint8_t(run)), rle.push_back(uint8_t(run >> 8)), rle.push_back(v);
                i = j;
            }
            genPut32(b, uint32_t(rle.size()));
            b.insert(b.end(), rle.begin(), rle.end());
        }
    }
    // THE WRITE IS NOT WAITED FOR: the bytes are ours now, and a boot that
    // grew its models has already paid enough.
    const std::string path = genCachePath();
    std::thread([b = std::move(b), path] {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        const std::string tmp = path + ".tmp";
        if (FILE *f = std::fopen(tmp.c_str(), "wb")) {
            const bool ok = std::fwrite(b.data(), 1, b.size(), f) == b.size();
            std::fclose(f);
            if (ok) std::filesystem::rename(tmp, path, ec);   // never a half-written cache under the real name
        }
        // ...AND THE OLD ONES GO. Every build wrote a new 86 MB file under
        // a new key and nothing ever removed one: 44 of them, 3.8 GB, were
        // sitting in the folder on 2026-09-29. The newest few stay, so two
        // launchers (see the key's note on dirs) keep a cache each.
        std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> old;
        for (const auto &e : std::filesystem::directory_iterator(std::filesystem::path(path).parent_path(), ec)) {
            const std::string n = e.path().filename().string();
            if (n.rfind("genmodels-", 0) == 0 && e.path().extension() == ".bin")
                old.push_back({e.last_write_time(ec), e.path()});
        }
        std::sort(old.begin(), old.end(), [](const auto &x, const auto &y) { return x.first > y.first; });
        for (size_t i = 4; i < old.size(); ++i)
            if (old[i].second != std::filesystem::path(path)) std::filesystem::remove(old[i].second, ec);
    }).detach();
}

bool World::loadGenCache() {
    std::vector<uint8_t> b;
    {
        FILE *f = std::fopen(genCachePath().c_str(), "rb");
        if (!f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (sz <= 0) { std::fclose(f); return false; }
        b.resize(size_t(sz));
        const bool ok = std::fread(b.data(), 1, b.size(), f) == b.size();
        std::fclose(f);
        if (!ok) return false;
    }
    size_t o = 0;
    uint32_t n = 0;
    if (!genGet32(b, o, &n) || o + n > b.size()) return false;
    if (std::string(reinterpret_cast<const char *>(&b[o]), n) != genCacheKey()) return false;
    o += n;
    uint32_t cb = 0, cl = 0, co = 0, ci = 0, entries = 0;
    if (!genGet32(b, o, &cb) || !genGet32(b, o, &cl) || !genGet32(b, o, &co) || !genGet32(b, o, &ci) ||
        !genGet32(b, o, &entries))
        return false;
    std::unordered_map<std::string, std::vector<VoxModel>> out;
    for (uint32_t e = 0; e < entries; ++e) {
        uint32_t kl = 0, nm = 0;
        if (!genGet32(b, o, &kl) || o + kl > b.size()) return false;
        std::string key(reinterpret_cast<const char *>(&b[o]), kl);
        o += kl;
        if (!genGet32(b, o, &nm)) return false;
        std::vector<VoxModel> ms(nm);
        for (VoxModel &m : ms) {
            uint32_t sx = 0, sy = 0, sz = 0, rl = 0;
            if (!genGet32(b, o, &sx) || !genGet32(b, o, &sy) || !genGet32(b, o, &sz)) return false;
            if (o + m.pal.size() * 4 > b.size()) return false;
            for (auto &c : m.pal) {
                for (int k = 0; k < 4; ++k) c[size_t(k)] = b[o + size_t(k)];
                o += 4;
            }
            if (!genGet32(b, o, &rl) || o + rl > b.size() || rl % 3) return false;
            m.sx = int(sx), m.sy = int(sy), m.sz = int(sz);
            const size_t total = size_t(sx) * sy * sz;
            m.m.resize(total);
            size_t w = 0;
            for (size_t r = o; r < o + rl; r += 3) {
                const size_t run = size_t(b[r]) | size_t(b[r + 1]) << 8;
                if (w + run > total) return false;
                std::memset(m.m.data() + w, b[r + 2], run);
                w += run;
            }
            if (w != total) return false;
            o += rl;
        }
        out[key] = std::move(ms);
    }
    genModels_ = std::move(out);
    chapBoreal_ = int(cb), chapLily_ = int(cl), chapOak_ = int(co), chapTropics_ = int(ci);
    return true;
}

void World::generateModels() {
    const auto t0 = std::chrono::steady_clock::now();
    genModels_.clear();
    if (!std::getenv("V2_NO_GEN_CACHE") && loadGenCache()) {
        std::printf("  generated models from the cache: %zu sets in %.0f ms\n", genModels_.size(),
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        return;
    }
    // EVERY SET AT ONCE (user 2026-09-27: "speed up ... the initial loading
    // screen"). Each generator is a pure function of its seed, and they ran
    // one after another -- 7.4 s of the --tahoe boot, the erratics alone ~3 s
    // on one thread. Launched together here and registered below in the old
    // order, so genModels_ comes out exactly as it did.
    const bool snow = treeSnowWanted(), shrubs = terrain.sierraShrubs, oakWood = terrain.hasOakMap(),
               birchWood = terrain.birch();
    auto run = [](auto fn) { return std::async(std::launch::async, fn); };
    auto fPines = run([snow] {
        std::pair<std::vector<VoxModel>, std::vector<VoxModel>> r;
        r.first = generatePines(0x9A1E5EEDu);
        if (snow) {
            // each copy on its own task: 58 of them one after another were
            // the longest single thread of the whole generation
            std::vector<std::future<VoxModel>> dress;
            for (size_t i = 0; i < r.first.size(); ++i)
                dress.push_back(std::async(std::launch::async, [&r, i] {
                    return pgSnowDressed(r.first[i], 0x5A0Du + uint32_t(i) * 0x9E37u);
                }));
            for (auto &f : dress) r.second.push_back(f.get());
        }
        return r;
    });
    auto fCone = run([] { return generatePinecone(0xC0DE5EEDu); });
    auto fShrubs = run([shrubs] { return shrubs ? generateSierraShrubs(0x5C4A5EEDu) : std::vector<VoxModel>{}; });
    auto fBoreal = run([shrubs] { return shrubs ? generateBorealUnderstory(0xB0E45EEDu) : std::vector<VoxModel>{}; });
    auto fPads = run([shrubs] { return shrubs ? generateLilyPads(0x11E5EEDu) : std::vector<VoxModel>{}; });
    // THE ISLAND'S GROUND PLANTS (islandfloorgen.h): kind 9, last in the set.
    auto fTropicsFloor = run([shrubs, this] {
        return shrubs && terrain.hasTropicsMap() ? generateIslandFloor(0x15F1005Eu) : std::vector<VoxModel>{};
    });
    auto fOakFloor =
        run([shrubs, oakWood] { return shrubs && oakWood ? generateOakFloor(0x0F1005EDu) : std::vector<VoxModel>{}; });
    auto fOaks = run([oakWood] { return oakWood ? oakgen::generateOakSet(0x0A4E5EEDu) : std::vector<VoxModel>{}; });
    // one task per slot: these generators run their slots in order, which
    // left one thread growing 48 birches while the rest sat idle
    auto perSlot = [&run](bool on, int n, auto one) {
        std::vector<std::future<VoxModel>> fs;
        if (on)
            for (int k = 0; k < n; ++k) fs.push_back(run([one, k] { return one(k); }));
        return fs;
    };
    auto collect = [](std::vector<std::future<VoxModel>> &fs) {
        std::vector<VoxModel> out;
        out.reserve(fs.size());
        for (auto &f : fs) out.push_back(f.get());
        return out;
    };
    auto fErr = perSlot(oakWood, stonegen::kSgSlots, [](int k) { return erraticgen::egGenerateOne(k, 0xE44A5EEDu); });
    // (not birchWood: the birch wood stands the hand-made sixteen again -- see loadPines)
    auto fBirch = perSlot(false, birchgen::kCount, [](int k) { return birchgen::growBirch(0xB12C5EEDu, k); });
    auto fStones = perSlot(true, stonegen::kSgSlots, [](int k) { return stonegen::sgGenerateOne(k, 0x57035EEDu); });
    // THE MEASURED DESERT'S PLANTS AND STONES (desertgen.h,
    // desertstone.h) -- only where the world has a desert region.
    const bool desertWood = terrain.hasDesertMap();
    auto fDCacti = perSlot(desertWood, desertgen::kCactusCount, [](int k) {
        return desertgen::dgGrow(desertgen::kCactusSlots[k], desertgen::dgSlotSeed(0xDE5E27EDu, 1, k));
    });
    auto fDShrubs = perSlot(desertWood, desertgen::kShrubCount, [](int k) {
        return desertgen::dgGrow(desertgen::kShrubSlots[k], desertgen::dgSlotSeed(0xDE5E27EDu, 2, k));
    });
    auto fDTrees = perSlot(desertWood, desertgen::kTreeCount, [](int k) {
        return desertgen::dgGrow(desertgen::kTreeSlots[k], desertgen::dgSlotSeed(0xDE5E27EDu, 3, k));
    });
    auto fDStones = perSlot(desertWood, stonegen::kSgSlots, [](int k) { return desertstone::dsGenerateOne(k, 0xDE5E57EDu); });
    // THE ISLAND'S PALMS (palmgen.h) AND BROADLEAVES (islandgen.h, grown by pgTree).
    const bool tropicsWood = terrain.hasTropicsMap();
    auto fPalms = perSlot(tropicsWood, palmgen::kCount, [](int k) { return palmgen::grow(0x9A1A5EEDu, k); });
    auto fIsTrees = perSlot(tropicsWood, islandgen::kCount, [](int k) { return islandgen::grow(0x15A7DEEDu, k); });
    // THE CYPRESS SWAMP'S TREES AND UNDERSTORY (swampgen.h).
    const bool swampWood = terrain.hasSwampMap();
    auto fSTrees = perSlot(swampWood, swampgen::kTreeCount, [](int k) {
        return swampgen::swGrow(swampgen::kTreeSlots[k], swampgen::swSlotSeed(0x5A4B9u, 1, k));
    });
    auto fSShrubs = perSlot(swampWood, swampgen::kShrubCount, [](int k) {
        return swampgen::swGrow(swampgen::kShrubSlots[k], swampgen::swSlotSeed(0x5A4B9u, 2, k));
    });
    // THE MEASURED ARCTIC'S WINTER SHRUBS (arcticgen.h), planted at the
    // point cloud's shrubs -- see ChunkMesher::arcticShrubPlant.
    const bool arcticWood = terrain.hasArcticMap();
    auto fAShrubs = perSlot(arcticWood, arcticgen::kShrubCount,
                            [](int k) { return arcticgen::acGrowShrub(k, 0xA5C71C0u); });
    auto fFlowers = run([] { return generateFlowers(0xF10E5EEDu); });
    auto fMush = run([] { return generateMushrooms(0x5A0E5EEDu); });
    auto fBrown = run([] { return generateBrownMushrooms(0xB01E7EEDu); });   // the swamp's bolete

    auto pr = fPines.get();
    std::vector<VoxModel> &pines = pr.first;
    // ...AND EACH ONE DRESSED IN SNOW, for the trees in the peaks' snowpack
    // -- see pgSnowDressed and loadPines. Only where the peaks carry snow.
    for (size_t i = 0; i < pr.second.size(); ++i)
        genModels_[pineDir + "/pine_snow_" + std::to_string(i + 1) + ".vox"] = {std::move(pr.second[i])};
    for (size_t i = 0; i < pines.size(); ++i)
        genModels_[pineDir + "/pine_" + std::to_string(i + 1) + ".vox"] = {std::move(pines[i])};
    genModels_[decorDir + "/pinecone.vox"] = {fCone.get()};
    // The chaparral has no file it replaces: the path is only its key -- the
    // Sierra's shrubs, then the Boundary Waters' understory (whose last slots
    // are the Sierra's logs and stumps), the lily pads, the oak wood's floor.
    {
        std::vector<VoxModel> sh = fShrubs.get(), bo = fBoreal.get(), pads = fPads.get(), of = fOakFloor.get(),
                              isf = fTropicsFloor.get();
        if (shrubs) {
            std::vector<VoxModel> &set = genModels_[decorDir + "/chaparral.vox"];
            set = std::move(sh);
            chapBoreal_ = 0, chapLily_ = 0, chapOak_ = 0, chapTropics_ = 0;
            for (VoxModel &m : bo) set.push_back(std::move(m));
            chapBoreal_ = borealgen::kBgCount;
            for (VoxModel &m : pads) set.push_back(std::move(m)), ++chapLily_;
            for (VoxModel &m : of) set.push_back(std::move(m)), ++chapOak_;
            for (VoxModel &m : isf) set.push_back(std::move(m)), ++chapTropics_;
        }
    }
    // THE MEASURED OAK WOOD'S TREES AND STONES -- see loadPines and loadRocks.
    {
        std::vector<VoxModel> oaks = fOaks.get(), errs = collect(fErr);
        for (size_t i = 0; i < oaks.size(); ++i)
            genModels_[oakDir + "/oak_gen_" + std::to_string(i + 1) + ".vox"] = {std::move(oaks[i])};
        for (size_t i = 0; i < errs.size(); ++i)
            genModels_[decorDir + "/rocks/erratic_" + std::to_string(i + 1) + ".vox"] = {std::move(errs[i])};
    }
    // THE BIRCHES, birchgen.h, registered as birch_trees/17.vox .. 64.vox.
    {
        std::vector<VoxModel> birches = collect(fBirch);
        for (size_t i = 0; i < birches.size(); ++i)
            genModels_[birchDir + "/" + std::to_string(17 + i) + ".vox"] = {std::move(birches[i])};
    }
    static const char *kRockNames[26] = {
        "BIG_1_BiG_0", "Big_2_BiG_0", "Big_3_BiG_0", "Big_4_BiG_0", "Big_5_BiG_0",
        "Mid_1_MID_0", "Mid_2_MID_0", "Mid_3_MID_0", "Mid_4_MID_0", "Mid_4_MID_0_001", "Mid_5_MID_0",
        "Runic_1_Runic_0", "Runic_2_Runic_0", "Runic_3_Runic_0", "Runic_4_Runic_0", "Runic_5_Runic_0",
        "Runic_6_Runic_0", "Runic_7_Runic_0", "Small_1_SMall_0", "Small_2_SMall_0", "Small_3_SMall_0",
        "Small_4_SMall_0", "Small_5_SMall_0", "Small_6_SMall_0", "Small_7_SMall_0", "Small_8_SMall_0"};
    std::vector<VoxModel> stones = collect(fStones);
    for (size_t i = 0; i < stones.size() && i < 26; ++i)
        genModels_[decorDir + "/rocks/" + kRockNames[i] + ".vox"] = {std::move(stones[i])};
    genModels_[decorDir + "/flowers.vox"] = fFlowers.get();
    genModels_[decorDir + "/mushroom.vox"] = fMush.get();
    genModels_[decorDir + "/mushroom_brown.vox"] = fBrown.get();
    // The desert's: keys only, no files -- see loadDesert, loadRocks, loadPines.
    {
        std::vector<VoxModel> dc = collect(fDCacti), ds = collect(fDShrubs), dt = collect(fDTrees), dst = collect(fDStones);
        for (size_t i = 0; i < dc.size(); ++i) genModels_[desertCactusPath(int(i))] = {std::move(dc[i])};
        for (size_t i = 0; i < ds.size(); ++i) genModels_[desertShrubPath(int(i))] = {std::move(ds[i])};
        for (size_t i = 0; i < dt.size(); ++i) genModels_[desertTreePath(int(i))] = {std::move(dt[i])};
        for (size_t i = 0; i < dst.size(); ++i) genModels_[desertStonePath(int(i))] = {std::move(dst[i])};
        if (!dc.empty())
            std::printf("  generated the desert: %zu cacti, %zu shrubs, %zu trees, %zu stones\n", dc.size(), ds.size(),
                        dt.size(), dst.size());
        std::vector<VoxModel> swt = collect(fSTrees), sws = collect(fSShrubs);
        for (size_t i = 0; i < swt.size(); ++i) genModels_[swampTreePath(int(i))] = {std::move(swt[i])};
        for (size_t i = 0; i < sws.size(); ++i) genModels_[swampShrubPath(int(i))] = {std::move(sws[i])};
        if (!swt.empty()) std::printf("  generated the swamp: %zu trees, %zu understory\n", swt.size(), sws.size());
        std::vector<VoxModel> ipm = collect(fPalms), itr = collect(fIsTrees);
        for (size_t i = 0; i < ipm.size(); ++i) genModels_[tropicsPalmPath(int(i))] = {std::move(ipm[i])};
        for (size_t i = 0; i < itr.size(); ++i) genModels_[tropicsTreePath(int(i))] = {std::move(itr[i])};
        if (!ipm.empty()) std::printf("  generated the island: %zu palms, %zu broadleaves\n", ipm.size(), itr.size());
        std::vector<VoxModel> ash = collect(fAShrubs);
        for (size_t i = 0; i < ash.size(); ++i) genModels_[arcticShrubPath(int(i))] = {std::move(ash[i])};
        if (!ash.empty()) std::printf("  generated the arctic: %zu winter shrubs\n", ash.size());
    }
    std::printf("  generated %zu pines, a pinecone, %zu stones, %zu flowers, %zu mushrooms in %.0f ms\n",
                pines.size(), stones.size(), genModels_[decorDir + "/flowers.vox"].size(),
                genModels_[decorDir + "/mushroom.vox"].size(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    if (!std::getenv("V2_NO_GEN_CACHE")) saveGenCache();   // the next boot reads these instead
}

}  // namespace v2
