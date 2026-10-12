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

#include <sstream>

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

    // /world <layer> [layer ...] -- [L]'s WORLD box switches flipped, typed (trees, shrubs, boulders,
    // flowers, grass, water, and the LIFE box's life): a headless run drives it with --cmd-at, which
    // keeps one command -- hence several layers to a line. Not saved.
    if (verb == "world") {
        std::string said, name;
        std::istringstream in(arg);
        while (in >> name) {
            bool *sw = name == "trees" ? &opt_.showTrees : name == "shrubs" ? &opt_.showShrubs : name == "boulders" ? &opt_.showBoulders
                     : name == "flowers" ? &opt_.showFlowers : name == "grass" ? &opt_.showGrass : name == "water" ? &opt_.showWater
                     : name == "life" ? &opt_.lifeOn : name == "mushrooms" ? &opt_.showMushrooms : nullptr;
            if (!sw) return "world: trees, shrubs, boulders, flowers, mushrooms, grass, water or life";
            *sw = !*sw;
            said += (said.empty() ? "" : ", ") + name + (*sw ? " on" : " off");
        }
        return said.empty() ? std::string("world: trees, shrubs, boulders, flowers, grass, water or life") : said;
    }

    // /mushregrow -- the mushrooms regrown from the grower on the next frame, as a live reload of a new grower does
    // (TreeStream::update, kMushGenRev): the test that the regrown ones keep their colours (2026-10-12)
    if (verb == "mushregrow") {
        _putenv_s("V2_MUSH_BUILT_REV", "0");
        return "mushregrow: the mushrooms regrow on the next frame";
    }

    // /wind -- what NVIDIA Flow says the air is doing here (world/world_wind.h)
    if (verb == "wind") {
        char windLine[256];
        windField().describe(pos_, windLine, int(sizeof windLine));
        std::printf("%s\n", windLine);
        std::fflush(stdout);
        return windLine;
    }

