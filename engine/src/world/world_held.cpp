// ---------------------------------------------------------------------------
// world_held.cpp -- World's the tool in the player's hand and a flyer's frame, as geometry.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"
#include <chrono>
#include <cstdlib>

namespace v2 {

void World::reportVolumes() const {
    struct Row { const char *name; const std::vector<ModelTemplate> *v; };
    const Row rows[] = {{"pines/birches", &pines_}, {"rocks", &rocks_},
                        {"flowers", &flowers_},     {"mushrooms", &mushrooms_},
                        {"pinecones", &pinecones_}, {"hives", &hives_},
                        {"fruit", &fruit_}};
    size_t total = 0, solidTotal = 0;
    for (const Row &r : rows) {
        size_t bytes = 0, solid = 0;
        for (const ModelTemplate &m : *r.v) {
            bytes += m.volume.size();
            if (m.solidCount >= 0) {
                solid += size_t(m.solidCount);
                continue;
            }
            for (uint8_t v : m.volume)
                if (v) ++solid;
        }
        total += bytes;
        solidTotal += solid;
        if (!r.v->empty())
            std::printf("  volume   %-14s %2zu models %8.2f MB  %4.1f%% solid\n",
                        r.name, r.v->size(), double(bytes) / 1048576.0,
                        bytes ? 100.0 * double(solid) / double(bytes) : 0.0);
    }
    std::printf("  volume   %-14s          %8.2f MB  (%.1f M solid voxels)\n",
                "TOTAL", double(total) / 1048576.0, double(solidTotal) / 1e6);
    std::fflush(stdout);
}

// EACH HELD MODEL'S VOXELS, AS MESHED (user 2026-12-03, "the text is still dissapering"): the bench's words are cut where
// the tool in the hand covers them (app_mapedit's hand mask), and that needs the shape the hand actually DRAWS -- a held
// model keeps no grid (HeldModel::vol is the flyers'), and its file is not always it (the flint and steel is drawn from a
// union box of its pieces, its white piece apart). Kept here, beside the mesh, by index; on the heap, so a reload of
// this file does not run a destructor over another module's vector. Models made before this code was in hold none
struct HeldVolRec { int sx = 0, sy = 0, sz = 0; std::vector<uint8_t> a; };
std::vector<HeldVolRec> *gHeldVolReg = nullptr;   // (made on first use: a blink reload runs no new global's initialiser)
void heldVolKeep(int index, const VoxAsset &a) {
    if (index < 0) return;
    if (!gHeldVolReg) gHeldVolReg = new std::vector<HeldVolRec>();
    if (size_t(index) >= gHeldVolReg->size()) gHeldVolReg->resize(size_t(index) + 1);
    HeldVolRec &r = (*gHeldVolReg)[size_t(index)];
    r.sx = a.sx, r.sy = a.sy, r.sz = a.sz;
    r.a.resize(a.a.size());
    for (size_t q = 0; q < a.a.size(); ++q) r.a[q] = a.a[q] ? 1 : 0;
}
// a held model's voxels (1 = solid, x + z sx + y sx sz) and its box; null when it was made before this kept them
const std::vector<uint8_t> *heldModelVoxels(int index, int *sx, int *sy, int *sz) {
    if (index < 0 || !gHeldVolReg || size_t(index) >= gHeldVolReg->size() || (*gHeldVolReg)[size_t(index)].a.empty()) return nullptr;
    const HeldVolRec &r = (*gHeldVolReg)[size_t(index)];
    *sx = r.sx, *sy = r.sy, *sz = r.sz;
    return &r.a;
}

int World::addHeldVox(const VoxModel &mo, const std::string &path, int *sx, int *sy, int *sz,
                   int selfMergeTol) {
    // WHOLE, NOT TRIMMED. A held model's pose is measured from the middle
    // of its grid, and a strip's frames have to share one -- see
    // toWorldWhole for what trimming does to a bow.
    VoxAsset a = toWorldWhole(mo);
    if (a.sx <= 0) {
        std::fprintf(stderr, "v2: held item %s is empty -- skipped\n", path.c_str());
        return -1;
    }

    // ONLY THE ENTRIES THE MODEL USES, exactly as loadDecor does:
    // registering all 255 of a file's palette floods a table that is 255
    // entries for the whole world, and past the end forModelColor returns
    // AIR and real voxels stop being drawn.
    std::vector<uint8_t> idOfEntry(256, mat::AIR);
    std::vector<bool> used(256, false);
    for (uint8_t v : a.a) used[v] = true;
    // -------------------------------------------------------------------
    // THE TOOLS' GREYS ARE THEIR OWN, AND A TRY AT CHANGING THAT FAILED.
    //
    // "the axe doesnt show the right pallette" / "keep pursuing a fix for
    // the grey pallette on the stone tools. it is not right" (user
    // 2026-09-13). The measurement, so nobody has to take it again:
    //
    //   * The three heads are authored as SEVEN PURE NEUTRALS, 107 to 147,
    //     every channel equal.
    //   * Every colour they ask for they GET. Eight of the axe's fourteen
    //     are byte-exact; the worst shift is 7 of 255 on one grey, where
    //     kQuantStep merges it with a neighbour. Roughness, specular and
    //     translucency are bark's on all fourteen. Nothing is foliage,
    //     nothing comes back AIR, the table is not full.
    //   * Rendered on the asset deck -- white floor, open sky -- the head
    //     measures sRGB (164, 165, 167). Neutral, and bright. The palette
    //     and the renderer are both doing their job.
    //   * Rendered in the birch wood it measures (51, 66, 61). The light
    //     there is green: a WHITE birch trunk in the same frame measures
    //     (147, 160, 133) and the grass (17, 37, 23), while a cloud
    //     measures (235, 235, 236), which is the white balance being right.
    //
    // So the grey is grey and the wood is green. WHAT WAS TRIED: lending
    // the heads the world's own stone, the way the floor borrows the pines'
    // greens and the dug stone borrows the boulders' (see GRASS_0,
    // STONE_0). It is the right instinct and it measured WORSE -- the
    // boulders' ramp is bottom-heavy (50 49 43 ... 142 138 136, four of its
    // six shades under 72), so a head mapped across it rendered at 54
    // against the authored 66 and read as a black slab rather than as
    // stone. There are not enough light shades in this world's stone to
    // carry a tool head's ramp. Reverted.
    //
    // WHAT IS LEFT is the light, and v1 answers it with a VIEW-MODEL LIGHT:
    // heldLight() in its PRE block, "ONE shading model for everything
    // carried in front of the eye", built from sun, sky and a WARM GROUND
    // BOUNCE -- whose own note records the same symptom from the other
    // side, "without it side faces are sky-only (cool + dark) and the axe
    // handle read grey-brown". v2 has no such thing on purpose: the user's
    // rule is that everything is hit in the same shader pass with the same
    // lighting, and a held item lit by its own lamp is exactly the
    // exception that rule forbids. That trade is the user's to make.
    // -------------------------------------------------------------------
    // -------------------------------------------------------------------
    // A HELD ITEM KEEPS ITS OWN SHADING RAMP.
    //
    // See Palette::kQuantStep. The world's colours merge when they are
    // within ten of each other, because 372 colours do not fit in a table
    // of 255 -- and the stone axe's head is a SEVEN STEP grey ramp whose
    // steps are six and seven apart. Merging took two of them away and
    // flattened nineteen hand-painted voxels into five shades. That is what
    // "the stone tools' palette is not right" was, and it arrived with the
    // fix for the overflow rather than before it.
    //
    // TWO WAYS TO BE WRONG, AND THE FIRST FIX ONLY CAUGHT ONE OF THEM.
    //
    // A held colour can lose a step against ITSELF -- two of its own shades
    // in one bucket -- and it can be bent to a colour the WORLD already
    // minted. An earlier pass here fixed only the first, so the axe kept
    // all seven of its greys and then three of them rendered as somebody
    // else's stone: 113 came back as 111, 134 as 130, 140 as 144.
    //
    // v1 HIT THIS AND ITS NOTE IS THE SPECIFICATION. Beside its own held
    // axe loader, word for word:
    //
    //     "PIN THE HELD TOOL'S COLOURS INTO THE PALETTE, EXACTLY ... the
    //      noTol exemption that keeps the rest of the stone kit exact
    //      cannot reach it ... At PAL_TOL 8 that put one axe shade 7/255
    //      off ... the tool the player stares at stays byte-accurate."
    //
    // PAL_TOL 8 is this file's kQuantStep 10, "one axe shade 7/255 off" is
    // the same measurement taken here, and the answer is the same answer:
    // the held kit is exempt. Not the colours that happen to collide -- ALL
    // of them, which is the only description of a held item's colour worth
    // having.
    //
    // AND IT IS EVERY HELD ITEM, not only the stone kit v1 names, because
    // the measurement says the rest is free: the table reads 250 of 255
    // with the three tools exempt and 250 of 255 with all of them, the
    // bow's own colours being already distinct at this tolerance. There is
    // no reason to leave a bowstring four units off for nothing.
    //
    // WHAT IT COSTS is ten entries against the world's merged 240, and the
    // report prints the total at every start. The world's 372 colours still
    // quantise; it is only the two dozen voxels in front of the eye that do
    // not.
    // -------------------------------------------------------------------
    // -- THE MODEL'S OWN RAMPS, FOLDED FIRST -- see selfMergeTol -------
    //
    // Each used entry either becomes a representative or points at an
    // earlier one within tolerance. Only representatives reach the palette,
    // and they reach it EXACTLY.
    std::vector<int> repOf(256, 0);
    if (selfMergeTol > 0) {
        std::vector<int> reps;
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)]) continue;
            const std::array<uint8_t, 4> &c = mo.pal[size_t(e) - 1];
            int hit = 0;
            for (int r : reps) {
                const std::array<uint8_t, 4> &q = mo.pal[size_t(r) - 1];
                const int dr = int(q[0]) - int(c[0]), dg = int(q[1]) - int(c[1]),
                          db = int(q[2]) - int(c[2]);
                if (dr * dr + dg * dg + db * db <= selfMergeTol * selfMergeTol) {
                    hit = r;
                    break;
                }
            }
            if (hit) {
                repOf[size_t(e)] = hit;
            } else {
                reps.push_back(e);
                repOf[size_t(e)] = e;
            }
        }
    }
    // See World::privateModelEntry -- the kit registers EXACTLY, so a
    // refusal here is a tool wearing the nearest thing the wood owns.
    bool entryRefused[256] = {};
    std::vector<std::pair<uint8_t, MaterialLook>> priv;
    int minted = 0, lost = 0;
    for (int e = 1; e <= 255; ++e)
        if (used[size_t(e)]) {
            // A MERGED ENTRY TAKES ITS REPRESENTATIVE'S ID, which has
            // already been minted because reps are met first in this walk.
            const int src = (selfMergeTol > 0 && repOf[size_t(e)] != e) ? repOf[size_t(e)] : e;
            if (src != e) {
                idOfEntry[size_t(e)] = idOfEntry[size_t(src)];
                continue;
            }
            // NOT A CONIFER, AND THE SEEDS ARE HOW THAT WAS FOUND.
            // forModelColor's second argument turns any GREEN-DOMINANT
            // colour into pine foliage: albedo x 1.7, translucency 0.45,
            // waxy roughness -- which is right for a needle and is nonsense
            // for anything else. The kit passed `true` since it was written
            // and it never mattered, because a stone axe and a wooden bow
            // have no green in them.
            //
            // seeds.vox IS THREE GREENS. Measured: "worst colour shift
            // 47/255" on a model registered EXACTLY, which is a
            // contradiction until you see that the entry is not being
            // stored as asked. The held seeds were being drawn as three
            // translucent pine needles, and that is also why they did not
            // match the seeds planted in the ground -- those come from the
            // fixed palette range, which no foliage rule touches.
            //
            // addFlyerModel already passes false and says why: "what the
            // green rule does to a lime butterfly's wing".
            // A FORCED COLOUR (forceModelColour) takes its material and nothing else -- the hand torch's flame is
            // the sparks' own voxel (user 2026-10-12), as addFlyerModel does for the owl's eyes
            {
                const auto &pc = mo.pal[size_t(e) - 1];
                const uint32_t key = uint32_t(pc[0]) << 16 | uint32_t(pc[1]) << 8 | uint32_t(pc[2]);
                bool forced = false;
                for (const auto &fc : forcedColour_)
                    if (fc.first == key && fc.second != mat::AIR) idOfEntry[size_t(e)] = fc.second, forced = true;
                if (forced) {
                    ++minted;
                    continue;
                }
            }
            idOfEntry[size_t(e)] = palette.forModelColor(
                mo.pal[size_t(e) - 1], /*conifer=*/false, /*exact=*/true, 0, false,
                &entryRefused[size_t(e)]);
            if (idOfEntry[size_t(e)] != mat::AIR)
                ++minted;
            else
                ++lost;
        }
    // -- WHAT THE WOOD HAD NO ROOM FOR GOES IN THIS TOOL'S OWN TABLE --
    //
    // A SECOND PASS, because a private slot may not collide with an id
    // this model already wears and the first pass is what decides those.
    // BEFORE the shift report below, which reads the colour back out of
    // the table to measure what it got -- run after, it would measure the
    // snap this just replaced and report a shift that is no longer there.
    {
        std::vector<uint8_t> mine(256, 0);
        for (int e = 1; e <= 255; ++e)
            if (used[size_t(e)]) mine[size_t(idOfEntry[size_t(e)])] = 1;
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)] || !entryRefused[size_t(e)]) continue;
            const uint8_t pid = privateModelEntry(mo.pal[size_t(e) - 1],
                                                  /*conifer=*/false, /*exact=*/true,
                                                  mine, &priv);
            if (pid == mat::AIR) continue;   // no room even here: keep the snap
            idOfEntry[size_t(e)] = pid;
            mine[size_t(pid)] = 1;
        }
    }
    // THE SHIFT REPORT BELOW CANNOT SEE THIS. It compares the colours that
    // resolved, and skips the ones that did not -- so a held model starved
    // by a full table reported "worst colour shift 0/255" while its voxels
    // quietly stopped being drawn. Count them here, where the answer is
    // still in hand.
    if (lost)
        std::fprintf(stderr,
                     "v2: held item %s -- PALETTE FULL, %d of its colours came back AIR; "
                     "those voxels will not be drawn\n",
                     path.c_str(), lost);
    // -- AND THE REPORT IS A MEASUREMENT, NOT A CLAIM ------------------
    //
    // Every colour is read back OUT of the table it was just written to and
    // compared with the one the artist picked. "Byte-accurate" is then
    // something this line has checked rather than something the code above
    // believes about itself -- which is the difference between catching the
    // 7/255 shift and shipping it twice.
    {
        int worst = 0;
        // ...AND WHICH COLOUR IT WAS, because "worst shift 171/255" names a
        // MAGNITUDE and the thing you need is the colour -- see the held
        // wheat, whose one red voxel was the whole report.
        int worstE = 0, wantRGB[3] = {0, 0, 0}, gotRGB[3] = {0, 0, 0};
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)] || idOfEntry[size_t(e)] == mat::AIR) continue;
            const std::array<uint8_t, 4> &want = mo.pal[size_t(e) - 1];
            // -- READ IT OUT OF THE TABLE THIS MODEL ACTUALLY DRAWS FROM
            //
            // A private entry lives in the MODEL's own table at
            // matBase + id, not in the wood's -- see privateModelEntry.
            // Reading `palette[id]` for one of those reports the wood's
            // colour at a slot the model has taken over, which is a
            // different colour entirely and always looks like a bug:
            // the held wheat's red "resolved" to a pale blue that nothing
            // ever drew. Prefer the private look when there is one.
            const Vec3 *pv = nullptr;
            for (const auto &pr : priv)
                if (pr.first == idOfEntry[size_t(e)]) { pv = &pr.second.albedo; break; }
            const Vec3 &got = pv ? *pv : palette[idOfEntry[size_t(e)]].albedo;
            const float lin[3] = {got.x, got.y, got.z};
            int eWorst = 0, eGot[3] = {0, 0, 0};
            for (int k = 0; k < 3; ++k) {
                // Linear back to sRGB -- the inverse of what forModelColor
                // stored, so the comparison is in the units the file is in.
                const float l = maxf(0.0f, minf(1.0f, lin[k]));
                const float srgb = l <= 0.0031308f
                                       ? l * 12.92f
                                       : 1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f;
                const int d = int(srgb * 255.0f + 0.5f) - int(want[size_t(k)]);
                eGot[k] = int(srgb * 255.0f + 0.5f);
                eWorst = maxi(eWorst, d < 0 ? -d : d);
            }
            if (eWorst > worst) {
                worst = eWorst;
                worstE = e;
                for (int k = 0; k < 3; ++k) {
                    wantRGB[k] = int(want[size_t(k)]);
                    gotRGB[k] = eGot[k];
                }
            }
        }
        if (worst > 8)
            std::printf("  held     %s -- entry %d asked rgb(%d,%d,%d) and got "
                        "rgb(%d,%d,%d) as id %d\n",
                        path.c_str(), worstE, wantRGB[0], wantRGB[1], wantRGB[2],
                        gotRGB[0], gotRGB[1], gotRGB[2],
                        worstE ? int(idOfEntry[size_t(worstE)]) : 0);
        std::printf("  held     %-58s worst colour shift %d/255\n",
                    path.c_str() + (path.size() > 58 ? path.size() - 58 : 0), worst);
        // -- ...AND THE REST OF THE LOOK, WHICH THE SHIFT CANNOT SEE ----
        //
        // (user 2026-09-21: "STILL the hand held wheat is still not
        //  authoring the colors correctly".)
        //
        // THE SHIFT COMPARES ALBEDO AND NOTHING ELSE, so it reports 0/255
        // for an entry whose colour is exact and whose SURFACE is a pine
        // needle -- translucent, waxy, and lit as foliage. That is a wrong
        // colour on screen and a perfect score on the report, which is how
        // this got signed off twice. V2_HELD_LOOK=1 prints what was
        // actually stored.
        if (std::getenv("V2_HELD_LOOK") != nullptr) {
            for (int e = 1; e <= 255; ++e) {
                if (!used[size_t(e)] || idOfEntry[size_t(e)] == mat::AIR) continue;
                const uint8_t id = idOfEntry[size_t(e)];
                const MaterialLook *lk = nullptr;
                for (const auto &pr : priv)
                    if (pr.first == id) { lk = &pr.second; break; }
                const MaterialLook &L = lk ? *lk : palette[id];
                const std::array<uint8_t, 4> &w = mo.pal[size_t(e) - 1];
                // -- THE STORED ALBEDO, WHICH IS THE WHOLE QUESTION ------
                //
                // (user 2026-09-21: "the hand held wheat is still turning
                //  light blue where the red voxel is", with a picture of it.)
                //
                // THIS PROBE USED TO PRINT THE AUTHORED COLOUR AND THE
                // SURFACE AND CALL THAT "the look". It never printed what the
                // entry actually RENDERS as -- so a red voxel stored as a blue
                // one read exactly like a red voxel stored correctly, and the
                // report was signed off as "byte-exact" twice on the strength
                // of it. A probe that cannot show the defect it was written
                // for is not evidence of that defect being absent.
                //
                // Converted back to sRGB so the two columns compare by eye:
                // the authored side is bytes, the stored side is linear.
                const Vec3 &al = L.albedo;
                auto toB = [](float c) {
                    const float g = c <= 0.0031308f
                                        ? c * 12.92f
                                        : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
                    return int(clampf(g, 0.0f, 1.0f) * 255.0f + 0.5f);
                };
                const int sr = toB(al.x), sg = toB(al.y), sb = toB(al.z);
                const int worstCh = maxi(maxi(absi(sr - int(w[0])), absi(sg - int(w[1]))),
                                         absi(sb - int(w[2])));
                std::printf("           e%-3d rgb(%3d,%3d,%3d) -> id %3d %s  "
                            "stored rgb(%3d,%3d,%3d) d%-3d%s  "
                            "rough %.2f spec %.2f trans %.2f  foliage %d blossom %d\n",
                            e, int(w[0]), int(w[1]), int(w[2]), int(id),
                            lk ? "private" : "wood   ", sr, sg, sb, worstCh,
                            worstCh > 24 ? "  <== WRONG" : "           ",
                            double(L.roughness),
                            double(L.specular), double(L.translucency),
                            int(palette.isFoliage(id)), int(palette.isBlossom(id)));
            }
        }
    }
    // The entries this just minted are not on the GPU yet: init() uploaded
    // the table before this was called, because the world has to exist
    // before anything can be held in front of it.
    uploadMaterials();

    // -- AND THESE IDS MUST MEAN THE SAME THING IN EVERY PLACE ----------
    //
    // The kit is the one thing that travels: you carry it through [O] into
    // a level that has a palette table of its own, so every entry a held
    // model wears has to be reserved out of that table's allocator or the
    // axe in your hand comes out wearing a wall. Recorded here, where the
    // ids are in hand, rather than inferred later from the models --
    // World::buildLevelPalette only has to read the mask.
    // ...AND HeldItem::prewarmColors WRITES IT TOO, through noteHeldMtl,
    // because THAT is what runs before the arcade mints. This loop is
    // still right and still needed -- a model loaded outside the prewarm
    // list lands here and nowhere else -- but it is no longer the only
    // writer, and it is no longer the FIRST one.
    for (int e = 1; e <= 255; ++e)
        if (used[size_t(e)] && idOfEntry[size_t(e)] != mat::AIR)
            heldMtl_[size_t(idOfEntry[size_t(e)])] = 1;

    const VoxMesh mesh = meshAsset(a, idOfEntry, 1.0f);
    if (mesh.triCount() == 0) {
        std::fprintf(stderr, "v2: held item %s meshed to nothing -- skipped\n", path.c_str());
        return -1;
    }

    HeldModel hm;
    hm.priv = std::move(priv);
    hm.tri = pool_.upload(ctx_, mesh.tri);
    hm.blas = buildBlas(mesh);
    if (!hm.blas.valid()) return -1;
    hm.sx = a.sx;
    hm.sy = a.sy;
    hm.sz = a.sz;
    held_.push_back(std::move(hm));
    // How many triangle-pool units this model owns, so replaceHeldVox can
    // give them back. Kept beside held_ rather than in HeldModel because
    // every other reader of that struct wants only the three fields it
    // already has.
    heldTris_.push_back(mesh.tri.size());
    heldGen_.push_back(0);
    heldVolKeep(int(held_.size()) - 1, a);   // (see gHeldVolReg)

    if (sx) *sx = a.sx;
    if (sy) *sy = a.sy;
    if (sz) *sz = a.sz;
    std::printf("v2: held item %s  %dx%dx%d, %zu tris, %d materials\n", path.c_str(), a.sx,
                a.sy, a.sz, mesh.triCount(), minted);
    std::fflush(stdout);
    // The slot has to exist in the structure from the next rebuild on --
    // see setHeldInstance for why it is present even while nothing is held.
    // Rebuilt on the FIRST model only: the slot is one instance whatever is
    // in it, so a second tool changes nothing about the structure's shape.
    if (held_.size() == 1) rebuildTlas();
    return int(held_.size()) - 1;
}

