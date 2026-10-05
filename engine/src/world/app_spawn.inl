// app_spawn.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: choosing a spawn and nudging out of solids
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // HOW MUCH OF A WOOD THE LISTENER IS STANDING IN.  0 in the open, 1 under
    // a closed canopy, and it drives nothing but the ambience volume.
    //
    // IT IS THE PLANTING RULE, NOT A SECOND OPINION.  scene/chunks.h decides
    // whether a cell grows a tree with
    //
    //     saturate((dens - 0.30) / 0.32) * 0.92 + 0.05
    //
    // and the canopy-closure ramp inside it is reused here verbatim. A
    // separate "am I in a forest" field would be a second definition of the
    // wood, and two definitions drift apart the first time either is tuned --
    // the audible symptom being birds in a clearing.
    //
    // The 0.05 floor is deliberately NOT carried over. That floor is the
    // handful of stragglers a real clearing still has standing in it, and a
    // clearing you can still hear the wood from is not a clearing.
    //
    // BOTH BANDS COUNT: pine and birch are both woods, so birchMix does not
    // appear here at all.
    //
    // AND THERE IS NO SLOPE TEST, though the planter has one. kTreeSlope stops
    // a tree standing on scree; it does not stop scree being in the middle of
    // a forest, and cutting the birds because you stepped onto a boulder field
    // would put a hard edge in a signal that is otherwise smooth everywhere.
    //
    // THE WATER FADE IS KEPT, AND RAMPED. topMaterial paints sand up to 3.4 m
    // and the planter refuses that band outright -- a beach and a lake are the
    // one part of this world with no wood in them. Ramped over the four metres
    // above it rather than switched at it, which also lands the full level at
    // the same 7.6 m chooseSpawn calls "well clear of the shore". A step test
    // on the height field is exactly the pop the smoothing in
    // Ambience::update should not be asked to hide.
    // -----------------------------------------------------------------------
    float forestGain() const {
        const VoxelTerrain &t = world_.terrain;
        const float x = pos_.x, z = pos_.z;

        // The band's line. A dry band answers kNoWater, so `above` comes out
        // enormous and the gain saturates -- which is what "nowhere near water"
        // should mean here.
        const float above = t.heightM(x, z) - (t.waterAt(x, z) + 0.8f);
        if (!(above > 0.0f)) return 0.0f;
        const float wet = above < 4.0f ? above * 0.25f : 1.0f;

        const float closure = (t.standDensity(x, z) - 0.30f) / 0.32f;
        // THE STAND FIELD DOES NOT KNOW WHERE THE TREES STOP. It is noise over
        // the whole world, and the ice has none of the trunks it describes --
        // so on a glacier this would still be playing a wood full of birdsong.
        // Faded on the weight, so the chorus thins out across the seam.
        // ...AND NO SONGBIRDS IN THE DESERT (user 2026-09-28: "remove the bird
        // sounds out of the desert") -- the same fade across its edge.
        const float wood = (1.0f - t.arcticMix(x, z)) * (1.0f - clampf(t.desertMix(x, z), 0.0f, 1.0f));
        return wet * wood * (closure < 0.0f ? 0.0f : (closure > 1.0f ? 1.0f : closure));
    }

    // -----------------------------------------------------------------------
    // IS THERE WATER HERE, AND HOW FAR.
    //
    // ONE QUESTION, TWO WORLDS. On the measured ground the imagery knows where
    // the lakes are and `CoverField::waterDistance` rings out to find one; on
    // the invented landform there is no imagery at all and a lake is whatever
    // `lakeColumn` says it is. `usingCover()` is the only thing that tells
    // them apart, and a spawn picker that asked the cover alone would silently
    // accept anywhere at all on the `--no-dem` path -- every candidate would
    // come back "no water to fail on".
    //
    // RINGS OUTWARD AND STOPS AT THE FIRST HIT, which is waterDistance's own
    // shape: a shore costs a handful of lookups and open ground costs the
    // sweep. The step is coarse (8 m) because this is a gate, not a
    // measurement -- the exact distance only has to be good enough to rank.
    // -----------------------------------------------------------------------
    float waterWithin(float x, float z, float maxM) const {
        const VoxelTerrain &t = world_.terrain;
        if (t.usingCover()) return t.cover().waterDistance(x, z, maxM);
        TerrainMemo memo;
        auto wet = [&](float px, float pz) {
            const int vi = int(floorf(px / VOXEL_M)), vj = int(floorf(pz / VOXEL_M));
            int wy = 0;
            return t.lakeColumn(vi, vj, memo, &wy);
        };
        if (wet(x, z)) return 0.0f;
        for (float r = 8.0f; r <= maxM; r += 8.0f) {
            const int n = maxi(8, int(6.2831853f * r / 8.0f));
            for (int k = 0; k < n; ++k) {
                const float a = float(k) * (6.2831853f / float(n));
                if (wet(x + cosf(a) * r, z + sinf(a) * r)) return r;
            }
        }
        return maxM;
    }

    // -----------------------------------------------------------------------
    // STAGE ONE OF A SPAWN: A BIOME AT RANDOM, AND A SHORE INSIDE IT.
    //
    // (user 2026-09-19: "currently the player spawns in the same spot
    // everytime. instead have the player spawn at different locations that
    // have water. pick a biome at random.")
    //
    // WHY THERE ARE TWO STAGES AT ALL. The search below this was never random
    // in the way it looked: it drew 512 points from a 30..400 m ring around
    // opt_.camX/camZ and took the best, and 512 points in a 0.5 km2 disc is
    // dense enough that the best one is the SAME clearing whatever the seed.
    // Measured with tests/spawn_probe.cpp over twenty seeds: mean pairwise
    // distance 212 m, closest pair 1 m, and all twenty in the birch. That is
    // the report, exactly.
    //
    // FIRST HIT, NOT BEST. This stage samples the whole window and takes the
    // first point that qualifies. Taking the best instead would be a search
    // for one global optimum, and two seeds that both find it land in the same
    // clearing -- measured, that first cut put two of twenty launches one
    // metre apart. First-hit has no optimum to converge on: the same twenty
    // seeds came out with the closest pair 645 m away.
    //
    // WATER IS A GATE HERE, not the soft penalty it is in the scoring below.
    // That penalty only ever expressed a preference, so a seed whose disc held
    // no water still spawned -- "spawn near water" producing a spawn nowhere
    // near it is a bug this file already carries one note about.
    //
    // WHAT THE SECOND STAGE IS FOR is unchanged and is the reason this one
    // stops at "somewhere in the right wood, beside water": openness, sunlight
    // and not-on-scree are what make a spawn pleasant rather than merely
    // legal, and none of that was ever the problem.
    // -----------------------------------------------------------------------
    static constexpr float kSpawnWaterM = 60.0f;

    bool pickShoreAnchor(uint32_t seed, float *outX, float *outZ, uint8_t *outWood) const {
        const VoxelTerrain &t = world_.terrain;

        // -- WHICH WOOD ------------------------------------------------------
        // A pinned world has one and rolling over five would spend most of
        // its samples looking for bands that are not there.
        //
        // -- ALL FIVE, 2026-09-19. IT WAS THREE, AND TWO OF THEM COULD NOT BE
        //    SPAWNED IN AT ALL ------------------------------------------------
        //
        // This list was written when there were three bands and neither the
        // cherry nor the desert was added to it. Two separate faults came out
        // of the one omission, and the second is the loud one:
        //
        //   * an UNPINNED world could never roll you into the cherry or the
        //     sand -- three fifths of the map, silently unreachable at boot;
        //   * and a PINNED one was worse. The forced branch below falls
        //     through to kWoodPine for anything it does not name, so --cherry
        //     and --desert asked for a pine shore in a world where woodBit
        //     answers cherry (or desert) at every single column. Nothing ever
        //     matched, so the search ran its full budget, failed, and printed
        //
        //         spawn  no shore found in the rolled wood -- fell back to the
        //                window's own anchor
        //
        //     on EVERY launch. The anchor is a legal spot, so this looked like
        //     a world with a dull spawn rather than like a broken roll.
        //
        // Derived from the biome rather than listed twice: a sixth band adds
        // itself here, which is the whole of what went wrong the last two
        // times.
        // -- ...AND IT IS THE PINE UNLESS SOMETHING SAYS OTHERWISE --------
        //
        // (user 2026-09-19: "have the person spawn in the pine forest by
        //  default".)
        //
        // THE ROLL IS WHY THIS IS ONE LINE AND NOT A REWRITE. Rolling all five
        // was the fix for two bands being unreachable at boot, and the list
        // below is still what a pinned world narrows; what was wrong was the
        // DEFAULT -- two launches in five opened on sand or blossom, and one
        // of them is not a forest at all. A first minute in the pine is the
        // wood this engine is built around.
        //
        // The other four are still one keystroke away: [G] walks the cycle
        // (see respawnToNextBiome) and /locate <wood> goes straight there, so
        // nothing has become unreachable -- it has stopped being the OPENING.
        // -- THE ARCTIC IS FIRST NOW (user 2026-09-26: "the player
        //    automatically spawns in the arctic") ---------------------------
        //
        //    nW is 1, so the first entry is the whole roll. The pinned opening
        //    above is what an ordinary launch meets; this is every launch the
        //    opening stands aside for -- a --spawn seed, a --no-dem world --
        //    and the ask is about all of them.
        uint8_t woods[6] = {kWoodArctic, kWoodPine, kWoodBirch, kWoodOak, kWoodCherry, kWoodDesert};
        // -- ALL FIVE AGAIN (user 2026-09-20: "you seem to spawn the player in
        //    the same spots ... on the initial spawn its always the same spot
        //    in the pine forest") -------------------------------------------
        //
        // THIS REVERSES "have the person spawn in the pine forest by default"
        // (2026-09-19), and it is worth saying out loud rather than leaving to
        // be discovered: that request set nW to 1 and this sets it back to 5.
        //
        // THE POSITION WAS NEVER THE PROBLEM. Measured over five unseeded
        // launches with --spawn-pick: (-2327, 1580), (-1602, 3313),
        // (2219, 3759), (1956, 230), (-2018, 2733) -- kilometres apart every
        // time. What repeated was the WOOD, because nW was 1, and one wood
        // looks like one place however far you move inside it.
        // -- THE PINE, ALWAYS (user 2026-09-21: "always have the initial
        //    spawn start in the pine forest") --------------------------
        //
        //    THIS IS THE THIRD TIME THIS LINE HAS MOVED and the history is
        //    the useful part. 2026-09-19 set it to 1 for the same ask;
        //    2026-09-20 set it back to 5 because "on the initial spawn its
        //    always the same spot in the pine forest"; this sets it to 1
        //    again, now with the reason that complaint did not have.
        //
        //    THE POSITION STILL ROLLS, AND THAT WAS ALWAYS THE ANSWER TO IT.
        //    Measured over five unseeded launches with --spawn-pick at nW=1:
        //    (-2327, 1580), (-1602, 3313), (2219, 3759), (1956, 230),
        //    (-2018, 2733) -- kilometres apart every time. What repeated was
        //    the WOOD, and the wood repeating is now what was asked for.
        //
        //    AND THE OTHER FOUR ARE ONE KEY AWAY. [G] walks pine -> birch ->
        //    cherry -> desert -> oak (see biomeNames, whose ROW ORDER is that
        //    cycle), so the first press leaves the pine. Nothing has become
        //    unreachable; the opening has stopped being a roll.
        int nW = 1;
        if (t.forced) {
            woods[0] = (t.biome == Biome::Birch)    ? kWoodBirch
                       : (t.biome == Biome::Oak)    ? kWoodOak
                       : (t.biome == Biome::Cherry) ? kWoodCherry
                       : (t.biome == Biome::Desert) ? kWoodDesert
                       : (t.biome == Biome::Arctic) ? kWoodArctic
                                                    : kWoodPine;
            nW = 1;
        }
        const uint8_t want = woods[int(hashUnit(seed + 7u, 0u) * float(nW)) % nW];
        if (outWood) *outWood = want;

        // THE DEM WINDOW, WITH THE 200 m OF MARGIN /locate ALREADY USES. A
        // window is finite and heightM holds the border sample outside it, so
        // a spawn past the edge is a spawn on a featureless plain that looks
        // exactly like the terrain having failed to load.
        const float halfX =
            t.usingDem() ? maxf(0.0f, 0.5f * t.dem().spanX() - 200.0f) : 3000.0f;
        const float halfZ =
            t.usingDem() ? maxf(0.0f, 0.5f * t.dem().spanZ() - 200.0f) : 3000.0f;

        // -- TWO PASSES, AND THE SECOND ONE DROPS THE WATER ------------------
        //
        // GIVING UP HERE IS WORSE THAN A DRY SPAWN, and it is not obvious
        // until you follow what "false" costs. The caller falls back to
        // opt_.camX/camZ, which on the DEM path is a lakeside coordinate in
        // REAL metres divided by the shrink -- fine -- and on `--no-dem` is
        // that same pair UNDIVIDED, (-12173, 8026), fourteen kilometres out on
        // an invented landform that has no window at all. The old code never
        // showed this because its non-DEM ring was centred on the ORIGIN and
        // practically always found something to keep.
        //
        // So a window with no shore in the rolled wood gets a spawn in that
        // wood anyway. Dry and in the right forest beats beside a lake in the
        // wrong one, and both beat fourteen kilometres from anywhere.
        for (int pass = 0; pass < 2; ++pass) {
            const bool wantWater = (pass == 0);
            for (uint32_t i = 0; i < 4096; ++i) {
                // A DIFFERENT STREAM PER PASS, or the second pass re-walks the
                // first one's points in the same order and its first keeper is
                // whatever the water gate rejected first -- which is a spot
                // chosen by the gate it just stopped applying.
                const float x = (t.usingDem() ? t.dem().originX() : 0.0f) - halfX +
                                2.0f * halfX * hashUnit(seed + 11u + uint32_t(pass) * 4u, i);
                const float z = -halfZ + 2.0f * halfZ * hashUnit(seed + 13u + uint32_t(pass) * 4u, i);
                if (!(t.woodBit(x, z) & want)) continue;
                // The same two hard gates the scoring loop opens with -- well
                // clear of the shore rather than merely out of the water, and
                // off the scree. Asked here so a doomed anchor is never handed
                // on.
                const float h = t.heightM(x, z);
                if (h < t.waterAt(x, z) + 5.0f) continue;
                const int ci = int(floorf(x / VOXEL_M)), cj = int(floorf(z / VOXEL_M));
                const int slope = maxi(absi(t.heightVox(ci + 1, cj) - t.heightVox(ci - 1, cj)),
                                       absi(t.heightVox(ci, cj + 1) - t.heightVox(ci, cj - 1)));
                if (slope >= VoxelTerrain::kTreeSlope) continue;
                const float d = waterWithin(x, z, kSpawnWaterM);
                if (d < 2.0f) continue;   // that is the lake itself, either pass
                if (wantWater && d >= kSpawnWaterM) continue;
                *outX = x;
                *outZ = z;
                return true;
            }
        }
        return false;
    }

    // WHERE THE GAME OPENS. One clearing in the pine, measured in game and
    // pinned here (user 2026-09-21). Written as constants rather than inline
    // so the two halves of a coordinate cannot drift apart in an edit -- the
    // same reason kPinnedSpawns is a table.
    // -- MOVED TO THE PINE'S FIRST PINNED CLEARING (user 2026-09-22: "make
    //    the 2067 152 231 the very first spawn point ... This needs to be the
    //    first pine forest spawn point") ------------------------------------
    //
    //    THE ROTATION WAS ALREADY RIGHT AND THAT WAS THE CONFUSION. --hop-test
    //    drives the real respawnToNextBiome and prints every landing: press 5
    //    is 2056, 224, which is row one of kPinnedSpawns. What a player never
    //    sees is that row, because the game OPENED in the pine wood and [G]
    //    leaves the wood you are in -- so the first pine you are taken to is
    //    five presses away, and the clearing the game opens at was a different
    //    one entirely.
    //
    //    ONE CLEARING NOW. The opening spawn and the pine rotation's first row
    //    are the same place, so "the first pine forest spawn point" means one
    //    thing however you arrive at it.
    //
    //    THIS SUPERSEDES -2131, -2073 AND ITS NORTH-EAST BEARING (user
    //    2026-09-22, earlier the same day). That clearing is not lost -- it is
    //    row two of the pine rotation at -2121, -2073, where it keeps its own
    //    east-facing bearing.
    // -- ...AND THEN TO THE ARCTIC (user 2026-09-26: "make sure that the
    //    player automatically spawns in the arctic now") --------------------
    //
    //    THE FOURTH MOVE OF THIS LINE, and the pine's history above is the
    //    reason it is a pinned row rather than a roll: a fixed opening is what
    //    was asked for every time the wood was the question. The pine
    //    clearing is still row one of the PINE's rotation, so [G] reaches it
    //    on the first press -- the arctic is last in the cycle.
    //
    //    WORLD -320, -860 IS THE ARCTIC ROW IN kPinnedSpawns, scored on the
    //    grafted Antarctic coast; see the note there. Only meaningful with
    //    the default DEM -- a pinned world or a --no-dem one takes the roll.
    //
    //    ...AND THE ISLAND (the same afternoon, "gather new data for the
    //    arctic"): the opening is the ARCTIC ROW of kPinnedSpawns now, whose
    //    place is Whalers Bay on the Deception Island its piece carries --
    //    resolved at load, see resolveArcticOpening. Nothing here to keep in
    //    step with it: this function asks the row.
    // ...AND WHICH WAY YOU ARE POINTED WHEN YOU GET THERE ------------------
    //
    // (user 2026-09-22: "when the player spawns at -2131 234 -2073, have the
    //  person face north east".)
    //
    // 225 IS SOUTH-WEST BECAUSE 0 IS NORTH. yaw is built everywhere in this
    // engine as atan2(d.x, -d.z), so zero looks down -Z and the angle grows
    // toward +X -- and the compass in app_hud.inl labels exactly that: N at 0,
    // NE at 45, E at 90, SW at 225. The heading and the letters drawn over it
    // cannot disagree, because this number is read against the same convention
    // they are.
    //
    // IT IS THE PINNED ROW'S OWN BEARING, not a fresh choice. kPinnedSpawns
    // says 225 for this clearing, and arriving by [G] and arriving by launching
    // the game are the same arrival -- a composed view that faces two different
    // ways depending on how you got there is two views.
    //
    // A CONSTANT BESIDE THE COORDINATE IT BELONGS TO, for the reason the
    // coordinate is two constants rather than an inline pair: the place and the
    // facing are one decision, and a bare number in the branch below is the
    // half of it that goes stale when somebody moves the clearing.

    // THE OLD OPENING, which the wood's diagnostics still start from -- see
    // woodDiagnostic in chooseSpawn. The pine rotation's first row.
    static constexpr float kWoodDiagAtX = 2056.0f;
    static constexpr float kWoodDiagAtZ = 224.0f;
    static constexpr float kWoodDiagYaw = 225.0f;

    // -- A RANDOM TROPICS BEACH (user 2026-10-04: "always spawn the player on a
    //    beach in the tropics" -- "a random beach") ------------------------------
    // Rolled over the tropics until a point is the beach's sand (Rock on ramp
    // 8/9 -- VoxelTerrain::tropicsBeach) with sand 3 m round it on all four sides,
    // so a real stretch of beach and not a speck, and dry. The beach is ~0.7% of
    // the block, hence the long roll; each try is one cover lookup. Faces the
    // nearest water. False with no tropics (or no beach found).
    bool randomTropicsBeach(uint32_t seed, float *ox, float *oz, float *yawDeg) {
        const VoxelTerrain &t = world_.terrain;
        if (!t.hasTropicsMap() || !t.usingDem()) return false;
        const DemField &d = t.dem();
        const float x0 = t.tropicsSeamX() + 200.0f, x1 = d.originX() + 0.5f * d.spanX() - 50.0f;
        const float hz = std::max(10.0f, 0.5f * d.spanZ() - 50.0f);
        if (x1 <= x0) return false;
        auto sand = [&](float x, float z) { return t.tropicsAt(x, z) && t.tropicsBeach(x, z); };
        for (uint32_t k = 0; k < 400000u; ++k) {
            const uint32_t h = seed * 2654435761u + k * 40503u;
            const float x = x0 + hashUnit(0xBEA1u + h, 1u) * (x1 - x0);
            const float z = (hashUnit(0xBEA2u + h, 2u) * 2.0f - 1.0f) * hz;
            if (!sand(x, z) || !sand(x + 3.0f, z) || !sand(x - 3.0f, z) || !sand(x, z + 3.0f) || !sand(x, z - 3.0f))
                continue;
            if (wetColumnAt(x, z)) continue;
            *ox = x, *oz = z;
            float wx = 0.0f, wz = 0.0f;
            if (yawDeg && t.usingCover() && t.cover().nearestWater(x, z, 400.0f, &wx, &wz))
                *yawDeg = std::atan2(wx - x, -(wz - z)) * 57.29578f;   // Camera::direction: (sin y, -cos y)
            return true;
        }
        return false;
    }

    void chooseSpawn() {
        uint32_t seed = opt_.spawnSeed;
        if (seed == 0) {
            const uint64_t t =
                uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
            // Mixed rather than truncated: the low bits of a steady clock move
            // in lockstep with its resolution, and two launches a millisecond
            // apart should not land next to each other.
            seed = uint32_t(t * 0x9E3779B97F4A7C15ull >> 32) | 1u;
        }

        const VoxelTerrain &t = world_.terrain;
        // -- A RANDOM PLACE IN THE PINE WOOD (user 2026-09-27: "on spawn, make
        //    the spawn random, just make the spawn in the pine forest") ---------
        //
        // Rolled over the whole data window, 300 m in from its edge, until a
        // point is dry, well inside the pine (pine 150 m out on all four
        // sides, so never on the ecotone), gentle and wooded. That point
        // becomes the anchor the camPlace search below settles on -- the same
        // search that used to settle on one fixed lake. The seed is the launch
        // clock unless --spawn gives one, and the line below prints it.
        if (opt_.randomPineSpawn && !opt_.camGiven && t.usingDem()) {
            const DemField &d = t.dem();
            const float hx = std::max(10.0f, 0.5f * d.spanX() - 300.0f);
            const float hz = std::max(10.0f, 0.5f * d.spanZ() - 300.0f);
            // ...IN THE TROPICS NOW (user 2026-10-02: "make the player spawn in the tropics
            // automatically") -- the same roll, its wood the tropics' where the world has
            // them, and never on the beach
            const bool trop = t.hasTropicsMap();
            // ...ON A RANDOM BEACH THERE NOW (user 2026-10-04: "always spawn the
            // player on a beach in the tropics" -- "a random beach"): put down on
            // the sand itself, facing the sea, and NOT handed to the openness
            // search below, which walked a rolled spot hundreds of metres inland
            if (trop) {
                float bx = 0.0f, bz = 0.0f, yaw = opt_.yaw;
                if (randomTropicsBeach(seed, &bx, &bz, &yaw)) {
                    opt_.camX = bx;
                    opt_.camZ = bz;
                    if (!opt_.yawGiven) opt_.yaw = yaw;
                    std::printf("  spawn    a random beach in the tropics: %.0f, %.0f, facing %.0f (--spawn %u to come back)\n",
                                double(bx), double(bz), double(opt_.yaw), unsigned(seed));
                    std::fflush(stdout);
                    return;
                }
            }
            auto pine = [&](float x, float z) {
                return trop ? (t.tropicsAt(x, z) && !t.tropicsBeach(x, z)) : (t.woodBit(x, z) & kWoodPine) != 0;
            };
            float bx = opt_.camX, bz = opt_.camZ;
            int best = -1;
            for (uint32_t k = 0; k < 800 && best < 3; ++k) {
                const uint32_t h = seed * 2654435761u + k * 40503u;
                const float x = d.originX() + (hashUnit(0x51A7u + h, 1u) * 2.0f - 1.0f) * hx;
                const float z = (hashUnit(0x9E3Bu + h, 2u) * 2.0f - 1.0f) * hz;
                if (!pine(x, z) || !pine(x + 150.0f, z) || !pine(x - 150.0f, z) || !pine(x, z + 150.0f) ||
                    !pine(x, z - 150.0f))
                    continue;
                if (wetColumnAt(x, z)) continue;
                // ...and not under the peaks' snow: the pine wood runs up into
                // it, and a spawn in a snowfield is not "in the pine forest".
                auto snowy = [&](float sx, float sz) { return t.snowDepthAt(sx, sz, t.heightM(sx, sz)) > 0.02f; };
                if (snowy(x, z) || snowy(x + 150.0f, z) || snowy(x - 150.0f, z) || snowy(x, z + 150.0f) ||
                    snowy(x, z - 150.0f))
                    continue;
                const float s = 2.0f;
                const float gx = (d.heightM(x + s, z) - d.heightM(x - s, z)) / (2.0f * s);
                const float gz = (d.heightM(x, z + s) - d.heightM(x, z - s)) / (2.0f * s);
                const bool gentle = gx * gx + gz * gz < 0.35f * 0.35f;
                const bool wooded = t.usingCover() && t.cover().isForest(x, z);
                const int score = 1 + (gentle ? 1 : 0) + (wooded ? 1 : 0);
                if (score > best) { best = score; bx = x; bz = z; }
            }
            if (best > 0) {
                opt_.camX = bx;
                opt_.camZ = bz;
                std::printf("  spawn    rolled a place in the %s: %.0f, %.0f (--spawn %u to come back)\n",
                            trop ? "tropics" : "pine wood", double(bx), double(bz), unsigned(seed));
                std::fflush(stdout);
            }
        }
        float bestX = opt_.camX, bestZ = opt_.camZ;
        bool found = false;

        // -- THE OPENING IS ONE PLACE NOW (user 2026-09-21: "spawn the player
        //    first in the -2131 234 -2073. spawn the player here upon opening
        //    the game") ------------------------------------------------
        //
        //    ABOVE THE ROLL, NOT INSTEAD OF IT. Everything below still exists
        //    and still runs for [G], for /locate and for --spawn N; this is
        //    the BOOT only, which is the one arrival the ask is about.
        //
        //    A NAMED PLACE STILL WINS. --acadia, --ouachita, --lake, --peak,
        //    --front and an explicit --cam-x/--cam-z all set camGiven or
        //    camPlace, and each of them means "take me THERE" -- a fixed
        //    opening that overrode them would make six flags silently do
        //    nothing. Same for a forced biome: --desert asks for sand, and
        //    this clearing is pine.
        //
        //    THE y IS NOT USED, for the reason every pinned spawn in this
        //    engine gives: placeOnGround stands the body on whatever ground it
        //    finds, which is the only height that survives an edit, a dig or a
        //    different DEM. 234 is where the ground happened to be when it was
        //    read.
        // -- ...BUT THE WOOD'S DIAGNOSTICS STILL OPEN IN THE WOOD ------------
        //
        // (2026-09-26, the day the opening moved to the ice.) These tests were
        // written against the pine clearing and each one needs something the
        // arctic does not have within reach of the spawn: a tree to fell, fruit
        // to pick, soil to sample, a duck, a hunter that bites, a ladybird on a
        // leaf. Measured on the first build that opened on the ice: fell, food,
        // soil, duck, bite and aim all came back "nothing here" or FAIL, and
        // every one of them is a report about the spawn rather than about the
        // code under test. So they keep the clearing -- row one of the pine's
        // rotation, unchanged -- and the player gets the arctic.
        const bool woodDiagnostic = opt_.fellTest || opt_.fellLive || opt_.foodTest ||
                                    opt_.soilTest || opt_.duckTest || opt_.biteTest ||
                                    opt_.aimTest || opt_.lbugTest || opt_.chipHoldTest ||
                                    opt_.clipTest;   // nothing to clip against on the ice
        if (woodDiagnostic && !opt_.camGiven && !opt_.camPlace && !t.forced &&
            opt_.spawnSeed == 0) {
            opt_.camX = kWoodDiagAtX;
            opt_.camZ = kWoodDiagAtZ;
            if (!opt_.yawGiven) opt_.yaw = kWoodDiagYaw;
            std::printf("  spawn    a wood diagnostic -- the pine clearing, %.0f, %.0f\n",
                        double(kWoodDiagAtX), double(kWoodDiagAtZ));
            std::fflush(stdout);
            return;
        }
        if (!opt_.camGiven && !opt_.camPlace && !t.forced && opt_.spawnSeed == 0) {
            const PinnedSpawn &open = kPinnedSpawns[0];   // the arctic row, first by design
            float openX = 0.0f, openZ = 0.0f;
            pinnedAt(open, &openX, &openZ);
            opt_.camX = openX;
            opt_.camZ = openZ;
            // -- ...AND THAT COUNTS AS A VISIT TO THE PINE -----------------
            //
            // (user 2026-09-22: "when pressing g, you spawn me at the first
            //  pine spawn point AGAIN. instead of rotating to the next pine
            //  spawn point." -- reported twice.)
            //
            // THE ROTATION WAS NEVER BROKEN. --hop-test 16 walks the cycle and
            // presses 5, 10 and 15 land on the three pine rows in order. What
            // was wrong is where it STARTS: pinnedVisit_ is zero at launch, and
            // this line puts the player on pine row 0 -- so the first time [G]
            // comes back round to the pine, five presses later, it serves row 0
            // again. From the seat that is the same clearing twice with four
            // other woods in between, which is exactly the report.
            //
            // SO THE OPENING CLEARING IS COUNTED. It IS a visit to the pine;
            // it simply did not go through respawnToNextBiome to be counted as
            // one. Found by index rather than by comparing coordinates, so
            // moving kOpenAtX/Z to another pinned row keeps this honest.
            // THE ARCTIC'S NOW (2026-09-26): the opening is the arctic row, so
            // it is the arctic's visit that is counted -- found through the
            // table rather than assumed, so the next move of the opening needs
            // no edit here.
            for (const Biome ob : {Biome::Arctic, Biome::Pine}) {
                for (uint32_t k = 0, seen = 0; k < uint32_t(std::size(kPinnedSpawns)); ++k) {
                    const PinnedSpawn &ps = kPinnedSpawns[k];
                    if (ps.biome != ob) continue;
                    if (&ps == &open)
                        pinnedVisit_[size_t(ob)] = seen + 1;
                    ++seen;
                }
            }
            // -- ...FACING NORTH-EAST -------------------------------------
            //
            //    AND --yaw STILL WINS, which is the same deference every other
            //    line in this branch pays: a flag that names a place means take
            //    me THERE, and one that names a heading means point me THAT
            //    way. yawGiven is the only reason that flag exists -- see the
            //    "facing it" block at the end of this function, which asks the
            //    identical question before aiming a roamed spawn at water.
            //
            //    HERE RATHER THAN IN THE DEFAULT. Options::yaw is 205 and stays
            //    205: it is the fallback for every OTHER way into the world --
            //    --cam-x, a forced biome, a seeded roll -- and moving it would
            //    re-aim all of them to answer a question about one clearing.
            if (!opt_.yawGiven) opt_.yaw = open.yaw;
            std::printf("  spawn    the opening, the %s, %.0f, %.0f (yaw %.0f)\n",
                        t.woodName(openX, openZ), double(openX), double(openZ), double(opt_.yaw));
            std::fflush(stdout);
            return;
        }

        // -- STAGE ONE: WHERE TO LOOK ----------------------------------------
        //
        // A FLAG THAT NAMES A PLACE WINS. --acadia, --ouachita, --lake, --peak
        // and --front each set camX/camZ to a spot scored over their own
        // window and each of them means take me THERE; roaming would turn all
        // five into "somewhere else" while still printing a happy spawn line.
        // See Options::camPlace.
        //
        // AND A FAILED ROLL FALLS BACK TO THE OLD ANCHOR rather than to the
        // world origin, which on measured ground is a specific spot in
        // Colorado that nobody chose. A window with no shore in the rolled
        // wood is not a crash, it is a window -- --no-cover on an invented
        // landform can be exactly that -- and the spawn is still a spawn.
        //
        // -- AND A ROLL THAT LANDS ON BARE GROUND IS RE-ROLLED ---------------
        //
        // Stage one only promises a shore in the right wood; whether there is
        // a GLADE within 400 m of it is the ring's question, and on rocky
        // high ground the answer is no. Measured with tests/spawn_probe.cpp:
        // two launches in twenty found nothing inside the openness band and
        // fell back to the anchor -- which is a legal spawn on bare scree with
        // a lake 41 m away, and reads as the picker having given up. One spot
        // like that was rendered to check, and it is: no trees, no glade, the
        // reply saying "nothing better found".
        //
        // THE ANCHOR IS THE CHEAP HALF, so re-rolling it is what to do about
        // that -- three tries takes the 10% to about one launch in a thousand.
        // Each attempt salts the seed so it draws a different anchor AND a
        // different ring; re-running the same two streams would find the same
        // nothing three times.
        float anchorX = opt_.camX, anchorZ = opt_.camZ;
        uint8_t rolled = 0;
        bool roamed = false;

        // -- HOW OPEN IS IT, AND IS THE OPENING FACING THE SUN --------------
        //
        // The stand-density field is what plants the trees -- the gate in
        // scene/chunks.h keeps 5% of the base density at 0.30 and 97% at 0.62 --
        // so asking it is asking how many trunks are here, without a chunk
        // having to exist.
        //
        // A DISC, NOT A POINT. One cell of low density is a hole between two
        // trees, not a glade; a ring at twelve metres is what tells the two
        // apart.
        //
        // AND ALONG THE SUN'S OWN LINE, which is the half that actually
        // delivers sunlight. A clearing is not the same thing as a sunlit
        // clearing: at the default elevation of 24 degrees a 22 m pine throws
        // about fifty metres of shadow, so a twenty-metre glade with a wall of
        // trees on its sunward side is in shade for the whole morning. The
        // sunward samples run out to sixty metres and carry half the score.
        //
        // The azimuth is the one the options carry rather than the clock's,
        // because the clock is not running yet when this is called -- and the
        // base is where the day starts, which is when a spawn happens.
        FbmMemo dm;
        const float sunA = opt_.sunAz * PI / 180.0f;
        const float sunX = cosf(sunA), sunZ = sinf(sunA);
        auto openness = [&](float px, float pz) {
            float local = t.standDensity(px, pz, dm);
            for (int k = 0; k < 8; ++k) {
                const float a2 = float(k) * (TWO_PI / 8.0f);
                local += t.standDensity(px + cosf(a2) * 12.0f, pz + sinf(a2) * 12.0f, dm);
            }
            local *= (1.0f / 9.0f);
            float sunward = 0.0f;
            for (int k = 1; k <= 6; ++k) {
                const float d2 = float(k) * 10.0f;
                sunward += t.standDensity(px + sunX * d2, pz + sunZ * d2, dm);
            }
            sunward *= (1.0f / 6.0f);
            return 0.5f * local + 0.5f * sunward;
        };

        // -- AND CAN THE GROUND ITSELF SEE THE SUN --------------------------
        //
        // Openness is about TRUNKS. This is about the hill, and at this sun it
        // matters just as much: 24 degrees of elevation means a rise of one
        // metre shadows two and a half metres of ground behind it, so a glade
        // on the wrong side of a ridge is a glade in shade all morning. The
        // first cut of this found beautifully sparse spots that were dark.
        //
        // One march along the sun's own bearing, out to ninety-odd metres,
        // asking whether the height field ever climbs above the line the sun
        // comes in on. It is the honest terrain-shadow test and it is cheap
        // enough BECAUSE it runs last -- only for a candidate that has already
        // beaten everything before it, which is a handful of times, not 512.
        //
        // The elevation is the option's rather than the clock's, for the reason
        // the azimuth is: the clock has not started when this is called.
        const float tanEl = tanf(maxf(2.0f, opt_.sunEl) * PI / 180.0f);
        auto sunlit = [&](float px, float pz, float ph) {
            for (int k = 1; k <= 16; ++k) {
                const float d2 = float(k) * 6.0f;
                if (t.heightM(px + sunX * d2, pz + sunZ * d2) > ph + d2 * tanEl) return false;
            }
            return true;
        };

        // THE BEST OF ALL OF THEM, not the first that passes. The old rule took
        // whatever candidate cleared a band and stopped, which is why it opened
        // in a wood as often as not: a band admits the thick end of itself just
        // as readily as the thin end.
        float bestScore = 1e9f;
        // THE FALLBACK IS THE ANCHOR, which stage one already proved is
        // standable, off the scree and beside water. It used to be
        // opt_.camX/camZ -- fine when the ring was centred there and a
        // coordinate from another world once it was not.
        float anyX = opt_.camX, anyZ = opt_.camZ, anyScore = 1e9f;

        for (uint32_t attempt = 0; attempt < 3 && !found; ++attempt) {
            const uint32_t sd = seed + attempt * 0x9E37u;
            if (!opt_.camPlace) {
                roamed = pickShoreAnchor(sd, &anchorX, &anchorZ, &rolled);
                // A window with no shore in the rolled wood will not grow one on
                // the next try, so there is nothing to re-roll for.
                if (!roamed) break;
            }
            // THE FIRST ATTEMPT'S ANCHOR IS THE FALLBACK. Once the ring below
            // has scored anything at all, anyScore is set and this stops
            // firing -- so a run where no attempt finds a glade keeps the
            // first anchor, which stage one already proved is standable and
            // beside water.
            if (anyScore > 1e8f) {
                anyX = anchorX;
                anyZ = anchorZ;
            }

            for (uint32_t i = 0; i < 512; ++i) {
                // A disc, sampled with a square root so the points are spread over
                // the AREA rather than piled up near the middle.
                // ------------------------------------ SEARCH AROUND THE ANCHOR
                // This ring used to be centred on the WORLD ORIGIN, which on an
                // invented landform is as good a place as any -- every direction
                // looks the same. On measured ground it is a specific spot in
                // Colorado that nobody chose, and it threw the search kilometres
                // away from the lakeside point opt_.camX/camZ names. The radius
                // shrinks with it: 3 km of wander is how you leave the shore.
                //
                // AND THE CENTRE IS STAGE ONE'S NOW, not opt_.camX/camZ. That is
                // the whole of what made every launch land in one clearing: the
                // ring was fine, it was only ever asked around ONE point. It stays
                // TIGHT even when nothing anchored it -- the 200..3000 m arm is
                // gone, because a shore anchor is a place worth staying near and
                // three kilometres of wander is how you leave it.
                const float r = 30.0f + 370.0f * sqrtf(hashUnit(sd + 1u, i));
                const float a = hashUnit(sd + 2u, i) * 6.2831853f;
                const float x = anchorX + r * cosf(a), z = anchorZ + r * sinf(a);
                // AND IT STAYS IN THE WOOD THAT WAS ROLLED. A band is 800 m wide
                // and this ring reaches 400, so an anchor near a band edge can
                // hand back a glade in the NEXT wood -- which is harmless to stand
                // in and makes "pick a biome at random" false. The anchor is
                // itself in the band, so there is always something left to pick.
                if (roamed && !(t.woodBit(x, z) & rolled)) continue;

                const float h = t.heightM(x, z);
                // WELL CLEAR OF THE SHORE, not merely out of the water. topMaterial
                // paints a sand band for the first 3.4 m above the waterline, so a
                // spawn a metre up is a spawn on a beach -- which is the one part
                // of this world with no trees in it and the last place to open a
                // forest in.
                // Asked per candidate rather than hoisted: the waterline is per
                // band now, and a spawn search ranges far enough to cross one.
                if (h < t.waterAt(x, z) + 5.0f) continue;

                const int ci = int(floorf(x / VOXEL_M)), cj = int(floorf(z / VOXEL_M));
                const int slope = maxi(absi(t.heightVox(ci + 1, cj) - t.heightVox(ci - 1, cj)),
                                       absi(t.heightVox(ci, cj + 1) - t.heightVox(ci, cj - 1)));
                if (slope >= VoxelTerrain::kTreeSlope) continue;  // scree, not ground

                // WATER IS PART OF THE SCORE NOW, not a hope. openness() alone
                // picks a sunlit clearing and does not care whether it can see a
                // lake -- which is why "spawn near water" produced a spawn nowhere
                // near water even with the coordinates measured off the shore.
                // Lower is better here, so distance is a penalty; beyond kWantM it
                // stops mattering and openness decides again.
                float score = openness(x, z);
                if (t.usingCover()) {
                    // A SHORE, NOT A SWIM. Penalising distance alone drove every
                    // seed to distance ZERO -- standing in Cheesman. The depth
                    // guard above could not catch it either: it asks waterAt(),
                    // which is the PROCEDURAL waterline and is unset on the DEM
                    // path, so a lake the imagery knows about is invisible to it.
                    //
                    // Anything inside kWantM is equally good, so the openness term
                    // still chooses between shoreline sites rather than being
                    // overridden by a metre of distance.
                    const float kWantM = 40.0f;
                    const float d = t.cover().waterDistance(x, z, kWantM * 3.0f);
                    if (d < 2.0f) continue;               // that is the lake itself
                    score += 0.9f * minf(1.0f, maxf(0.0f, d - kWantM) / kWantM);
                }
                // Kept whatever happens, so a seed that finds nothing ideal still
                // spawns somewhere sensible rather than at the world origin.
                if (score < anyScore) {
                    anyScore = score;
                    anyX = x;
                    anyZ = z;
                }
                // TOO THICK is a wall of trunks to wake up in. TOO OPEN is a bald
                // patch, which is not the wood this engine is for -- the point is
                // to open in sunlight AMONG trees, not away from them.
                if (score > 0.45f || score < 0.20f) continue;
                if (score >= bestScore) continue;
                // LAST, because it is the expensive one -- see the note over it.
                if (!sunlit(x, z, h)) continue;
                bestScore = score;
                bestX = x;
                bestZ = z;
                found = true;
            }
        }   // ...and try another anchor if this one had no glade near it
        if (!found) {
            bestX = anyX;
            bestZ = anyZ;
            bestScore = anyScore;
        }

        opt_.camX = bestX;
        opt_.camZ = bestZ;
        // -- AND THE LINE SAYS WHICH WOOD IT ROLLED --------------------------
        //
        // The one thing a spawn line could never answer was "why am I here
        // again", and with a biome now being CHOSEN it is the first thing to
        // check when a run looks wrong. It prints the wood UNDERFOOT rather
        // than the bit that was rolled -- the loop keeps the two the same, so
        // a line that disagrees with the roll is a report about the loop
        // rather than a reassuring echo of the roll.
        std::printf("  spawn    %.1f, %.1f  the %s wood  openness %.2f%s  "
                    "(--spawn %u to come back here)\n",
                    bestX, bestZ, t.woodName(bestX, bestZ), double(bestScore),
                    found ? "" : " -- nothing better found", unsigned(seed));
        if (!roamed && !opt_.camPlace)
            std::printf("  spawn    no shore found in the rolled wood -- fell back to the "
                        "window's own anchor\n");
        std::fflush(stdout);
        if (world_.terrain.usingCover()) {
            const float d = world_.terrain.cover().waterDistance(opt_.camX, opt_.camZ, 400.0f);
            printf("  spawn    water is %.0f world m away\n", d);
            // AND LOOK AT IT. Spawning 24 m from a lake while facing a
            // boulder is indistinguishable from not spawning near a lake at
            // all -- the request was about what you SEE. yaw = atan2(dx, -dz)
            // is this camera's convention: direction() is
            // (sin y, ., -cos y), so -z is yaw 0.
            float wx = 0.0f, wz = 0.0f;
            if (!opt_.yawGiven &&
                world_.terrain.cover().nearestWater(opt_.camX, opt_.camZ, 400.0f, &wx, &wz)) {
                opt_.yaw = atan2f(wx, -wz) * 180.0f / PI;
                printf("  spawn    facing it, yaw %.0f\n", opt_.yaw);
            }
        }
    }

    // A spawn inside a trunk is a spawn you cannot walk out of: a tree is a
    // wall at every height, so the collision resolver has nowhere to push you.
    // The terrain test above cannot see trees -- they are placed per chunk and
    // no chunk existed yet -- so this runs once the ring is resident and steps
    // outward until the body fits.
    // How far a solid may rise above the ground before standing where it is
    // counts as being INSIDE it rather than on it. A voxel is 10 cm and the
    // player steps up rather more than that, so this is a low kerb: anything
    // taller is something you would be buried in.
    static constexpr float kSpawnStepM = 0.45f;

    void nudgeOutOfSolids() {
        // NOT named 'near'. windows.h, which this file includes for the mouse
        // capture, still defines near and far as empty macros from the segmented
        // memory era, and the error it produces names neither of them.
        std::vector<Solid> nearby;
        world_.collidersNear(player_.pos, 12.0f, &nearby);
        // -- INSIDE IS THE TEST, NOT UNSTANDABLE (user 2026-09-07) ----------
        //
        // "dont spawn me into rocks, or anything for that matter." This asked
        // `!s.standable`, which excludes precisely the thing that was being
        // complained about: a rock IS standable -- that is what lets you climb
        // a small one -- so every rock in the wood was skipped by the test
        // meant to keep you out of them, and a spawn inside a boulder was not a
        // near miss but a case the check declined to look at.
        //
        // Standable is the wrong question anyway. Standing ON a rock is fine
        // and being INSIDE one is not, and those differ by HEIGHT, not by kind.
        // So the test is vertical now: a solid blocks the spot if its footprint
        // holds you AND its top stands more than a step above the ground you
        // would be placed on -- which is the definition of being embedded in
        // it. A pebble whose top is within a step is something you walk onto,
        // and it still does not block.
        //
        // Trunks keep working unchanged: a trunk's top is a canopy twenty
        // metres up, so it fails the height test by a mile, exactly as it
        // failed the standable test before.
        //
        // AND THE FOOTPRINT IS THE MODEL'S VOXELS. `touches` is the collider
        // ellipse -- a circle round the widest part of a model's bottom two
        // metres -- so it covered several metres of open air beside a big
        // boulder and pushed a spawn out of ground that was perfectly clear,
        // while a body under a leaning crown was inside voxels the ellipse did
        // not reach. Asking the voxels answers both, and answers them about the
        // body's own height rather than about a shadow on the ground.
        TerrainMemo nm;
        auto blocked = [&](float x, float z) {
            // -- ...AND NOT IN THE WATER EITHER -------------------------
            //
            // (user 2026-09-20: "prevent the player from spawning in rocks or
            //  water".)
            //
            // THE ROCK HALF OF THIS WAS FIXED AND THE WATER HALF WAS NEVER
            // ASKED. Everything below is about SOLIDS, so a spawn could land
            // in a lake and nothing here would object -- and the spawn picker
            // deliberately steers toward water now (it takes the first shore
            // in the band and rings a glade round it), so the one thing that
            // makes a wet spawn more likely is the same change that made
            // spawns interesting.
            //
            // wetColumnAt is this engine's ONE definition of wet -- the same
            // three calls WaterField::rebuild makes and the same question the
            // bunnies and the lily pads ask -- so the spawn cannot disagree
            // with the lake about where the lake is.
            if (wetColumnAt(x, z)) return true;
            const float g = world_.terrain.heightM(x, z, nm);
            for (const Solid &s : nearby) {
                if (s.hx <= 0.0f || s.hz <= 0.0f) continue;
                if (s.vol) {
                    if (solidBoxOverlap(s, x, g, z, g + kBodyHeightM, player_.halfWidth, VOXEL_M))
                        return true;
                    continue;
                }
                if (!touches(s, x, z, player_.halfWidth)) continue;
                if (s.top > g + kSpawnStepM) return true;
            }
            return false;
        };
        if (!blocked(player_.pos.x, player_.pos.z)) return;

        // Outward in rings rather than in a random walk, so the nudge is the
        // SHORTEST one that works and the spot stays the spot that was chosen.
        for (int ring = 1; ring <= 16; ++ring) {
            const float rad = 0.5f * float(ring);
            for (int step = 0; step < 16; ++step) {
                const float a = 6.2831853f * float(step) / 16.0f;
                const float x = player_.pos.x + rad * cosf(a);
                const float z = player_.pos.z + rad * sinf(a);
                if (blocked(x, z)) continue;
                opt_.camX = x;
                opt_.camZ = z;
                player_.placeOnGround(walkWorld(), x, z);
                pos_ = player_.eyePosition();
                std::printf("  spawn    stepped %.1f m clear of solid ground cover\n", rad);
                std::fflush(stdout);
                return;
            }
        }
    }

    #include "ui/app_hud.inl"
    #include "ui/app_cinema.inl"
};

}  // namespace v2