#if V2_LIVE
    // /restart -- Ctrl+F8, typed: rebuild, then back here (see liveRestart)
    if (verb == "restart") {
        liveRestart();
        return "restarting -- back here after the rebuild";
    }
    // (/remesh and /reloadterrain went with the terrain, 2026-10-09)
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
    // THE BODY'S CLIPS ON ASK (user 2026-10-12: "add all of those animations to the player model"): "/anim <name>"
    // plays one whole-body while he stands still (moving ends it -- see PlayerBody::emote), "/anim stop" ends it,
    // "/anim" lists them (a * plays once). Seen in F5.
    if (verb == "anim") {
        if (arg.empty()) return "anim: " + playerBody_.clipNames();
        if (!playerBody_.emote(arg.c_str())) return "anim: no clip \"" + arg + "\" -- /anim lists them";
        return arg == "stop" ? std::string("anim: stopped") : "anim: " + arg + (view_ == 0 ? " (F5 to see it)" : "");
    }
    if (verb == "view") {   // F5's view, by number (a test can drive it with --cmd-at): 0 first person, 1 behind, 2 front
        view_ = arg.empty() ? (view_ + 1) % 3 : ((std::atoi(arg.c_str()) % 3) + 3) % 3;
        static const char *kViews[3] = {"first person", "third person (behind)", "third person (front)"};
        return std::string("view: ") + kViews[view_];
    }
    // A TEST'S KILL (2026-10-12, for the meat pieces -- World::spawnCorpsePiece): "/kill <name>" drops a certain arrow
    // onto the nearest live one of a /tp name, through arrowKill as a shot would, and says what it left
    // A TEST'S ROUND (2026-10-12, user: "the bullets are not taking chunks out of the environment like it was done in
    // v1.6"): "/shoot [hunt]" -- one round down the look from the eye, no gun, no ammo; with --swing-log the impact
    // and what arrowChip made of it are printed
    if (verb == "shoot") {
        const bool hunt = arg == "hunt";
        const int r = bullets_.launch(pos_ + forward() * 0.3f, forward(), hunt ? 2 * kBulletChipVox : kBulletChipVox,
                                      hunt ? kMuzzleHunt : kMuzzleRifle);
        return r >= 0 ? std::string("shoot: a round away") : std::string("shoot: no round free");
    }
    if (verb == "kill") {
        for (const LifeName &ln : lifeNames()) {
            if (arg != ln.name && !(ln.alias[0] && arg == ln.alias)) continue;
            Vec3 at{0, 0, 0};
            if (!nearestLife(ln.life, &at)) return std::string("no ") + ln.name + " alive near you";
            const int meat0 = world_.meatLoose();
            int r = -1;
            for (int shot = 0; shot < 12 && r != -2; ++shot)   // (a deer takes more than one)
                r = arrowKill(at + Vec3(0.0f, 2.5f, 0.0f), at - Vec3(0.0f, 0.3f, 0.0f), /*certain=*/true);
            char buf[200];
            std::snprintf(buf, sizeof buf, "%s at (%.1f, %.1f, %.1f): %s -- %d meat piece(s) loose", ln.name,
                          double(at.x), double(at.y), double(at.z), r == -2 ? "killed" : r >= 0 ? "wounded" : "missed",
                          world_.meatLoose() - meat0);
            // ...and stands you three metres off it, inside the pieces' reach, to see them taken
            char tp[64];
            std::snprintf(tp, sizeof tp, "/tp %.1f %.1f", double(at.x + 3.0f), double(at.z));
            runCommand(tp);
            return std::string(buf);
        }
        return "kill what?  " + arg;
    }
    // THE AXE ON EVERY TREE NEARBY (2026-10-12, user: "the axe is not working consistently on every tree"): each
    // streamed trunk within 30 m, up to 60 -- you stood 1.2 m off it facing its middle at chest height, one swing, one
    // carve -- and a line for every tree it fails on: what the trunk was, what the swing struck, what the carve said
    if (verb == "axetest") {
        if (!clip_.ok) return "axetest: the streamed map only";
        std::vector<Solid> trunks;
        trees_.trunksNear(clip_.originX + player_.pos.x, clip_.originZ + player_.pos.z, 30.0f, clip_.originX,
                          clip_.originZ, clip_.datumY, &trunks);
        const Vec3 home = player_.pos;
        int n = 0, notTree = 0, missed = 0, notTrunk = 0, noCarve = 0, ok = 0;
        for (const Solid &t : trunks) {
            if (n >= 60) break;
            ++n;
            const bool fellable = t.ownerChunk == World::kStreamTreeOwner;
            if (!fellable) {
                ++notTree;
                std::printf("  axetest  tree %2d at (%.1f, %.1f) r %.2f top %.1f: NOT A TREE TO THE AXE (no handle)\n", n,
                            double(t.cx), double(t.cz), double(t.hx), double(t.top));
                continue;
            }
            float ax = home.x - t.cx, az = home.z - t.cz;
            const float al = sqrtf(ax * ax + az * az);
            if (al < 1e-3f) ax = 1.0f, az = 0.0f;
            else ax /= al, az /= al;
            const float stand = t.hx + 1.2f;
            player_.placeOnGround(walkWorld(), t.cx + ax * stand, t.cz + az * stand);
            pos_ = player_.eyePosition() - Vec3(0.0f, 0.3f, 0.0f);   // chest height
            const float dx = t.cx - pos_.x, dz = t.cz - pos_.z;
            yaw_ = std::atan2(dx, -dz) * 57.2957795f;
            // aimed at the trunk's middle, as a player looks down at a sapling (no higher than the chest)
            const float base = player_.pos.y, aimY = std::min(pos_.y, 0.5f * (base + t.top));
            pitch_ = std::atan2(aimY - pos_.y, std::sqrt(dx * dx + dz * dz)) * 57.2957795f;
            const Swing sw = swingRay(walkWorld(), pos_, forward());
            if (!sw.hit) {
                ++missed;
                std::printf("  axetest  tree %2d model %d r %.2f: MISSED (nothing in reach)\n", n, int(t.modelIndex), double(t.hx));
                continue;
            }
            if (sw.kind != Swing::Trunk) {
                ++notTrunk;
                std::printf("  axetest  tree %2d model %d r %.2f: struck kind %d at %.2f m, not the trunk\n", n,
                            int(t.modelIndex), double(t.hx), int(sw.kind), double(sw.dist));
                continue;
            }
            std::vector<uint8_t> vol;
            int vn = 0;
            Vec3 at{0, 0, 0};
            float yawS = 0.0f;
            if (!world_.carveModel(sw.solid, sw.eye, sw.dir, sw.reach, kDigRadiusVox, &vol, &vn, &at, &yawS)) {
                ++noCarve;
                std::printf("  axetest  tree %2d model %d r %.2f dist %.2f: struck the trunk, CARVED NOTHING\n", n,
                            int(t.modelIndex), double(t.hx), double(sw.dist));
                continue;
            }
            ++ok;
        }
        player_.placeOnGround(walkWorld(), home.x, home.z);
        char buf[200];
        std::snprintf(buf, sizeof buf, "axetest: %d trees -- %d cut, %d not a tree, %d missed, %d struck other, %d no carve",
                      n, ok, notTree, missed, notTrunk, noCarve);
        std::printf("v2: %s\n", buf);
        std::fflush(stdout);
        return buf;
    }
    if (verb == "pause") {   // the ESC menu, as [ESC] toggles it (a test can drive it with --cmd-at)
        setRoomOpen(!pauseOpen_);
        return pauseOpen_ ? std::string("esc menu open") : std::string("esc menu closed");
    }
    if (verb == "craft") {   // the crafting grid, as [E] toggles it (a test can drive it with --cmd-at)
        setCraftOpen(!craftOpen_);
        return craftOpen_ ? std::string("crafting grid open") : std::string("crafting grid closed");
    }
    // THE VOXEL MEMORY, by hand (a developer's -- and a test's, with --cmd-at): "/vox <kind> <n>" adds n voxels
    // of a kind (wood leaves stone dirt sand snow plant); "/vox" lists what there is
    if (verb == "vox") {
        std::istringstream in(arg);
        std::string name;
        long long n = 0;
        if (in >> name >> n) {
            for (int k = 0; k < kVoxKinds; ++k)
                if (name == voxKindName(k)) {
                    if (n > 0) world_.giveVox(k, uint64_t(n));
                    return name + " " + std::to_string(world_.voxMem(k));
                }
            return "vox: wood, leaves, stone, dirt, sand, snow or plant";
        }
        std::string said;
        for (int k = 0; k < kVoxKinds; ++k)
            said += std::string(said.empty() ? "" : ", ") + voxKindName(k) + " " + std::to_string(world_.voxMem(k));
        return said;
    }
    // ...and "/craftmake [next|prev]": ENTER on the crafting showcase, or the wheel's step (the test's hand)
    if (verb == "craftmake") {
        if (!craftOpen_) return "craftmake: open the crafting showcase first (/craft)";
        if (arg == "next" || arg == "prev") {
            cycleCraftItem(arg == "next" ? 1 : -1);
            return "showing item " + std::to_string(craftItem_);
        }
        return craftMake() ? std::string("craftmake: made it -- it flies into you")   // (see gCraftAbsorb)
                           : std::string("craftmake: refused (not enough bits -- the red flash -- or already owned)");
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