bool World::replaceHeldVox(int index, const VoxModel &mo, const std::string &what, int *sx, int *sy,
                        int *sz) {
    // BOTH lists, though they are pushed together and cannot differ: the
    // one that is indexed without being checked is the one that reads off
    // the end the day somebody adds a second way to make a held model.
    if (index < 0 || index >= int(held_.size()) || index >= int(heldTris_.size()) ||
        index >= int(heldGen_.size()))
        return false;
    VoxAsset a = toWorldWhole(mo);
    if (a.sx <= 0) return false;

    std::vector<uint8_t> idOfEntry(256, mat::AIR);
    std::vector<bool> used(256, false);
    for (uint8_t v : a.a) used[v] = true;
    const int before = palette.minted();
    // -------------------------------------------------------------------
    // `exact=true`, AND IT IS THE WHOLE OF THIS FUNCTION'S CORRECTNESS.
    //
    // THE BOW LOST VOXELS THE FIRST TIME ITS ARROW WAS NUDGED (user
    // 2026-09-14, "the bow is broken, missing voxels"), and this line was
    // it. addHeldVox asks for every held colour with exact=true; an exact
    // request is keyed `kExactKeyBit | rgb` and a quantised one by the
    // colour over kQuantStep, and **those are two different key spaces on
    // purpose** -- see the note over forModelColor, where the separation is
    // what stops an exact request landing in a rough colour's bucket.
    //
    // So asking here WITHOUT exact did not find the entries the load had
    // minted. It missed all twelve and minted eleven of them a SECOND time
    // in the rough space. Measured on the real file, from an empty table:
    //
    //     bow loads          38 -> 50 entries   (12 distinct colours)
    //     one arrow nudge    50 -> 61 entries   (+11, the same colours)
    //     a second nudge     61 -> 61           (the rough keys cache)
    //
    // A plain start already leaves the table at 254 of 255, so those eleven
    // do not fit: forModelColor returns mat::AIR, meshAsset builds no face
    // for those voxels, and the bow comes back with holes in it -- once,
    // permanently, on the first nudge. The colours that DID resolve came
    // back quantised, which is separately the exact thing the note in
    // addHeldVox spends eighty lines making sure never happens to a model
    // held in front of the eye.
    //
    // The comment below was always right about what SHOULD happen. It is
    // true now.
    // -------------------------------------------------------------------
    bool entryRefused[256] = {};
    for (int e = 1; e <= 255; ++e)
        if (used[size_t(e)])
            idOfEntry[size_t(e)] = palette.forModelColor(mo.pal[size_t(e) - 1], /*conifer=*/false, /*exact=*/true, 0,
                                                         false, &entryRefused[size_t(e)]);
    // -- A COLOUR THE FULL WOOD REFUSED GOES IN THIS MODEL'S OWN TABLE --
    //
    // (user 2026-12-03: "the sticks color pallete is off" -- stick_1.vox
    //  re-painted while the game ran.) The palette is full by the load, so
    // a NEW colour arriving here was snapped to the nearest shade the wood
    // owns. addHeldVox has always caught those in a private entry; this
    // path never did. Same second pass, same reason it is second.
    bool privChanged = false;
    if (held_[size_t(index)].matBase != 0u) {
        std::vector<std::pair<uint8_t, MaterialLook>> priv;
        std::vector<uint8_t> mine(256, 0);
        for (int e = 1; e <= 255; ++e)
            if (used[size_t(e)]) mine[size_t(idOfEntry[size_t(e)])] = 1;
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)] || !entryRefused[size_t(e)]) continue;
            const uint8_t pid = privateModelEntry(mo.pal[size_t(e) - 1], /*conifer=*/false,
                                                  /*exact=*/true, mine, &priv);
            if (pid == mat::AIR) continue;
            idOfEntry[size_t(e)] = pid;
            mine[size_t(pid)] = 1;
        }
        const auto &was = held_[size_t(index)].priv;
        privChanged = priv.size() != was.size();
        for (size_t i = 0; !privChanged && i < priv.size(); ++i)
            privChanged = priv[i].first != was[i].first ||
                          !(priv[i].second.albedo.x == was[i].second.albedo.x &&
                            priv[i].second.albedo.y == was[i].second.albedo.y &&
                            priv[i].second.albedo.z == was[i].second.albedo.z);
        if (privChanged) held_[size_t(index)].priv = std::move(priv);
    }
    // ONLY IF THE MODEL ACTUALLY BROUGHT A COLOUR. A rebuild is the same
    // file it was first read from, so every entry is already in the table
    // and forModelColor hands back the id it minted at load. Re-uploading
    // anyway would create a fresh materials buffer for every frame of the
    // strip, on every nudge, to say what the table already said.
    if (palette.minted() != before || privChanged) uploadMaterials();
    // AND IF ANYTHING STILL CAME BACK AIR, SAY SO. Silence is how this bug
    // shipped: a held colour served AIR is skipped by the shift report in
    // addHeldVox, so the start-up line read "worst colour shift 0/255"
    // while voxels were going missing. A model that cannot have its colours
    // is a model with holes in it, and that is worth a line.
    {
        int lost = 0;
        for (int e = 1; e <= 255; ++e)
            if (used[size_t(e)] && idOfEntry[size_t(e)] == mat::AIR) ++lost;
        if (lost)
            std::fprintf(stderr,
                         "v2: %s -- PALETTE FULL, %d of its colours came back AIR; "
                         "those voxels will not be drawn\n",
                         what.c_str(), lost);
    }

    const VoxMesh mesh = meshAsset(a, idOfEntry, 1.0f);
    if (mesh.triCount() == 0) {
        std::fprintf(stderr, "v2: %s meshed to nothing -- kept the old one\n", what.c_str());
        return false;
    }
    const uint32_t tri = pool_.upload(ctx_, mesh.tri);
    if (tri == TriPool::kInvalid) return false;
    // A NEW GENERATION FIRST, then the build that belongs to it: any
    // compaction still in flight for this slot is now stale and will be
    // dropped when it lands. See PendingCompact::heldGen.
    ++heldGen_[size_t(index)];
    Blas blas = recordHeldBuild(mesh, index);
    if (!blas.valid()) return false;

    HeldModel &hm = held_[size_t(index)];
    const uint32_t oldTri = hm.tri;
    hm.tri = tri;
    hm.blas = std::move(blas);
    hm.sx = a.sx;
    hm.sy = a.sy;
    hm.sz = a.sz;
    if (oldTri != TriPool::kInvalid) pool_.release(oldTri, heldTris_[size_t(index)]);
    heldTris_[size_t(index)] = mesh.tri.size();
    heldVolKeep(index, a);   // (see gHeldVolReg)

    // THE SLOT IS CACHING THE OLD OFFSET. setHeldInstance only re-uploads
    // an instance's record when the MODEL INDEX changes, which it has not
    // -- so without this the structure would go on pointing the bow at the
    // slice that has just been freed. Forgetting which model is in the slot
    // makes the next write re-state it.
    heldModel_ = -1;
    if (sx) *sx = a.sx;
    if (sy) *sy = a.sy;
    if (sz) *sz = a.sz;
    return true;
}

