// ---------------------------------------------------------------------------
// app_console.cpp -- the BODIES of the ForestApp methods declared in ui/app_console.inl.
//
// The class is still declared in platform/app.h with ui/app_console.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include "world/world_wind.h"

namespace v2 {

std::vector<std::string> ForestApp::completions(const std::string &line) const {
    // Split off the token being typed. A trailing space means a NEW token,
    // which is why this cannot just take the text after the last space.
    size_t cut = line.find_last_of(' ');
    const bool firstTok = (cut == std::string::npos);
    const std::string tok = firstTok ? line : line.substr(cut + 1);
    std::vector<std::string> pool;
    if (firstTok) {
        // THE SLASH IS OPTIONAL, BECAUSE runCommand MAKES IT OPTIONAL -- it
        // strips any leading '/' before it looks at the verb, so `locate
        // longs` works and used to complete to nothing. A suggester that
        // does not accept what the parser accepts trains the user out of a
        // form that works.
        const bool slashed = tok.empty() || tok[0] == '/';
        for (const char *v : {"tp", "where", "help"})
            pool.push_back(slashed ? std::string("/") + v : std::string(v));
    } else {
        std::string verb = line.substr(0, line.find(' '));
        if (!verb.empty() && verb[0] == '/') verb.erase(verb.begin());
        for (char &c : verb) c = char(tolower((unsigned char)c));
        if (verb != "tp") return {};
        pool.push_back("water");
        // FIRST, matching the order runCommand resolves them in -- a
        // completion list that ranks names differently from the parser is
        // how you end up Tab-completing to something you cannot reach.
        for (const World::LevelMap &m : world_.levelMaps()) pool.push_back(m.name);
        for (const BiomeName &bn : biomeNames()) pool.push_back(bn.name);
        if (world_.terrain.hasTropicsMap()) pool.push_back("tropics");
        for (const PoiIndex::Poi &p : poi_.all()) pool.push_back(p.name);
        for (const LifeName &ln : lifeNames()) pool.push_back(ln.name);
    }
    // CASE-INSENSITIVE, for the same reason: runCommand lowercases both the
    // verb and the argument, so LOCATE is a real command, and matching
    // case-sensitively made the ghost vanish the moment caps lock was on.
    // What gets COMMITTED is still the candidate's own spelling.
    std::string key = tok;
    for (char &c : key) c = char(tolower((unsigned char)c));
    std::vector<std::string> hit;
    for (const std::string &c : pool) {
        if (c.size() < key.size()) continue;
        bool same = true;
        for (size_t i = 0; i < key.size(); ++i)
            if (char(tolower((unsigned char)c[i])) != key[i]) { same = false; break; }
        if (same) hit.push_back(c);
    }
    return hit;
}

std::string ForestApp::commonPrefix(const std::vector<std::string> &v) {
    if (v.empty()) return std::string();
    std::string p = v[0];
    for (size_t i = 1; i < v.size(); ++i) {
        size_t k = 0;
        while (k < p.size() && k < v[i].size() && p[k] == v[i][k]) ++k;
        p.resize(k);
    }
    return p;
}

std::string ForestApp::runCommand(std::string line) {
    while (!line.empty() && (line.front() == ' ' || line.front() == '/')) line.erase(line.begin());
    while (!line.empty() && line.back() == ' ') line.pop_back();
    if (line.empty()) return std::string();

    std::string verb = line, arg;
    const size_t sp = line.find(' ');
    if (sp != std::string::npos) {
        verb = line.substr(0, sp);
        arg = line.substr(sp + 1);
        while (!arg.empty() && arg.front() == ' ') arg.erase(arg.begin());
    }
    for (char &c : verb) c = char(tolower((unsigned char)c));
    for (char &c : arg) c = char(tolower((unsigned char)c));

    // /screenshot IS [6], typed -- the frame is written at the end of this
    // frame (tickScreenshot), game only, into the recordings folder.
    if (verb == "screenshot") {
        screenshotAsk_ = true;
        return "screenshot -- the next frame";
    }

    // /wind -- what NVIDIA Flow says the air is doing here (world/world_wind.h)
    if (verb == "wind") {
        char windLine[256];
        windField().describe(pos_, windLine, int(sizeof windLine));
        std::printf("%s\n", windLine);
        std::fflush(stdout);
        return windLine;
    }

    // /remesh -- every resident chunk, near and far, meshed again by the
    // code that is running NOW (user 2026-10-04, live reload). A live
    // reload of world\ or voxel\ does this by itself (platform/
    // livereload.h); this is for a terrain change made from anywhere else.
#if V2_LIVE
    // /restart -- Ctrl+F8, typed: rebuild, then back here (see liveRestart)
    if (verb == "restart") {
        liveRestart();
        return "restarting -- back here after the rebuild";
    }
    if (verb == "remesh") {
        world_.retargetTerrain();
        return "re-meshing the ground";
    }
    // /reloadterrain -- the HEIGHTS re-read from the .vbdem on disk, then
    // re-meshed: a terrain tool (tools/tropics/*.py) run while the game is
    // up shows without a restart. Heights only -- the cover (.vbcov) is
    // processed and cached at load, and a change to it still needs one.
    if (verb == "reloadterrain") {
        if (!world_.terrain.reloadDemSamples(opt_.demPath))
            return "could not re-read the heights (not a pinned world, or the file changed size)";
        world_.retargetTerrain();
        return "heights re-read from disk -- re-meshing the ground";
    }
#endif

    // /respawn IS [G], typed -- the same deferred hop (load there, then go;
    // see hopTo), so a headless run can drive it with --cmd-at.
    if (verb == "respawn") {
        if (hopPending()) return "already loading a respawn";
        respawnToNextBiome(/*deferred=*/true);
        return hopPending() ? "respawn -- loading the destination first" : "respawned";
    }

    // /tp REPLACED /locate (user 2026-09-27: "replace the /locate command
    // with the /tp command. let the player /tp to specific coords"). It is
    // the same verb with one more form: numbers first, then every name
    // /locate knew, in the order it knew them.
    if (verb == "tp") {
        if (arg.empty()) return locateMenu("tp where?  x z  |  x y z  |  a name:");
        // ------------------------------------------ COORDINATES
        //
        // `x z` or `x y z`, commas allowed, in the numbers /where prints --
        // so a spot read off /where can be typed straight back. y is the
        // EYE, because that is what /where reports; below the ground it is
        // clamped to standing on it, above it you arrive in the air and
        // fall (or hover, if flying). Anything that does not parse as two
        // or three numbers is a name and goes on to the tables below.
        {
            std::string nums = arg;
            for (char &c : nums)
                if (c == ',') c = ' ';
            float v[4];
            int got = 0;
            const char *cur = nums.c_str();
            bool bad = false;
            while (*cur) {
                while (*cur == ' ') ++cur;
                if (!*cur) break;
                char *end = nullptr;
                const float f = std::strtof(cur, &end);
                if (end == cur || got == 4) { bad = true; break; }
                v[got++] = f;
                cur = end;
            }
            if (!bad && (got == 2 || got == 3)) {
                const float tx = v[0], tz = got == 3 ? v[2] : v[1];
                if (!std::isfinite(tx) || !std::isfinite(tz) ||
                    (got == 3 && !std::isfinite(v[1])))
                    return std::string("tp: not a number");
                teleportTo(tx, tz);
                if (got == 3) {
                    const float feet = v[1] - player_.eyeHeight();
                    if (feet > player_.pos.y) {
                        player_.pos.y = feet;
                        player_.vy = 0.0f;
                        player_.onGround = false;
                        pos_ = player_.eyePosition();
                    }
                }
                char buf[96];
                std::snprintf(buf, sizeof(buf), "%.0f, %.0f, %.0f", pos_.x, pos_.y, pos_.z);
                return std::string(buf);
            }
        }
        // ------------------------------------------ A MAP IN THE ARCADE
        //
        // (user 2026-09-18: "I want to be able to type /locate (map name)
        // for example.")
        //
        // FIRST, AND THAT ORDERING IS THE ONE JUDGEMENT HERE. A map name is
        // authored in the voxelizer and a biome or an animal is not, so a
        // map is the only kind of name a person can COLLIDE with by naming
        // a map "oak" -- and if they do, they meant the map. Everything
        // below this is unreachable only for a name somebody deliberately
        // made ambiguous.
        //
        // IT ALSO WALKS YOU THROUGH THE DOOR. The maps are a separate world
        // (see World::setLevel), so "take me to the canyon" from the wood
        // has to do what [O] does first -- including saving where you were,
        // or leaving by [O] later drops you at the origin, underground.
        // That is app_input.inl's note and this is the same trap.
        if (const World::LevelMap *m = world_.findLevelMap(arg)) {
            if (!enterLevelAt(*m))
                return std::string("the arcade has no geometry built -- run "
                                   "tools/voxelize_arcade.py");
            char buf[160];
            std::snprintf(buf, sizeof(buf), "%s -- %.0f x %.0f m", m->name.c_str(),
                          float(m->x1 - m->x0) * VOXEL_M, float(m->z1 - m->z0) * VOXEL_M);
            return std::string(buf);
        }
        // WATER IS NOT A BIOME, so it is not a row in that table -- it is
        // a feature of the landform inside one. Handled before the band
        // loop, and it works in a pinned world too, unlike the bands.
        if (arg == "water" || arg == "lake") {
            float wx = 0.0f, wz = 0.0f;
            if (!nearestWater(&wx, &wz))
                // NOT "the birch wood has none at all" any more: that was
                // true when birchWater was kNoWater and has not been since
                // the lakes landed. All three woods are wet now -- 5.9% of
                // the pine, 7.6% of the birch, 7.5% of the oak -- so a miss
                // here means you are between basins, not in a dry wood.
                return std::string("no water within 6 km -- lakes sit in basins, "
                                   "and you are between them; walk on or try "
                                   "/tp <wood>");
            teleportTo(wx, wz);
            char buf[160];
            std::snprintf(buf, sizeof(buf), "the shore -- %.0f, %.0f", wx, wz);
            return std::string(buf);
        }
        // ------------------------------------------- A PLACE IN THE WINDOW
        // Summits and lakes found in the loaded elevation data (world/poi.h),
        // so this works in any window and cannot be wrong about where a
        // thing is -- which recalled coordinates were, three times.
        if (const PoiIndex::Poi *p = poi_.find(arg)) {
            float sx = p->x, sz = p->z;
            bool shore = false;
            if (p->lake) {
                // ---------------------------------- THE SHORE, NOT THE BED
                // A lake entry's coordinate is a point ON the water, and
                // teleportTo puts you on the ground under wherever it is
                // handed -- which for a lake is the bed. So the arrival
                // walks out to dry land first, exactly as /locate <fish>
                // does, and the reach is this lake's own size: the default
                // 400 m never leaves a reservoir four kilometres wide.
                const float sh = maxf(1.0f, world_.terrain.dem().shrink());
                shore = standNear(p->x, p->z, 2.0f, &sx, &sz,
                                  p->radiusM / sh * 1.6f + 60.0f);
                if (!shore) { sx = p->x; sz = p->z; }
            }
            teleportTo(sx, sz);
            // Set down beside a lake facing away from it is not being taken
            // to the lake.
            if (shore) lookAt(Vec3(p->x, pos_.y, p->z));
            char buf[220];
            if (p->lake)
                std::snprintf(buf, sizeof(buf),
                              "%s -- a lake %.1f km across at %.0f m above sea level%s",
                              p->name.c_str(), p->radiusM * 2.0f / 1000.0f, p->m,
                              shore ? ", you are on its shore" : "");
            else
                std::snprintf(buf, sizeof(buf), "%s -- a summit at %.0f m above sea level",
                              p->name.c_str(), p->m);
            return std::string(buf);
        }
        // THE TROPICS (2026-10-01) is a join block with no Biome of its own:
        // /tp tropics lands where the [G] menu's "tropics" does.
        if ((arg == "tropics" || arg == "tropic" || arg == "hawaii" || arg == "kualoa" || arg == "oahu") &&
            world_.terrain.hasTropicsMap() && measuredHop()) {
            respawnToBiome(int(kWoodTropics));
            return std::string("tropics -- Kualoa, windward Oahu, Hawaii");
        }
        for (const BiomeName &bn : biomeNames()) {
            if (arg != bn.name && arg != bn.alias) continue;
            // -- A PINNED WORLD STILL HAS THE WOOD IT IS PINNED TO -------
            //
            // (user 2026-09-18: "make sure /locate birch still works
            // teleporting".)
            //
            // THE REFUSAL WAS RIGHT FOR THE OTHER TWO AND WRONG FOR THIS
            // ONE, and the difference is which wood was asked for. --birch
            // pins the world to birch, so "walk to the pine" genuinely has
            // nowhere to go and saying so is the honest answer. "Walk to
            // the birch" is then a request for a wood that is under your
            // feet and everywhere else as well -- refusing it is refusing
            // to do something trivially possible, and it is what --acadia
            // would have broken: that world is pinned to birch as its
            // ORDINARY state rather than as a debugging flag, and the
            // player has ten kilometres of island to be taken across.
            // THE MEASURED FOREST'S TWO WOODS: /locate birch or /locate
            // pine goes to the nearest point well inside that wood.
            if (world_.terrain.forced && world_.terrain.hasBirchMap() &&
                (bn.biome == Biome::Birch || bn.biome == Biome::Pine)) {
                float tx = pos_.x, tz = pos_.z;
                bool found = false;
                if (bn.biome == Biome::Birch) {
                    found = world_.terrain.nearestBirch(pos_.x, pos_.z, &tx, &tz);
                } else {
                    for (int r = 60; r <= 3000 && !found; r += 60)
                        for (int a = 0; a < 16 && !found; ++a) {
                            const float px = pos_.x + float(r) * std::cos(float(a) * 0.3927f);
                            const float pz = pos_.z + float(r) * std::sin(float(a) * 0.3927f);
                            if (world_.terrain.birchMix(px, pz) < 0.1f && !wetColumnAt(px, pz)) {
                                tx = px; tz = pz; found = true;
                            }
                        }
                }
                if (!found) return std::string("no ") + bn.name + " wood found in this world";
                const float was[2] = {pos_.x, pos_.z};
                teleportTo(tx, tz, /*dryLand=*/true);
                char buf[160];
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f, %.0f m away", bn.name, pos_.x, pos_.z,
                              std::hypot(pos_.x - was[0], pos_.z - was[1]));
                return std::string(buf);
            }
            if (world_.terrain.forced && world_.terrain.biome != bn.biome) {
                // -- AND THE REPLY HAS TO NAME A FLAG THAT EXISTS --------
                //
                // (user 2026-09-18: "/locate birch does not work. make it
                // work.")
                //
                // THE DEFAULT WORLD IS PINNED AND NOBODY TYPED A FLAG TO
                // PIN IT. `pineOnly` is TRUE by default -- "pine is the
                // whole world now", 2026-09-17 -- so the old reply told the
                // player to "restart without it" when there was no `it` on
                // their command line to remove. Correct about the world and
                // useless as an instruction, which is indistinguishable
                // from the command being broken.
                //
                // WHAT ACTUALLY PUTS THAT WOOD IN REACH is one of three
                // flags, and the right one depends on what was asked for,
                // so the reply names them rather than describing the state.
                std::string m = std::string("no ") + bn.name + " in this world -- it is " +
                                world_.terrain.woodName(pos_.x, pos_.z) +
                                " everywhere. restart with --all-woods for the three "
                                "bands, or --" + bn.name + " for a world of it";
                // The birch has a whole island of its own now.
                if (bn.biome == Biome::Birch) m += ", or --acadia";
                return m;
            }
            // -- A PINNED WORLD GOES TO A STAND, NOT TO A BAND -----------
            //
            // (user 2026-09-18: "/locate birch does not work. make it
            // work.")
            //
            // See nearestStand. The band centre is a real coordinate and in
            // a pinned world it is a meaningless one -- every x is birch,
            // so the jump lands in a wood identical to the one it left and
            // the command reads as doing nothing. This takes the player to
            // where the trees are THICK, at least kStandMinM away so the
            // arrival is somewhere else, and says how far it was.
            float tx = pos_.x, tz = pos_.z;
            if (!world_.terrain.forced) nearestPieceOf(bn.biome, &tx, &tz);
            bool stand = false;
            if (world_.terrain.forced) stand = nearestStand(&tx, &tz);
            // -- AND IT HAS TO LAND ON THE DATA --------------------------
            //
            // A band repeats every 2400 m and a DEM window is finite --
            // Acadia is 10 km -- so the nearest band centre can sit outside
            // it, where heightM holds the border sample and the ground is
            // flat for ever. That is a legal teleport onto a featureless
            // plain, and from inside the game it looks exactly like the
            // terrain failing to load.
            //
            // 200 m of margin so the arrival still has a view disc of real
            // ground around it rather than a horizon of held edge.
            // (nearestStand already clamps its own candidates.)
            if (world_.terrain.usingDem() && !stand) {
                const float half = maxf(0.0f, 0.5f * world_.terrain.dem().spanX() - 200.0f);
                const float halfZ = maxf(0.0f, 0.5f * world_.terrain.dem().spanZ() - 200.0f);
                const float ox = world_.terrain.dem().originX();
                tx = clampf(tx, ox - half, ox + half);
                tz = clampf(tz, -halfZ, halfZ);
            }
            const float was[2] = {pos_.x, pos_.z};
            teleportTo(tx, tz);
            char buf[200];
            // THE REPLY SAYS HOW FAR IT WENT, and that is not decoration:
            // in a world that is one wood from edge to edge, the distance
            // is the only part of the answer the player cannot see out of
            // the window.
            const float moved = std::hypot(pos_.x - was[0], pos_.z - was[1]);
            if (world_.terrain.forced)
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f, %.0f m away%s",
                              bn.name, pos_.x, pos_.z, moved,
                              stand ? " (the thickest stand near you)"
                                    : " (the whole world is this wood)");
            else
                std::snprintf(buf, sizeof(buf), "%s forest -- %.0f, %.0f", bn.name, tx,
                              pos_.z);
            return std::string(buf);
        }
        // ---- ...AND THE LIFE ------------------------------------------
        for (const LifeName &ln : lifeNames())
            if (arg == ln.name || arg == ln.alias) return locateLife(ln);
        return locateMenu("nothing called '" + arg + "'.");
    }
    if (verb == "vram") {   // the video-memory census, in full into game.log -- see vramCensus
        return vramCensus(true);
    }
    if (verb == "where") {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%.0f, %.0f, %.0f -- the %s wood", pos_.x, pos_.y,
                      pos_.z,
                      world_.terrain.woodName(pos_.x, pos_.z));
        return std::string(buf);
    }
    if (verb == "help") {
        std::string maps;
        for (const World::LevelMap &m : world_.levelMaps())
            maps += (maps.empty() ? "" : ", ") + m.name;
        return std::string("/tp x z  or  /tp x y z   goes to those coordinates\n"
                           "/tp <place|biome|water>   /where   "
                           "ENTER runs and closes   ESC cancels\n") +
               (maps.empty() ? std::string()
                             : "/tp <map> walks you into the arcade: " + maps + "\n") +
               "/tp <animal> takes you to the nearest one:\n" + lifeList("  ", 7) +
               // The crop is found the same way and is not an animal --
               // see lifeList's own note on why it is listed apart.
               "\n/tp <fruit> takes you to the nearest one hanging:\n" +
               lifeList("  ", 7, true);
    }
    return std::string("unknown command '" + verb + "' -- try /help");
}

}  // namespace v2