// A FLYER MODEL'S COLOURS, CLAIMED NOW -- its mesh and structure later (the boot's 3D finish, 2026-10-14): exactly
// addFlyerModel's first pass (the forced colours, then palette.forModelColor per used entry, in entry order) and
// nothing else. The palette caches each question, so the addFlyerModel that comes for the model later is handed the
// same ids -- and every model minted in between sees the table it always did (the trees going in after the life and
// the held kit took the shared greens away from the fruit: "PALETTE FULL ... came back AIR").
void World::premintFlyerColours(const VoxModel &mo, int matchTol, bool avoidFoliage) {
    bool used[256] = {};
    bool any = false;
    for (uint8_t v : mo.m)
        if (v) used[v] = true, any = true;
    if (!any) return;   // (addFlyerModel skips an empty model before its palette)
    for (int e = 1; e <= 255; ++e) {
        if (!used[e] || size_t(e) > mo.pal.size()) continue;
        const auto &pc = mo.pal[size_t(e) - 1];
        const uint32_t key = uint32_t(pc[0]) << 16 | uint32_t(pc[1]) << 8 | uint32_t(pc[2]);
        bool forced = false;
        for (const auto &fc : forcedColour_)
            if (fc.first == key && fc.second != mat::AIR) forced = true;
        if (forced) continue;
        const int tol = World::exactModels() ? 0 : matchTol;
        bool refused = false;
        (void)palette.forModelColor(pc, false, /*exact=*/tol == 0, tol, avoidFoliage, &refused);
    }
}

int World::addFlyerModel(const VoxModel &mo, const std::string &what, int *sx, int *sy, int *sz,
                      bool keepVoxels, int matchTol,
                      bool avoidFoliage) {
    using FClock = std::chrono::steady_clock;
    const auto fLap = [](FClock::time_point &t) {
        const auto n = FClock::now();
        const double ms = std::chrono::duration<double, std::milli>(n - t).count();
        t = n;
        return ms;
    };
    auto fT = FClock::now();
    ++flyerLoadN_;
    const int mintedBefore = palette.minted();   // (the table goes up again only if this model minted a colour -- below)
    VoxAsset a;
    std::vector<uint32_t> count;   // each palette entry's voxels (below) -- counted up front too, when it was made there
    {   // made up front on every core? (beginFlyerDefer)
        const auto pit = flyerPre_.find(&mo);
        if (pit != flyerPre_.end()) {
            a = std::move(pit->second);
            flyerPre_.erase(pit);
            const auto cit = flyerPreCount_.find(&mo);
            if (cit != flyerPreCount_.end()) {
                count = std::move(cit->second);
                flyerPreCount_.erase(cit);
            }
        } else {
            a = toWorldWhole(mo);
        }
    }
    flyerToWorldMs_ += fLap(fT);
    if (a.sx <= 0) {
        std::fprintf(stderr, "v2: flyer %s is empty -- skipped\n", what.c_str());
        return -1;
    }
    std::vector<uint8_t> idOfEntry(256, mat::AIR);
    // Which authored entries the shared table had no room for, and this
    // animal's own replacements for them. See World::privateModelEntry.
    bool entryRefused[256] = {};
    std::vector<std::pair<uint8_t, MaterialLook>> priv;
    // each entry's voxel count in ONE pass (2026-10-11, the boot pass): the private-colour report
    // below used to walk every voxel of the model again for each refused entry -- a dense pine
    // grid, millions of reads a colour -- to count the same thing
    // ...ON EVERY CORE when the model came through beginFlyerDefer (the boot pass, 2026-10-14: this walk over a
    // dense 60 m pine's whole grid, one model after another on the load thread, was most of the "palette" second)
    if (count.size() != 256) {
        count.assign(256, 0u);
        for (uint8_t v : a.a) ++count[v];
    }
    std::vector<bool> used(256, false);
    for (int e = 0; e < 256; ++e) used[size_t(e)] = count[size_t(e)] != 0u;
    for (int e = 1; e <= 255; ++e)
        if (used[size_t(e)]) {
            // NOT A CONIFER: see the note over forModelColor for what the
            // green rule does to a lime butterfly's wing.
            //
            // ...AND IT MAY SHARE. Every model in this band is an animal a
            // few voxels across; between them they wanted 158 of the ~194
            // entries this palette has to give, which is what put it at 255
            // of 255 and started handing AIR to whatever loaded last -- "the
            // newly imported life is missing voxels". A band colour within
            // kModelMatch of one the table already holds takes that entry;
            // anything else is minted exactly as authored, which is what
            // keeps a black animal black.
            // -- EXACT PER MODEL, WHICH IS WHAT A PRIVATE TABLE IS FOR --
            //
            // (user 2026-09-20: "widen the policy from 'only refused
            //  colours' to exact-per-model".)
            //
            // The tolerance above is v1's palShare and it exists for one
            // reason: ONE table of 255 for the whole world, and a band that
            // wants 158 entries on its own. A colour within kLifeMatch of
            // something already in the table took that entry -- a tan onto
            // an olive, a rust onto a crimson -- because the alternative
            // was running out.
            //
            // THAT ALTERNATIVE IS GONE. Every model has 255 slots of its
            // own and spends fewer than forty, so approximating is now
            // paying a real cost for no reason.
            //
            // STILL THE WOOD FIRST, AT TOLERANCE 0. An exact match reuses
            // the wood's id, which is not an optimisation -- it is what
            // keeps every id that carries BEHAVIOUR working. The firefly's
            // glow, the emitters, the fly's wing alpha and the smoke's ior
            // are all properties of a shared id that `h.mtl` is tested
            // against, and a model that took a private id for the same
            // colour would silently stop glowing, stop being see-through,
            // stop being smoke. Matching at 0 rather than 16 keeps them and
            // drops only the approximation.
            //
            // V2_SNAP_MODELS restores the old tolerance for an A/B off one
            // build -- the step-3 lesson is that a frame proves nothing
            // unless you can produce the other one.
            // -- OPT-IN, AND THAT IS A RETREAT FROM THE DEFAULT ---------
            //
            // Exact minting WORKS -- 3112 colours into 270 models' own
            // tables, 8885 voxels, against 54 and 182 under the tolerance.
            // It also BREAKS the five materials that are looked up by
            // COLOUR rather than by id: measured `sparks materials 0/0/0`,
            // `tears ... material 0`, `firefly material 0`, all mat::AIR,
            // so nothing sparks, smokes or glows.
            //
            // Registering those four colours before the band (see the
            // prewarm in app_load.inl) did NOT fix it -- they mint, "4 of
            // 4" confirms it, and Particles::one still reports 0 within
            // tolerance. So there is a second mechanism in
            // nearestModelColor / Particles::one that has not been
            // understood yet, and until it is, this may not be the default.
            //
            // V2_SNAP_MODELS restores it for an A/B off one build.
            // A FORCED COLOUR (forceModelColour) takes its material and nothing else
            {
                const auto &pc = mo.pal[size_t(e) - 1];
                const uint32_t key = uint32_t(pc[0]) << 16 | uint32_t(pc[1]) << 8 | uint32_t(pc[2]);
                bool forced = false;
                for (const auto &fc : forcedColour_)
                    if (fc.first == key && fc.second != mat::AIR) idOfEntry[size_t(e)] = fc.second, forced = true;
                if (forced) continue;
            }
            const int tol = World::exactModels() ? 0 : matchTol;
            idOfEntry[size_t(e)] = palette.forModelColor(mo.pal[size_t(e) - 1], false,
                                                         /*exact=*/tol == 0, tol,
                                                         avoidFoliage,
                                                         &entryRefused[size_t(e)]);
        }
    flyerPal1Ms_ += std::chrono::duration<double, std::milli>(FClock::now() - fT).count();   // (--load-trace: pass 1)
    // -- ...AND WHAT THE WOOD HAD NO ROOM FOR GOES IN THIS ANIMAL'S OWN --
    //
    // A SECOND PASS, because a private slot may not collide with an id this
    // model already wears and the first pass is what decides those. The
    // refused entry does hold a snapped id at this point -- forModelColor
    // never hands back nothing -- and that id stays in `mine` where it is
    // harmless: it only makes the search skip one more slot.
    {
        std::vector<uint8_t> mine(256, 0);
        for (int e = 1; e <= 255; ++e)
            if (used[size_t(e)]) mine[size_t(idOfEntry[size_t(e)])] = 1;
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)] || !entryRefused[size_t(e)]) continue;
            // `exact` MUST AGREE WITH THE FIRST PASS. It is the cache key
            // space in overflowPal_, not a rounding option -- see the note
            // over Palette::forModelColor's `key`.
            const uint8_t pid = privateModelEntry(mo.pal[size_t(e) - 1], /*conifer=*/false,
                                                  /*exact=*/World::exactModels(),
                                                  mine, &priv);
            if (pid == mat::AIR) continue;      // no room even here: keep the snap
            idOfEntry[size_t(e)] = pid;
            mine[size_t(pid)] = 1;
            // WHICH ANIMAL, not just how many. "4 colours rescued" says
            // nothing about whether you will ever see them -- half this
            // band is desert and blossom species that a pine world never
            // places.
            static const bool kReport = std::getenv("V2_PRIVATE_REPORT") != nullptr;   // read once
            if (kReport)
                std::printf("  private  %-28s authored (%3u,%3u,%3u) -> local id %3u\n",
                            what.c_str(), unsigned(mo.pal[size_t(e) - 1][0]),
                            unsigned(mo.pal[size_t(e) - 1][1]),
                            unsigned(mo.pal[size_t(e) - 1][2]), unsigned(pid));
            // HOW MANY VOXELS THIS ACTUALLY REPAINTS. The last link in the
            // chain: an entry can be minted, uploaded and still unused if
            // no voxel carries the id. Counted off the asset, which is
            // what meshAsset is about to read.
            privateVoxels_ += count[size_t(e)];
        }
    }
    // -- WHAT EACH AUTHORED COLOUR BECAME -----------------------------
    //
    // `--pal-probe <substring>` prints the mapping for every model whose
    // name contains it. A wrong palette is otherwise only visible by
    // walking up to the animal, and "it looks off" cannot be acted on --
    // this is what turned "the cobra's palette is wrong" into a tan
    // landing on an olive, twice, with the numbers to prove it.
    if (!palProbe.empty() && what.find(palProbe) != std::string::npos) {
        const auto s8 = [](float v) {
            return int(std::lround(std::pow(maxf(v, 0.0f), 1.0f / 2.2f) * 255.0f));
        };
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)]) continue;
            const auto &c = mo.pal[size_t(e) - 1];
            const uint8_t id = idOfEntry[size_t(e)];
            const Vec3 ca = palette[id].albedo;
            const int dr = s8(ca.x) - int(c[0]), dg = s8(ca.y) - int(c[1]),
                      db = s8(ca.z) - int(c[2]);
            std::printf("  PAL %-10s e %3d (%3u,%3u,%3u) -> id %3u (%3d,%3d,%3d)  d %d\n",
                        what.c_str(), e, unsigned(c[0]), unsigned(c[1]), unsigned(c[2]),
                        unsigned(id), s8(ca.x), s8(ca.y), s8(ca.z),
                        int(std::lround(std::sqrt(double(dr * dr + dg * dg + db * db)))));
        }
        std::fflush(stdout);
    }
    // ONLY IF THE MODEL BROUGHT A COLOUR (the streaming core, 2026-11-15 -- addHeldVox's rule, above): the table is
    // rebuilt and sent WHOLE -- a copy of the wood's for every model with a table, ~13,500 of them, ~110 MB -- and a model
    // made in play (a bridge's tile, a cave's, a regrown mushroom) nearly always wears colours the palette already has:
    // nothing in the table moved, and it was 45 ms of the frame anyway. A new model has no table of its own yet
    // (matBase 0: its private colours are laid when assignModelTables gives it one, which sends them itself), so the
    // palette's minted count is the whole of what can have changed here. V2_CORE_OLD=1: every time, as before
    // ...AND ONLY WHERE THE CALLER SAYS SO (matLazy_ -- the bridges' tiles, tickBridges): everywhere else this upload is
    // also what carries a material's CHANGED LOOK to the device -- the load sets an entry's alpha, its glow, its polish
    // and then adds the models that wear it -- and skipping it there left the device's table behind the host's
    static const bool kMatAlways = std::getenv("V2_CORE_OLD") != nullptr;
    if (kMatAlways || !matLazy_ || !materials_ || palette.minted() != mintedBefore) uploadMaterials();

    // -- A LIFE MODEL THAT LOST COLOURS IS A LIFE MODEL THAT LOST VOXELS -
    //
    // (user 2026-09-20: "a scorpion just shrunk and disappeared? can you
    //  fix that. make sure no life does that".)
    //
    // addHeldVox has reported this since the bow went missing; THIS PATH
    // NEVER HAS, and it is the path every animal in the game takes. A
    // colour that resolves to mat::AIR is not drawn at all, so the model
    // comes out with holes in it or -- if enough of it goes -- as nothing.
    // Silently. That is the whole failure mode described in
    // [[v2-palette-is-full]] and the band had no line for it.
    {
        int airLost = 0;
        for (int e = 1; e <= 255; ++e)
            if (used[size_t(e)] && idOfEntry[size_t(e)] == mat::AIR) ++airLost;
        if (airLost)
            std::fprintf(stderr,
                         "v2: %s -- %d of its colours resolved to AIR; those voxels are "
                         "NOT DRAWN, so this model renders smaller than it is.\n",
                         what.c_str(), airLost);
    }
    flyerPalMs_ += fLap(fT);
    if (sx) *sx = a.sx;
    if (sy) *sy = a.sy;
    if (sz) *sz = a.sz;
    if (flyerDefer_) {   // meshed and built at endFlyerDefer, in this order -- so this index
        PendingFlyer pf;
        pf.ids = idOfEntry;
        pf.priv = std::move(priv);
        pf.keepVoxels = keepVoxels;
        pf.what = what;
        pf.a = std::move(a);
        flyerPending_.push_back(std::move(pf));
        return int(flyers_.size() + flyerPending_.size()) - 1;
    }
    const VoxMesh mesh = meshAsset(a, idOfEntry, VOXEL_M);
    flyerMeshMs_ += fLap(fT);
    return finishFlyer(a, mesh, std::move(priv), keepVoxels, what, idOfEntry);
}

void World::beginFlyerDefer(const std::vector<const VoxModel *> &models) {
    const auto t0 = std::chrono::steady_clock::now();
    flyerDefer_ = true;
    std::vector<VoxAsset> out(models.size());
    std::vector<std::vector<uint32_t>> cnt(models.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> ts;
    const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
    for (unsigned t = 0; t < nt; ++t)
        ts.emplace_back([&] {
            for (size_t i; (i = next.fetch_add(1)) < models.size();)
                if (models[i]) {
                    out[i] = toWorldWhole(*models[i]);
                    cnt[i].assign(256, 0u);   // (addFlyerModel's colour count, here on every core)
                    for (uint8_t v : out[i].a) ++cnt[i][v];
                }
        });
    for (auto &t : ts) t.join();
    for (size_t i = 0; i < models.size(); ++i)
        if (models[i]) flyerPre_[models[i]] = std::move(out[i]), flyerPreCount_[models[i]] = std::move(cnt[i]);
    flyerToWorldMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

int World::endFlyerDefer() {
    flyerDefer_ = false;
    flyerPre_.clear();
    flyerPreCount_.clear();
    const size_t n = flyerPending_.size();
    std::vector<VoxMesh> meshes(n);
    {
        const auto t0 = std::chrono::steady_clock::now();
        std::atomic<size_t> next{0};
        std::vector<std::thread> ts;
        const unsigned nt = std::max(1u, std::thread::hardware_concurrency());
        for (unsigned t = 0; t < nt; ++t)
            ts.emplace_back([&] {
                for (size_t i; (i = next.fetch_add(1)) < n;)
                    meshes[i] = meshAsset(flyerPending_[i].a, flyerPending_[i].ids, VOXEL_M);
            });
        for (auto &t : ts) t.join();
        flyerMeshMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    int done = 0;
    for (size_t i = 0; i < n; ++i) {
        PendingFlyer &pf = flyerPending_[i];
        if (finishFlyer(pf.a, meshes[i], std::move(pf.priv), pf.keepVoxels, pf.what, pf.ids) >= 0) ++done;
        else std::fprintf(stderr, "v2: deferred flyer %s did not build -- every index after it is off by one\n", pf.what.c_str());
    }
    flyerPending_.clear();
    return done;
}

int World::finishFlyer(VoxAsset &a, const VoxMesh &mesh, std::vector<std::pair<uint8_t, MaterialLook>> &&priv,
                       bool keepVoxels, const std::string &what, const std::vector<uint8_t> &ids) {
    auto fT = std::chrono::steady_clock::now();
    const auto fLap = [](std::chrono::steady_clock::time_point &t) {
        const auto n = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(n - t).count();
        t = n;
        return ms;
    };
    if (mesh.triCount() == 0) {
        std::fprintf(stderr, "v2: flyer %s meshed to nothing -- skipped\n", what.c_str());
        return -1;
    }
    {   // V2_MODEL_SIZES=1: every model's triangles, by name (2026-11-14: the Smokies 50 km's 6.3 GB of model structures --
        // 613 tree models, Diablo's 559 at 1.4 GB -- which ones are the heavy ones)
        static const bool sizes = [] { const char *e = std::getenv("V2_MODEL_SIZES"); return e && *e == '1'; }();
        if (sizes) std::printf("  msize    %8zu tris  %4dx%4dx%4d  %s\n", mesh.triCount(), a.sx, a.sy, a.sz, what.c_str());
    }
    HeldModel fm;
    fm.priv = std::move(priv);
    fm.tri = pool_.upload(ctx_, mesh.tri);
    fm.triCount = mesh.tri.size();
    flyerUploadMs_ += fLap(fT);
    // Inside a batch the structure is recorded and drawn uncompacted until
    // endFlyerBatch; outside one it is built and compacted right here.
    fm.blas = flyerBatch_ ? recordFlyerBuild(mesh, int(flyers_.size())) : buildBlas(mesh);
    flyerBlasMs_ += fLap(fT);
    if (!fm.blas.valid()) return -1;
    fm.sx = a.sx;
    fm.sy = a.sy;
    fm.sz = a.sz;
    if (keepVoxels) fm.vol = a.a;   // see HeldModel::vol
    fm.ids = ids;                   // see HeldModel::ids
    flyers_.push_back(std::move(fm));
    // -- ...AND A BATCH HANDS ITS BUFFERS BACK AS IT GOES (the boot-time
    //    pass, 2026-09-29) --------------------------------------------
    // Nothing a batch records is given back until something drains, so
    // all ~1,200 frames' vertex, index, scratch and result buffers were
    // fresh device allocations: 1.4 s of pool misses in the record, for
    // structures a few KB each. A drain every kFlyerDrainEvery lets the
    // pools recycle them. AFTER the push_back: the drain hands each
    // compacted structure to flyers_[index], which has to exist.
    // V2_FLYER_DRAIN=<n>: a MEASURING override of kFlyerDrainEvery (the boot pass, 2026-10-14)
    static const int kDrainEvery = [] { const char *e = std::getenv("V2_FLYER_DRAIN"); return e && std::atoi(e) > 0 ? std::atoi(e) : kFlyerDrainEvery; }();
    if (flyerBatch_ && ++flyerSinceDrain_ >= kDrainEvery) {
        flyerSinceDrain_ = 0;
        drainCompactions(true);
        syncPoint();
        // ...AND ON A SMALL CARD, EACH BATCH'S BUFFERS HANDED BACK AS IT GOES (user 2026-11-02, the friend's RTX 4050
        // laptop, 6 GB: "DEVICE REMOVED 0x887A0007 RESET" while loading, just after "triangle pool grown to 200 MB"):
        // the build pools and the emptied structure slabs were kept for reuse and handed back only once the whole load
        // was done (reserveAsHeadroom -- 2.2 GB of build buffers and 3 GB of slabs measured on the 4070), so the load
        // stood GBs over a 6 GB card and the paging GPU work ran past Windows' 2 s reset. V2_LOW_VRAM=1 (4050.bat, or
        // set at load on a card with a small budget): trimmed after every batch -- a slower load, a lower peak
        static const bool kLowVram = [] { const char *e = std::getenv("V2_LOW_VRAM"); return e && std::atoi(e) != 0; }();
        if (kLowVram) {
            // THE SLABS' FREED RANGES COME BACK HERE, NOT AT A FRAME (V2_LOW_VRAM_LOG, the 4070: slabs 7.3 GB for
            // 2.3 GB live by 7,700 models). A range freed by the drain is stamped with this epoch and reclaim() takes
            // it only once the device is PAST it -- and reclaim runs in World::update, once a frame, and a load has no
            // frames: every uncompacted structure's range stayed taken until ~9,600 models, so no slab was ever whole
            // and releaseEmpty had nothing to give. A second line (the device past the drain's epoch), the reclaim,
            // then the empty slabs and idle pools back
            syncPoint();
            if (asHeap_) asHeap_->reclaim(deviceDone_);
            vertPool_.trimIdle(deviceDone_), idxPool_.trimIdle(deviceDone_), scratchPool_.trimIdle(deviceDone_),
                rawPool_.trimIdle(deviceDone_);
            if (asHeap_) asHeap_->releaseEmpty(128ull << 20);
            // (V2_LOW_VRAM_LOG=1: what the load holds after each batch -- memReport's numbers)
            static const bool kLog = std::getenv("V2_LOW_VRAM_LOG") != nullptr;
            if (kLog) std::printf("lowvram: %zu models | %s\n", flyers_.size(), memReport().c_str());
        }
    }

    // The band has to exist in the structure from the next rebuild on --
    // see the note over kFlyerInstances. On the FIRST model only: the band
    // is the same size whatever is loaded into it.
    if (flyers_.size() == 1) rebuildTlas();
    return int(flyers_.size()) - 1;
}

int World::cloneFlyerMesh(int base, const VoxMesh &mesh, int sx, int sy, int sz) {
    if (base < 0 || base >= int(flyers_.size()) || mesh.triCount() == 0) return -1;
    HeldModel fm;
    fm.matBase = flyers_[size_t(base)].matBase;   // the base's table -- it lays the private entries
    fm.tableBorrowed = true;
    fm.ids = flyers_[size_t(base)].ids;
    // (V2_CLONE_PROF=1: the clone's two halves timed -- the snow's first-fall hitch, 2026-11-22)
    static const bool prof = std::getenv("V2_CLONE_PROF") != nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    fm.tri = pool_.upload(ctx_, mesh.tri);
    fm.triCount = mesh.tri.size();
    const auto t1 = std::chrono::steady_clock::now();
    // RECORDED, NOT BUILT: buildBlas is the load path (a forced drain and two blocking submits -- from a
    // running frame that has taken the device out) and cost ~15 ms a blow; this is the chips' build, its
    // compaction dropped so no late copy can land over a newer blow's mesh
    fm.blas = recordLooseBuild(mesh);
    if (prof) {
        const auto t2 = std::chrono::steady_clock::now();
        const double up = std::chrono::duration<double, std::milli>(t1 - t0).count();
        const double bl = std::chrono::duration<double, std::milli>(t2 - t1).count();
        if (up + bl > 1.0)
            std::printf("  clone    %zu tris: upload %.1f ms, blas record %.1f ms%c", mesh.tri.size(), up, bl, 10);
    }
    if (!fm.blas.valid()) {
        if (fm.tri != TriPool::kInvalid) pool_.release(fm.tri, fm.triCount);
        return -1;
    }
    fm.sx = sx, fm.sy = sy, fm.sz = sz;
    flyers_.push_back(std::move(fm));
    return int(flyers_.size()) - 1;
}

int World::addFlyerMesh(int base, const VoxMesh &mesh, int sx, int sy, int sz) {
    if (base < 0 || base >= int(flyers_.size()) || mesh.triCount() == 0) return -1;
    HeldModel fm;
    fm.matBase = flyers_[size_t(base)].matBase;   // the base's table -- it lays the private entries
    fm.tableBorrowed = true;
    fm.ids = flyers_[size_t(base)].ids;
    fm.tri = pool_.upload(ctx_, mesh.tri);
    fm.triCount = mesh.tri.size();
    fm.blas = flyerBatch_ ? recordFlyerBuild(mesh, int(flyers_.size())) : buildBlas(mesh);   // (addFlyerModel's: compacted)
    if (!fm.blas.valid()) {
        if (fm.tri != TriPool::kInvalid) pool_.release(fm.tri, fm.triCount);
        return -1;
    }
    fm.sx = sx, fm.sy = sy, fm.sz = sz;
    flyers_.push_back(std::move(fm));
    return int(flyers_.size()) - 1;
}

void World::replaceFlyerMesh(int model, const VoxMesh &mesh) {
    if (model < 0 || model >= int(flyers_.size()) || mesh.triCount() == 0) return;
    HeldModel &fm = flyers_[size_t(model)];
    RetiredMesh r;
    r.frame = frameNo_ + kFlyerReleaseFrames;   // every instance re-reads its model by then
    r.tri = fm.tri, r.triCount = fm.triCount;
    r.blas = std::move(fm.blas);
    flyerMeshRetire_.push_back(std::move(r));
    fm.tri = pool_.upload(ctx_, mesh.tri);
    fm.triCount = mesh.tri.size();
    fm.blas = recordLooseBuild(mesh);   // see cloneFlyerMesh
}

void World::reserveAsHeadroom(uint64_t bytes) {
    if (!asHeap_) {
        asHeap_ = std::make_shared<AsSlabHeap>();
        asHeap_->device = device_;
        asHeap_->epoch = &epoch_;
    }
    // ...AND WHAT THE PRIME BORROWED. It builds 48 at a time and hands the
    // buffers back on frame 0, which trim() never reclaims -- measured
    // 1.9 GB of idle build pools still held after a minute's walk, the
    // difference between 9 GB and 10.8 GB against a 9.7 GB budget.
    drainCompactions(true);
    const size_t freed = vertPool_.trimIdle(deviceDone_) + idxPool_.trimIdle(deviceDone_) +
                         scratchPool_.trimIdle(deviceDone_) + rawPool_.trimIdle(deviceDone_);
    std::printf("  blas     %.0f MB of the prime's build buffers handed back\n", double(freed) / (1024.0 * 1024.0));
    {
        size_t ph = 0, pm = 0;
        double pms = 0.0, pmb = 0.0;
        poolMisses(&ph, &pm, &pms, &pmb);
        std::printf("  bpools   at the prime's end: %zu hits, %zu misses (%.1f ms creating buffers), %.0f MB held\n",
                    ph, pm, pms, pmb);
    }
    const int n = asHeap_->reserveFree(bytes);
    if (n) std::printf("  blas     %d slab(s) of headroom for the ring\n", n);
    // ...AND THE PRIME'S EMPTY SLABS OVER THAT GO BACK -- see releaseEmpty
    const uint64_t back = asHeap_->releaseEmpty(bytes);
    if (back) std::printf("  blas     %.0f MB of empty structure slabs handed back\n", double(back) / (1024.0 * 1024.0));
}

}  // namespace v2
