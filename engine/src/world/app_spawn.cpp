// ---------------------------------------------------------------------------
// app_spawn.cpp -- the BODIES of the ForestApp methods declared in world/app_spawn.inl.
//
// The class is still declared in platform/app.h with world/app_spawn.inl included inside
// it, exactly as before; only the long method bodies moved here, so an edit to
// one of them recompiles this file and nothing else (tools/outline.py did the
// move, 2026-10-04). Declarations, comments and default arguments stayed in
// the .inl -- read that first.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <filesystem>   // the saves' swap
#include <fstream>
#include <cctype>   // (homeKeyOf)
#include "world/mapstream.h"

namespace v2 {

float ForestApp::forestGain() const {
    const VoxelTerrain &t = world_.terrain;
    const float x = pos_.x, z = pos_.z;
    // THE STREAMED GROUND has no band, no stand field and no biome mixes (the facade
    // answers 0): its woods are the lidar crowns counted round the player -- streamWoods_
    // ...AND NO BIRDSONG IN ITS DESERT (user 2026-10-24: "remove the song birds ... from the desert in the east"): its
    // cacti and palo verde count as crowns there
    if (clip_.ok) return trees_.desertAt(float(double(x) + clip_.originX), float(double(z) + clip_.originZ)) ? 0.0f : streamWoods_;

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

float ForestApp::waterWithin(float x, float z, float maxM) const {
    const VoxelTerrain &t = world_.terrain;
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

bool campfireLit(double wx, double wz);               // (ui/app_room.cpp -- the log lit by the flint, kLogCatchOneIn)
void campfireSetLit(double wx, double wz, bool on);

// THE SPAWN SEARCH WENT WITH THE TERRAIN (2026-10-09): it read the DEM, the
// cover and the shore to choose a spot. With no ground the player starts where
// the camera is asked to (--cam-x/--cam-z), in the air -- see kSpawnAirM.
void ForestApp::chooseSpawn() {}

void ForestApp::nudgeOutOfSolids() {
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
            if (hasVol(s)) {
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

bool ForestApp::pickRandomSpawn() {
    if (!clip_.ok) return false;
    std::string tp = opt_.clipDem;
    if (tp.size() > 6 && tp.compare(tp.size() - 6, 6, ".vbdem") == 0) tp.replace(tp.size() - 6, 6, ".vbtrees");
    FILE *f = std::fopen(tp.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    if (std::fread(magic, 8, 1, f) != 1 || std::memcmp(magic, "VBTREE1", 7) != 0 || std::fread(&n, 4, 1, f) != 1 || n <= 0) {
        std::fclose(f);
        return false;
    }
    // the trees' file is in the DEM's sample grid: world = file - (w - 1) / 2 (see app_load)
    const double ox = -0.5 * (double(clip_.demTiles().w0) - 1.0), oz = -0.5 * (double(clip_.demTiles().h0) - 1.0);
    uint64_t seed = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0x9E3779B97F4A7C15ull;
    auto next = [&]() {   // splitmix64
        seed += 0x9E3779B97F4A7C15ull;
        uint64_t z = seed;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    };
    auto unit = [&]() { return double(next() >> 11) * (1.0 / 9007199254740992.0); };
    bool found = false;
    for (int tries = 0; tries < 400 && !found; ++tries) {
        const int32_t idx = int32_t(next() % uint64_t(n));
        float rec[4] = {};
        if (_fseeki64(f, 12 + int64_t(idx) * 16, SEEK_SET) != 0 || std::fread(rec, 16, 1, f) != 1) continue;
        const double ang = unit() * 6.283185307179586, r = 2.5 + 3.5 * unit();
        const double wx = double(rec[0]) + ox + std::cos(ang) * r, wz = double(rec[1]) + oz + std::sin(ang) * r;
        const DemTiles::View v = clip_.demTilesForMesh()->view(0, wx - 3.0, wz - 3.0, wx + 3.0, wz + 3.0);
        if (v.w <= 0 || (v.cover(wx, wz) >> 4) == 5) continue;   // the lake
        const float h0 = v.heightM(wx, wz);
        float worst = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const double a = k * 1.5707963267948966;
            worst = std::max(worst, std::fabs(v.heightM(wx + 2.0 * std::cos(a), wz + 2.0 * std::sin(a)) - h0));
        }
        if (worst > 1.15f) continue;   // ~30 degrees over 2 m
        opt_.camX = float(wx - clip_.originX);
        opt_.camZ = float(wz - clip_.originZ);
        opt_.yaw = float(unit() * 360.0 - 180.0);
        std::printf("  spawn    random: %.0f, %.0f (beside lidar tree %d of %d, %d tries)\n", wx, wz, idx, n, tries + 1);
        found = true;
    }
    std::fclose(f);
    return found;
}

// DEEP IN THE WOOD ROUND THE LAKE (user 2026-10-13: "spawn the player at a random location around the lake on land"
// -> "dont spawn the player on the shore of the lake. spawn the player deeper in the forest"): beside a lidar tree
// picked at random from the .vbtrees -- as pickRandomSpawn, 2.5-6 m off its trunk on ground no steeper than ~30
// degrees, so always in the scanned wood, and a random record lands in the dense wood most often, being where most
// records are -- but only one kForestInLo..kForestInHi metres from the lake's edge, measured toward the map's centre
// (world 0, 0, in the lake) in kStepM steps: off the shore, still round the lake. Faces anywhere. False if none.
bool ForestApp::pickForestSpawn() {
    if (!clip_.ok) return false;
    auto *dt = clip_.demTilesForMesh();
    if (!dt) return false;
    std::string tp = opt_.clipDem;
    if (tp.size() > 6 && tp.compare(tp.size() - 6, 6, ".vbdem") == 0) tp.replace(tp.size() - 6, 6, ".vbtrees");
    // ...A STREAMED MAP HAS NO WHOLE .vbtrees (user 2026-10-29: "the teleport icon from the esc menu doesnt work" -- on
    // Trinity Lake the compass found no file and did nothing): its 5 km squares are the same VBTREE1 files, so a few
    // of them, picked at random by their trees (mapserve's .idx), each fetched if the cache has not got it yet
    std::vector<std::string> files;
    std::error_code fec;
    if (std::filesystem::exists(tp, fec)) {
        files.push_back(tp);
    } else {
        std::ifstream idx(tp + ".idx");
        std::string magic, word;
        int sectM = 0, densest = 0, i = 0, j = 0, cnt = 0;
        std::vector<std::pair<std::string, int>> squares;
        int64_t all = 0;
        if (idx && std::getline(idx, magic) && magic == "VBSECT1" && (idx >> word >> sectM >> word >> densest))
            while (idx >> i >> j >> cnt)
                if (cnt > 0) squares.push_back({tp + ".sec/" + std::to_string(i) + "_" + std::to_string(j) + ".vbtrees", cnt}), all += cnt;
        uint64_t pick = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) * 0x9E3779B97F4A7C15ull;
        for (int k = 0; k < 4 && all > 0; ++k) {
            pick = pick * 6364136223846793005ull + 1442695040888963407ull;
            int64_t at = int64_t((pick >> 17) % uint64_t(all));
            for (const auto &q : squares)
                if ((at -= q.second) < 0) {
                    files.push_back(q.first);
                    break;
                }
        }
    }
    for (const std::string &path : files) {
        std::string e;
        if (path != tp && !mapstream::onDemand(path, &e)) {
            std::printf("  spawn    the wood's square %s -- %s\n", path.c_str(), e.c_str());
            continue;
        }
        if (pickForestSpawnIn(path)) return true;
    }
    std::printf("  spawn    no spot in the wood round the lake -- the usual spawn\n");
    return false;
}

// ...ONE FILE OF TREES' RECORDS (the whole map's, or one of a streamed map's squares)
bool ForestApp::pickForestSpawnIn(const std::string &tp) {
    auto *dt = clip_.demTilesForMesh();
    FILE *f = std::fopen(tp.c_str(), "rb");
    if (!f) return false;
    char magic[8] = {};
    int32_t n = 0;
    if (std::fread(magic, 8, 1, f) != 1 || std::memcmp(magic, "VBTREE1", 7) != 0 || std::fread(&n, 4, 1, f) != 1 || n <= 0) {
        std::fclose(f);
        return false;
    }
    constexpr double kForestInLo = 400.0, kForestInHi = 3000.0, kStepM = 25.0;
    const bool lake = place().lake;   // (a place with no lake in its middle: any stand -- world/place.h)
    // the trees' file is in the DEM's sample grid: world = file - (w - 1) / 2 (see app_load)
    const double ox = -0.5 * (double(clip_.demTiles().w0) - 1.0), oz = -0.5 * (double(clip_.demTiles().h0) - 1.0);
    uint64_t seed = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0xF0E57u;
    auto next = [&]() {   // splitmix64
        seed += 0x9E3779B97F4A7C15ull;
        uint64_t z = seed;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    };
    auto unit = [&]() { return double(next() >> 11) * (1.0 / 9007199254740992.0); };
    const auto lakeAt = [&](double x, double z) {
        const DemTiles::View v = dt->view(0, x - 3.0, z - 3.0, x + 3.0, z + 3.0);
        return v.w > 0 && (v.cover(x, z) >> 4) == 5;
    };
    bool found = false;
    for (int tries = 0; tries < 2000 && !found; ++tries) {
        const int32_t idx = int32_t(next() % uint64_t(n));
        float rec[4] = {};
        if (_fseeki64(f, 12 + int64_t(idx) * 16, SEEK_SET) != 0 || std::fread(rec, 16, 1, f) != 1) continue;
        const double ang = unit() * 6.283185307179586, r = 2.5 + 3.5 * unit();
        const double wx = double(rec[0]) + ox + std::cos(ang) * r, wz = double(rec[1]) + oz + std::sin(ang) * r;
        // HOW FAR IN FROM THE LAKE: toward the centre until the lake's cover
        const double len = std::sqrt(wx * wx + wz * wz);
        if (len < 1.0) continue;
        double in = lake ? -1.0 : kForestInLo;
        for (double d = 0.0; lake && d <= kForestInHi; d += kStepM)
            if (lakeAt(wx - wx / len * d, wz - wz / len * d)) {
                in = d;
                break;
            }
        if (in < kForestInLo) continue;   // on the shore (or in the lake), or past kForestInHi from it
        // ...AND IN A STAND, NOT BY A LONE TREE (user, same day, after a spawn on an open granite slope): the file's
        // crowns are kept by 256 m region, so the records round this one in the file are the trees round it on the
        // ground -- kForestMinTrees of them within kForestNearM, ~75 crowns a hectare, or it is not "the forest"
        {
            constexpr int kWin = 256, kForestMinTrees = 15;
            constexpr double kForestNearM = 25.0;
            const int32_t a0 = std::max(0, idx - kWin), a1 = std::min(n, idx + kWin);
            std::vector<float> blk(size_t(a1 - a0) * 4);
            if (_fseeki64(f, 12 + int64_t(a0) * 16, SEEK_SET) != 0 || std::fread(blk.data(), 16, size_t(a1 - a0), f) != size_t(a1 - a0))
                continue;
            int crowns = 0;
            for (int32_t k = 0; k < a1 - a0; ++k) {
                const double tx = double(blk[size_t(k) * 4]) + ox - wx, tz = double(blk[size_t(k) * 4 + 1]) + oz - wz;
                crowns += tx * tx + tz * tz < kForestNearM * kForestNearM;
            }
            if (crowns < kForestMinTrees) continue;
        }
        const DemTiles::View v = dt->view(0, wx - 3.0, wz - 3.0, wx + 3.0, wz + 3.0);
        if (v.w <= 0) continue;
        const float h0 = v.heightM(wx, wz);
        float worst = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const double a = k * 1.5707963267948966;
            worst = std::max(worst, std::fabs(v.heightM(wx + 2.0 * std::cos(a), wz + 2.0 * std::sin(a)) - h0));
        }
        if (worst > 1.15f) continue;   // ~30 degrees over 2 m
        opt_.camX = float(wx - clip_.originX);
        opt_.camZ = float(wz - clip_.originZ);
        opt_.yaw = float(unit() * 360.0 - 180.0);
        std::printf("  spawn    in the wood round the lake: %.0f, %.0f (beside lidar tree %d of %d, %.0f m in from the lake, %d tries)\n",
                    wx, wz, idx, n, in, tries + 1);
        found = true;
    }
    std::fclose(f);
    return found;
}

// THE FIRST SESSION'S SPAWN (user 2026-10-13: "have the person spawn at 541 1030 1203 facing north west. this is the
// default spawn point on the very first session of the player. from then on, if the player dies for example, its a
// random spawnpoint"): the coords readout's local 541, 1203 under the origin that session ended on, world (-8192,
// 12288) -- world x -7651, z 13491 (the eye at local 1030 m; the feet go on the ground there). North is -z (yaw 0),
// so north-west is yaw -45. Used when there is no last position for this map (resumeLastPos); a death rolls
// pickForestSpawn.
// ...A RANDOM SPOT AROUND IT (user, minutes later: "actually spawn the player in a random location around 541 1030
// 1203 coords"): within kFirstSpawnR of it, on dry ground no steeper than ~30 degrees over 2 m (pickRandomSpawn's
// test), facing north-west -- the first session's spawn AND every respawn (app_actions); later launches resume.
// ...NOW HOME (user 2026-10-20, see kHomeWorldX in app_spawn.inl): the first session lands ON it, facing south-west;
// a respawn is still a random spot within kFirstSpawnR, now round home. (Was world -7651, 13491, yaw -45.)
// ...THEN HOME 2 (user 2026-10-20: "make the player spawn default at home 2"): kHome2WorldX, facing south; a respawn
// rolls round it. /home itself still goes to home 1.
// ...A PLACE'S OWN HOME (world/place.h: the Elk Mountains' is by Maroon Lake, facing the Bells) when it has one.
// ...AND A HOME YOU SET (/sethome, user 2026-10-30) over both: exactly there, every time
bool ForestApp::pickFirstSpawn(bool exact) {
    const SetHome mine = setHome();
    if (mine.on) exact = true;
    // (...AT ITS HEIGHT, a launch's: a home set up in a cabin is stood on its floor -- houseResume reads resumeY_)
    if (mine.on && mine.hasY) resumeY_ = mine.y, resumeHasY_ = true, resumeFly_ = false;   // (read at launch only)
    const double kFirstSpawnX = mine.on ? mine.x : place().home ? place().homeX : kHome2WorldX;
    const double kFirstSpawnZ = mine.on ? mine.z : place().home ? place().homeZ : kHome2WorldZ, kFirstSpawnR = 250.0;
    const float kFirstSpawnYaw = mine.on ? mine.yaw : place().home ? place().homeYaw : kHome2Yaw;
    if (!clip_.ok) return false;
    auto *dt = clip_.demTilesForMesh();
    if (!dt) return false;
    uint64_t seed = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0x541C0DEu;
    auto unit = [&]() {   // splitmix64
        seed += 0x9E3779B97F4A7C15ull;
        uint64_t z = seed;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return double((z ^ (z >> 31)) >> 11) * (1.0 / 9007199254740992.0);
    };
    double wx = kFirstSpawnX, wz = kFirstSpawnZ;
    for (int tries = 0; tries < (exact ? 0 : 200); ++tries) {
        const double a = unit() * 6.283185307179586, r = kFirstSpawnR * std::sqrt(unit());   // (uniform over the disc)
        const double x = kFirstSpawnX + std::cos(a) * r, z = kFirstSpawnZ + std::sin(a) * r;
        const DemTiles::View v = dt->view(0, x - 3.0, z - 3.0, x + 3.0, z + 3.0);
        if (v.w <= 0 || (v.cover(x, z) >> 4) == 5) continue;   // the lake
        const float h0 = v.heightM(x, z);
        float worst = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const double b = k * 1.5707963267948966;
            worst = std::max(worst, std::fabs(v.heightM(x + 2.0 * std::cos(b), z + 2.0 * std::sin(b)) - h0));
        }
        if (worst > 1.15f) continue;
        wx = x, wz = z;
        break;
    }
    opt_.camX = float(wx - clip_.originX);
    opt_.camZ = float(wz - clip_.originZ);
    opt_.yaw = kFirstSpawnYaw;
    opt_.pitch = 0.0f;
    std::printf("  spawn    near %s's %shome: %.0f, %.0f (%.0f m from it) facing %.0f\n", place().name.c_str(),
                mine.on ? "SET " : "", wx, wz, std::hypot(wx - kFirstSpawnX, wz - kFirstSpawnZ), double(kFirstSpawnYaw));
    return true;
}

// /sethome's file: one line a map -- "<place> <world x> <world z> <yaw>" -- the other maps' lines kept
static std::string setHomeFile() {
    if (v2::gLicenseNewCustomer) return std::string();
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-home-dev.txt" : std::string();
}

ForestApp::SetHome ForestApp::setHome() const {
    SetHome h;
    if (opt_.playerBuild) return h;   // (the players' build has no /sethome, and reads none)
    const std::string path = setHomeFile();
    FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb");
    if (!f) return h;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        char name[128];
        double x = 0.0, z = 0.0;
        float yaw = 0.0f, y = 0.0f;
        double datum = kLegacyTahoeDatumAsl;   // (the datum the feet's y stood on -- see loadHouses; none: tahoe80N..Q's)
        const int got = std::sscanf(line, "%127s %lf %lf %f %f %lf", name, &x, &z, &yaw, &y, &datum);   // (the feet's y since 10-30)
        if (got >= 5 && clip_.ok) y += float(datum - double(clip_.demTiles().datum));
        if (got >= 4 && place().name == name) h.on = true, h.x = x, h.z = z, h.yaw = yaw, h.hasY = got >= 5, h.y = y;
    }
    std::fclose(f);
    return h;
}

std::string ForestApp::saveSetHome() {
    if (opt_.playerBuild) return "unknown command: sethome";
    if (!clip_.ok || world_.staged() || world_.levelOn()) return "sethome: only out in the world";
    const std::string path = setHomeFile();
    if (path.empty()) return "sethome: no LOCALAPPDATA to save it in";
    const double wx = double(player_.pos.x) + clip_.originX, wz = double(player_.pos.z) + clip_.originZ;
    std::string keep;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {   // every other map's line
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            char name[128] = {};
            if (std::sscanf(line, "%127s", name) == 1 && place().name != name) keep += line;
        }
        std::fclose(f);
    }
    char mine[192];
    std::snprintf(mine, sizeof mine, "%s %.2f %.2f %.1f %.2f %.3f\n", place().name.c_str(), wx, wz, double(yaw_),
                  double(player_.pos.y), double(clip_.demTiles().datum));   // (the feet's height too: a home up in a cabin --
                                                                            //  houseResume; and the datum it stands on)
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs((keep + mine).c_str(), f);
        std::fclose(f);
    } else {
        return "sethome: could not write " + path;
    }
    char reply[160];
    std::snprintf(reply, sizeof reply, "home set: %.0f %.0f %.0f facing %.0f -- your spawn on %s from now on",
                  double(player_.pos.x), double(player_.pos.y), double(player_.pos.z), double(yaw_), place().name.c_str());
    return reply;
}

// MORE THAN ONE HOME (user 2026-11-30: "can you let me set multiple homes. for example I could say /home 2. I set the home
// with /sethome 2"): a line a home in %LOCALAPPDATA%\voxelbit-homes-dev.txt -- "<map> <n> <world x> <world z> <yaw> <feet y>".
// /sethome N keeps this map's home N (here, the way you face); /home N goes there. /sethome and /home alone are as they were
static std::string homesFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-homes-dev.txt" : std::string();
}
// ...BY NAME TOO (user 2026-12-01: "let me type /sethome canoe for example, not just a number"): a home's key is a word --
// "2", "canoe", "big lake" (spaces become _) -- letters, digits, _ and -, at most 40; a number is a name like any other, so
// every home already in the file still answers to its number. "" is no key
static std::string homeKeyOf(std::string a) {
    while (!a.empty() && a.front() == ' ') a.erase(a.begin());
    while (!a.empty() && a.back() == ' ') a.pop_back();
    for (char &c : a) c = c == ' ' ? '_' : char(std::tolower((unsigned char)c));
    if (a.empty() || a.size() > 40 || a.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos) return {};
    if (a.find_first_not_of("0123456789") == std::string::npos) a = std::to_string(std::atoi(a.c_str()));   // ("02" is home 2)
    return a == "0" ? std::string() : a;
}
// a line of the file: its map and its home's key (false: not a home line)
static bool homeLine(const char *hl, std::string *map, std::string *key) {
    char m[128] = {}, k[64] = {};
    if (std::sscanf(hl, "%127s %63s", m, k) != 2) return false;
    *map = m, *key = k;
    return true;
}

// /delhome N (user 2026-12-01: "create a command called /delhome. this deletes a home. for example /delhome home 2"):
// this map's home N off the homes file -- "2", "home 2" and "home2" all mean home 2; a named one by its name ("/delhome
// canoe"). Every other line (other maps, other homes) is kept. A free function, not a ForestApp member: no class layout
// change, so blink can link it live
std::string deleteNumberedHome(const std::string &map, std::string arg) {
    if (arg.rfind("home ", 0) == 0) arg.erase(0, 5);
    else if (arg.size() > 4 && arg.rfind("home", 0) == 0 && arg.find_first_not_of("0123456789", 4) == std::string::npos) arg.erase(0, 4);
    const std::string key = homeKeyOf(arg);
    if (key.empty()) return "delhome: /delhome <name or number> -- e.g. /delhome 2 or /delhome canoe";
    if (map.empty()) return "delhome: only out in the world";
    const std::string path = homesFile();
    if (path.empty()) return "delhome: no LOCALAPPDATA";
    std::string keep;
    bool found = false;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        char hl[256];
        while (std::fgets(hl, sizeof hl, f)) {
            std::string m, k;
            if (homeLine(hl, &m, &k) && m == map && k == key) {
                found = true;
                continue;
            }
            keep += hl;
        }
        std::fclose(f);
    }
    if (!found) return "delhome: no home " + key + " on this map";
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs(keep.c_str(), f);
        std::fclose(f);
    } else {
        return "delhome: could not write " + path;
    }
    return "home " + key + " deleted";
}
static bool readNumberedHome(const std::string &map, const std::string &key, double *x, double *z, float *yaw, float *y) {
    bool found = false;
    if (FILE *f = std::fopen(homesFile().c_str(), "rb")) {
        char hl[256];
        while (std::fgets(hl, sizeof hl, f)) {
            char m[128] = {}, k[64] = {};
            double hx = 0.0, hz = 0.0;
            float hyaw = 0.0f, hy = 0.0f;
            if (std::sscanf(hl, "%127s %63s %lf %lf %f %f", m, k, &hx, &hz, &hyaw, &hy) == 6 && map == m && key == k)
                *x = hx, *z = hz, *yaw = hyaw, *y = hy, found = true;
        }
        std::fclose(f);
    }
    return found;
}

bool ForestApp::hasNumberedHome(const std::string &arg) const {
    const std::string key = homeKeyOf(arg);
    double x, z;
    float yaw, y;
    return !key.empty() && clip_.ok && readNumberedHome(place().name, key, &x, &z, &yaw, &y);
}

std::string ForestApp::numberedHome(bool set, const std::string &arg) {
    const std::string key = homeKeyOf(arg);
    const char *verb = set ? "sethome" : "home";
    if (key.empty()) return std::string(verb) + ": /" + verb + " or /" + verb + " <name or number> -- letters, digits, _ and -";
    if (!clip_.ok || world_.staged() || world_.levelOn()) return std::string(verb) + ": only out in the world";
    if (!set) {
        double x = 0.0, z = 0.0;
        float yaw = 0.0f, y = 0.0f;
        if (!readNumberedHome(place().name, key, &x, &z, &yaw, &y))
            return "home: no home " + key + " on this map -- /sethome " + key + " sets it";
        char tp[96];
        std::snprintf(tp, sizeof tp, "tp %.2f %.2f %.2f", x - clip_.originX, double(y + player_.eyeHeight() + 0.05f), z - clip_.originZ);
        const std::string at = runCommand(tp);
        yaw_ = yaw;
        pitch_ = 0.0f;
        return at + " -- home " + key;
    }
    const std::string path = homesFile();
    if (path.empty()) return "sethome: no LOCALAPPDATA to save it in";
    std::string keep;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {   // (every other line: other maps, other homes)
        char hl[256];
        while (std::fgets(hl, sizeof hl, f)) {
            std::string m, k;
            if (homeLine(hl, &m, &k) && m == place().name && k == key) continue;
            keep += hl;
        }
        std::fclose(f);
    }
    char mine[192];
    std::snprintf(mine, sizeof mine, "%s %s %.2f %.2f %.1f %.2f\n", place().name.c_str(), key.c_str(), double(player_.pos.x) + clip_.originX,
                  double(player_.pos.z) + clip_.originZ, double(yaw_), double(player_.pos.y));
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs((keep + mine).c_str(), f);
        std::fclose(f);
    } else {
        return "sethome: could not write " + path;
    }
    char reply[200];
    std::snprintf(reply, sizeof reply, "home %s set: %.0f %.0f %.0f facing %.0f -- /home %s brings you back", key.c_str(),
                  double(player_.pos.x), double(player_.pos.y), double(player_.pos.z), double(yaw_), key.c_str());
    return reply;
}

// (see the note over HomeSpot in app_spawn.inl) -- /home's own order: the cabin, the home you set, the map's, home
bool ForestApp::homeSpot(HomeSpot *o) const {
    if (!clip_.ok) return false;
    const double ox = clip_.originX, oz = clip_.originZ;
    Vec3 cf;
    float cyaw = 0.0f;
    if (lookoutHouse() && cabinSpot(*lookoutHouse(), &cf, &cyaw)) {   // (the newest fire lookout's: the cozy cabin has none)
        o->feet = cf, o->hasY = true, o->yaw = cyaw, o->what = "the cabin";
        return true;
    }
    if (const SetHome mine = setHome(); mine.on) {
        o->feet = Vec3(float(mine.x - ox), mine.y, float(mine.z - oz));
        o->hasY = mine.hasY, o->yaw = mine.yaw, o->what = "the home you set";
        return true;
    }
    if (place().home) {
        o->feet = Vec3(float(place().homeX - ox), 0.0f, float(place().homeZ - oz));
        o->hasY = false, o->yaw = place().homeYaw, o->what = "the map's home";
        return true;
    }
    // (ON THE GROUND there, not at the eye kHomeEyeY recorded: that was read in tahoe40's heights, and a spawn under a
    //  datum it was not read in would stand in the hill)
    o->feet = Vec3(float(kHomeWorldX - ox), 0.0f, float(kHomeWorldZ - oz));
    o->hasY = false, o->yaw = kHomeYaw, o->what = "home";
    return true;
}

// A LAUNCH AT /home: the cabin is not up yet (loadBuildHouse comes later in the load), so its corner, off its file, is
// where the ground starts streaming -- houseResume stands you on its spot once it is; otherwise homeSpot's, exactly
bool ForestApp::pickHomeSpawn() {
    if (!clip_.ok) return false;
    double wx = 0.0, wz = 0.0;
    if (savedCabin(&wx, &wz)) {
        opt_.camX = float(wx - clip_.originX);
        opt_.camZ = float(wz - clip_.originZ);
        std::printf("  spawn    at /home: %s's cabin (%.0f, %.0f) -- on its spot once it is up\n", place().name.c_str(), wx, wz);
        return true;
    }
    HomeSpot h;
    if (!homeSpot(&h)) return false;
    opt_.camX = h.feet.x, opt_.camZ = h.feet.z;
    opt_.yaw = h.yaw, opt_.pitch = 0.0f;
    if (h.hasY) resumeY_ = h.feet.y, resumeHasY_ = true, resumeFly_ = false;   // (a home set up in a cabin: on its floor)
    std::printf("  spawn    at /home: %s (%.0f, %.0f) facing %.0f\n", h.what, double(h.feet.x) + clip_.originX,
                double(h.feet.z) + clip_.originZ, double(h.yaw));
    return true;
}

// (see the note over freshEachLaunch in app_spawn.inl)
bool ForestApp::freshEachLaunch() const {
    return v2::gLicenseNewCustomer || (!opt_.playerSaves && !std::getenv("V2_LOAD_SAVES"));
}

// ...A DEVELOPER LAUNCH'S OWN (user 2026-10-25: "rememer my position when I leave the game"): run.bat and developer.bat
// start fresh (freshEachLaunch -- no world, kit or voxel saves) but keep WHERE YOU WERE, in a file of their own so it
// never meets the players' build's save
static std::string lastPosFile(bool dev) {
    if (v2::gLicenseNewCustomer) return std::string();   // (a new customer's test: home, and nothing written -- above)
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return std::string();
    return std::string(base) + (dev ? "\\voxelbit-lastpos-dev.txt" : "\\voxelbit-lastpos.txt");
}
static std::string mapName(const std::string &dem) {
    const size_t s = dem.find_last_of("/\\");
    return s == std::string::npos ? dem : dem.substr(s + 1);
}

bool ForestApp::resumeLastPos() {
    const std::string path = lastPosFile(!opt_.playerSaves);
    if (path.empty() || !clip_.ok) return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    // A LINE A MAP (user 2026-10-30: "keep the positions across .bat files seperate" -- run.bat's Tahoe and canyon.bat's
    // Grand Canyon were one line, and whichever ran last took it): this map's own line; else, a Tahoe map with none yet,
    // another Tahoe's (below)
    // THE SAME WORLD, WHATEVER ITS FILE (user 2026-10-27: "if they autoupdate the game then it should also remember the
    // items in hand, as well as the location"): every Tahoe map shares the world's frame -- tahoe40, 60, 70, 80 put
    // world 0 and every saved coordinate in the one place -- so an update that ships a bigger Tahoe keeps the spot
    // ...AND EVERY SIZE OF ONE PLACE THE SAME (user 2026-11-24: "if a player exits the game and joins back in, do they spawn
    // where they left off?" -- the 11-24 publish swapped dia50 for dia100, and the players' "dia50.vbdem" line matched
    // nothing, so they woke at /home): a place's sizes are one world centred on one point (dia50/80/100 have the one
    // home, 609 289), so the letters before the size -- "dia", "smk", "tahoe" -- name the family
    const auto family = [](const std::string &m) {
        size_t k = 0;
        while (k < m.size() && !(m[k] >= '0' && m[k] <= '9') && m[k] != '.') ++k;
        return k > 0 && k < m.size() && m[k] >= '0' && m[k] <= '9' ? m.substr(0, k) : std::string();
    };
    const auto tahoe = [&](const std::string &m) { return m.rfind("tahoe", 0) == 0; };
    const std::string now = mapName(opt_.clipDem);
    char name[260] = {};
    double wx = 0.0, wz = 0.0;
    float yaw = 0.0f, pitch = 0.0f, y = 0.0f;
    int fly = 0, got = 0, pickedRank = 0;
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        char n[260] = {};
        double lx = 0.0, lz = 0.0;
        float lyaw = 0.0f, lpitch = 0.0f, ly = 0.0f;
        int lfly = 0, used = 0;
        const int g = std::sscanf(line, "%259s %lf %lf %f %f %f %d%n", n, &lx, &lz, &lyaw, &lpitch, &ly, &lfly, &used);
        if (g < 5) continue;
        const std::string fam = family(now);
        const bool sibling = (tahoe(now) && tahoe(n)) || (!fam.empty() && fam == family(n));
        const int rank = now == n ? 2 : sibling ? 1 : 0;   // (its own line over a sibling's)
        if (rank <= pickedRank) continue;
        pickedRank = rank;
        std::snprintf(name, sizeof name, "%s", n);
        wx = lx, wz = lz, yaw = lyaw, pitch = lpitch, y = ly, fly = lfly, got = g;
        // ...and the tool in hand, the rest of the line (a name can hold spaces; an older line has none)
        std::string t = g >= 7 && used > 0 ? std::string(line + used) : std::string();
        while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        resumeTool_ = t;
    }
    std::fclose(f);
    if (pickedRank == 0) return false;
    resumedHere_ = pickedRank == 2;   // (a sibling Tahoe's line is not this map's own)
    opt_.camX = float(wx - clip_.originX);
    opt_.camZ = float(wz - clip_.originZ);
    opt_.yaw = yaw, opt_.pitch = pitch;
    // ...AND THE HEIGHT, IF FLYING (2026-10-11, user: "remember the players last position. even
    // remember the player camera position as well so he is looking the same way"): a flyer is
    // put back in the air where he was (a walker on the ground under him, as before)
    resumeFly_ = got >= 7 && fly != 0;
    resumeY_ = y;
    resumeHasY_ = got >= 6;
    if (now != name) resumeFly_ = resumeHasY_ = false;   // (another map's heights stand on another datum: on the ground here)
    std::printf("  spawn    where you left off: %.0f, %.0f%s, facing %.0f, pitch %.0f (%s)\n", wx, wz,
                resumeFly_ ? " (flying)" : "", double(yaw), double(pitch), path.c_str());
    return true;
}

void ForestApp::saveLastPos() {
    if (opt_.background || !clip_.ok) return;   // (a developer launch too -- its own file, lastPosFile)
    if (bootLoading_ || travelT0_ >= 0.0) return;   // (the boot's view over the spawn, or a jump under way: not a place)
    // THE RUN LIVED (~10 s in, or a clean exit): the crash-loop guard's mark goes (earlyCrashArm, platform/app_load.cpp)
    if (const char *base = std::getenv("LOCALAPPDATA"); base && *base)
        std::remove((std::string(base) + "\\voxelbit-early-crash.txt").c_str());
    if (world_.staged() || world_.levelOn()) return;   // (the deck and the level are not places in the wood)
    const std::string path = lastPosFile(!opt_.playerSaves);
    if (path.empty()) return;
    // the tool in hand, by name, last (saveInventory's rule: the E menu's pencil is the menu's, not yours)
    int sel = held_.ready() ? held_.selected() : -1;
    if (menuHandTool(sel)) sel = craftPrevTool_;
    const char *tool = sel >= 0 && sel < held_.count() && held_.tool(sel).name ? held_.tool(sel).name : "";
    // (A LINE A MAP since 2026-10-30 -- see resumeLastPos: every other map's line kept as it was)
    const std::string me = mapName(opt_.clipDem);
    std::string keep;
    if (FILE *f = std::fopen(path.c_str(), "rb")) {
        char line[512];
        while (std::fgets(line, sizeof line, f)) {
            char n[260] = {};
            if (std::sscanf(line, "%259s", n) == 1 && me != n) keep += line;
        }
        std::fclose(f);
    }
    char mine[512];
    std::snprintf(mine, sizeof mine, "%s %.2f %.2f %.2f %.2f %.2f %d %s\n", me.c_str(), double(player_.pos.x) + clip_.originX,
                  double(player_.pos.z) + clip_.originZ, double(yaw_), double(pitch_), double(player_.pos.y),
                  player_.fly ? 1 : 0, tool);
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fputs((keep + mine).c_str(), f);
        std::fclose(f);
    }
}

void ForestApp::resumeHeldTool() {
    if (resumeTool_.empty() || !held_.ready()) return;
    for (int i = 0; i < held_.count(); ++i) {
        if (menuHandTool(i) || !held_.tool(i).name || resumeTool_ != held_.tool(i).name) continue;
        if (!held_.tool(i).carried) held_.give(i);   // (a fresh kit may not carry it: handed back, as --tool does)
        held_.select(i);
        std::printf("  kit      in hand as you left it: %s\n", resumeTool_.c_str());
        return;
    }
    std::printf("  kit      the tool you left holding (%s) is not in this build\n", resumeTool_.c_str());
}

// -- THE WORLD AND THE KIT KEPT BETWEEN LAUNCHES (see saveWorld in app_spawn.inl) ---------------------------------
static bool savesWanted(const Options &o) { return (!o.background && o.shotPath.empty()) || std::getenv("V2_LOAD_SAVES"); }
static std::string saveFile(const std::string &leaf) {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\" + leaf : std::string();
}
// written whole to a .tmp beside it and swapped in, so a crash mid-write never leaves half a world
static void writeWhole(const std::string &path, const std::string &text) {
    if (path.empty()) return;
    const std::string tmp = path + ".tmp";
    if (FILE *f = std::fopen(tmp.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
    }
}
static std::string readWhole(const std::string &path) {
    std::string out;
    if (FILE *f = path.empty() ? nullptr : std::fopen(path.c_str(), "rb")) {
        char buf[65536];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

void ForestApp::saveWorld() {
    if (!clip_.ok || !trees_.ok || opt_.background || !opt_.shotPath.empty() || freshEachLaunch()) return;
    std::string t = "voxelbit-world 1\n";
    char line[128];
    // the dug ground: world column, its new top
    for (const auto &kv : clip_.editsCopy()) {
        std::snprintf(line, sizeof line, "g %d %d %d\n", int32_t(uint32_t(kv.first >> 32)), int32_t(uint32_t(kv.first)), int(kv.second));
        t += line;
    }
    // the worked trees, boulders, bushes and webs
    std::vector<TreeStream::SavedWork> work;
    trees_.savedWork(world_, &work);
    for (const TreeStream::SavedWork &w : work) {
        // (S: felled, its sapling growing -- the seconds it has grown follow; an older build reads it as C, the tree back)
        const bool sap = w.felled && w.plantS >= 0.0;
        std::snprintf(line, sizeof line, "w %lld %d %s %zu", (long long)w.k, int(w.i), sap ? "S" : w.felled ? "F" : w.hiveOff ? "H" : "C",
                      w.removed.size());   // (H: cut, its beehive gone with its top -- an older build reads it as C)
        t += line;
        for (const uint32_t q : w.removed) t += ' ', t += std::to_string(q);
        if (sap) t += ' ', t += std::to_string(int(std::max(0.0, TreeStream::clockS() - w.plantS)));
        t += '\n';
    }
    // the campfires set down
    for (const Campfire &c : campfires_) {   // (a sixth field since 2026-12-07: lit by the flint -- campfireLit)
        std::snprintf(line, sizeof line, "c %.3f %.3f %.3f %d %d %d\n", c.wx, c.wz, double(c.y), c.turn, int(c.steak),
                      int(campfireLit(c.wx, c.wz)));
        t += line;
    }
    // ...and the wheat grown from the seeds (an older build skips the line)
    for (const Crop &c : crops_) {
        if (c.wild) continue;   // (a wild patch is the place's, not the save's)
        std::snprintf(line, sizeof line, "h %.3f %.3f %.3f %d %d\n", c.wx, c.wz, double(c.y), c.model, c.turn);
        t += line;
    }
    if (t == worldSaved_) return;
    writeWhole(saveFile("voxelbit-world-" + mapName(opt_.clipDem) + ".txt"), t);
    worldSaved_ = std::move(t);
}

void ForestApp::loadWorld() {
    if (!clip_.ok || !trees_.ok || !savesWanted(opt_)) return;
    const std::string path = saveFile("voxelbit-world-" + mapName(opt_.clipDem) + ".txt");
    const std::string text = readWhole(path);
    if (text.rfind("voxelbit-world 1", 0) != 0) return;
    ClipGround::EditMap ground;
    std::vector<TreeStream::SavedWork> work;
    size_t fires = 0;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string ln = text.substr(at, end - at);
        at = end + 1;
        const char *p = ln.c_str();
        if (ln.size() > 2 && ln[0] == 'g') {
            int ci = 0, cj = 0, h = 0;
            if (std::sscanf(p, "g %d %d %d", &ci, &cj, &h) == 3) ground[ClipGround::editKey(ci, cj)] = int32_t(h);
        } else if (ln.size() > 2 && ln[0] == 'w') {
            long long k = 0;
            int i = 0, used = 0;
            char fc = 0;
            size_t n = 0;
            if (std::sscanf(p, "w %lld %d %c %zu%n", &k, &i, &fc, &n, &used) < 4 || used <= 0) continue;
            TreeStream::SavedWork w;
            w.k = int64_t(k), w.i = int32_t(i), w.felled = fc == 'F' || fc == 'S', w.hiveOff = fc == 'H';
            w.removed.reserve(n);
            const char *q = p + used;
            for (size_t r = 0; r < n; ++r) {
                char *e = nullptr;
                const unsigned long v = std::strtoul(q, &e, 10);
                if (e == q) break;
                w.removed.push_back(uint32_t(v));
                q = e;
            }
            if (fc == 'S') {   // ...its sapling, the seconds it had grown
                const double grown = std::max(0.0, std::atof(q));
                w.plantS = TreeStream::clockS() - grown;
            }
            work.push_back(std::move(w));
        } else if (ln.size() > 2 && ln[0] == 'c') {
            Campfire c;
            float y = 0.0f;
            int steak = 0;   // (a fifth field since 2026-10-15: the raw steak on it; older lines have none)
            int lit = 1;     // (a sixth since 2026-12-07: lit by the flint; older lines were all burning)
            if (std::sscanf(p, "c %lf %lf %f %d %d %d", &c.wx, &c.wz, &y, &c.turn, &steak, &lit) >= 4) {
                c.y = y;
                c.steak = steak != 0;
                campfireSetLit(c.wx, c.wz, lit != 0);
                if (int(campfires_.size()) < kCampfireSlots) campfires_.push_back(c), ++fires;
            }
        } else if (ln.size() > 2 && ln[0] == 'h') {
            Crop c;
            float y = 0.0f;
            if (std::sscanf(p, "h %lf %lf %f %d %d", &c.wx, &c.wz, &y, &c.model, &c.turn) == 5 && int(crops_.size()) < kCropSlots) {
                c.y = y;
                c.model = std::clamp(c.model, 0, kCropModels - 1), c.turn &= 3;
                crops_.push_back(c);
                cropDirty_ = true;
            }
        }
    }
    const size_t cols = ground.size(), works = work.size();
    clip_.restoreEdits(std::move(ground));
    trees_.restoreWork(std::move(work));
    worldSaved_ = text;
    std::printf("  world    as you left it: %zu dug columns, %zu worked trees / rocks / bushes / webs, %zu campfires, %zu wheat (%s)\n",
                cols, works, fires, crops_.size(), path.c_str());
}

// THE KIT KEPT ON A DEVELOPER'S LAUNCH (user 2026-11-29: "when I spawn into earth.bat make sure to remember whats in my
// inventory"): V2_RESUME_KIT=1 (earth.bat) -- a fresh launch (freshEachLaunch: no world, no voxel memory) still loads and
// saves the kit, in a file of its own (voxelbit-inventory-dev.txt) so it never meets the players' build's
static bool resumeKitDev() {
    static const bool on = std::getenv("V2_RESUME_KIT") && std::atoi(std::getenv("V2_RESUME_KIT")) != 0;
    return on;
}
static const char *inventoryLeaf(bool fresh) { return fresh && resumeKitDev() ? "voxelbit-inventory-dev.txt" : "voxelbit-inventory.txt"; }

// THE ONE-TIME RESET (user 2026-12-02: "clear everyones inventory and spawn them in the cabin"): every game -- each player's,
// and the developer's -- once: the kit emptied (the bare hand alone) and /home (the cabin). kSpawnResetGen is the reset's
// number; %LOCALAPPDATA%\voxelbit-reset.txt (-dev.txt for a developer's launch) the last one this machine had. A launch
// with one owed starts in the cabin with nothing (app_load); a game already running when the reset came in (a blink reload)
// has it done here, on saveInventory's ~10 s tick. Raise kSpawnResetGen for another one
constexpr int kSpawnResetGen = 1;
static std::string spawnResetFile(bool dev) {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return std::string();
    return std::string(base) + (dev ? "\\voxelbit-reset-dev.txt" : "\\voxelbit-reset.txt");
}
bool spawnResetPending(bool dev) {
    if (v2::gLicenseNewCustomer) return false;   // (a new customer's test writes nothing -- and starts with nothing anyway)
    const std::string f = spawnResetFile(dev);
    if (f.empty()) return false;
    int had = 0;
    if (FILE *fp = std::fopen(f.c_str(), "r")) {
        if (std::fscanf(fp, "%d", &had) != 1) had = 0;
        std::fclose(fp);
    }
    return had < kSpawnResetGen;
}
void spawnResetDone(bool dev) {
    const std::string f = spawnResetFile(dev);
    if (f.empty()) return;
    if (FILE *fp = std::fopen(f.c_str(), "w")) {
        std::fprintf(fp, "%d\n", kSpawnResetGen);
        std::fclose(fp);
    }
    std::printf("  reset    %d done: the kit emptied, in the cabin (%s)\n", kSpawnResetGen, f.c_str()), std::fflush(stdout);
}

void ForestApp::saveInventory() {
    // (THE ONE-TIME RESET, in a game that was already running when it came in -- see kSpawnResetGen: once the cabin is up)
    if (held_.ready() && savesWanted(opt_) && clip_.ok && lookoutHouse() && spawnResetPending(!opt_.playerSaves)) {
        int bare = -1;
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).bare >= 0) bare = i;
        for (int i = 0; i < held_.count(); ++i)
            if (held_.tool(i).bare < 0 && !menuHandTool(i)) held_.stow(i);
        if (bare >= 0) held_.select(bare);
        std::printf("v2: reset -- %s\n", runCommand("home").c_str());
        spawnResetDone(!opt_.playerSaves);
    }
    if (!held_.ready() || opt_.background || !opt_.shotPath.empty() || (freshEachLaunch() && !resumeKitDev())) return;
    std::string t = "voxelbit-inventory 1\n";
    int sel = held_.selected();
    if (menuHandTool(sel)) sel = craftPrevTool_;   // (the E menu's pencil is the menu's, not yours)
    if (sel >= 0 && sel < held_.count() && held_.tool(sel).name) t += std::string("sel ") + held_.tool(sel).name + "\n";
    const auto kit = held_.snapshotKit();
    for (int i = 0; i < held_.count() && i < int(kit.size()); ++i) {
        if (menuHandTool(i) || !held_.tool(i).name) continue;
        t += "t " + std::to_string(kit[size_t(i)].first ? 1 : 0) + " " + std::to_string(kit[size_t(i)].second) + " " +
             held_.tool(i).name + "\n";
    }
    if (t == invSaved_) return;
    writeWhole(saveFile(inventoryLeaf(freshEachLaunch())), t);
    invSaved_ = std::move(t);
}

void ForestApp::loadInventory() {
    if (!held_.ready() || !savesWanted(opt_)) return;
    const std::string text = readWhole(saveFile(inventoryLeaf(freshEachLaunch())));
    if (text.rfind("voxelbit-inventory 1", 0) != 0) return;
    auto kit = held_.snapshotKit();
    std::vector<bool> used(kit.size(), false);
    std::string selName;
    int got = 0;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string ln = text.substr(at, end - at);
        at = end + 1;
        if (ln.rfind("sel ", 0) == 0) {
            selName = ln.substr(4);
            continue;
        }
        int carried = 0, stack = 0, used0 = 0;
        if (ln.rfind("t ", 0) != 0 || std::sscanf(ln.c_str(), "t %d %d %n", &carried, &stack, &used0) < 2 || used0 <= 0) continue;
        const std::string name = ln.substr(size_t(used0));
        for (int i = 0; i < held_.count() && i < int(kit.size()); ++i)   // (the first of that name not yet given its line)
            if (!used[size_t(i)] && !menuHandTool(i) && held_.tool(i).name && name == held_.tool(i).name) {
                kit[size_t(i)] = {carried != 0, stack};
                used[size_t(i)] = true;
                ++got;
                break;
            }
    }
    held_.restoreKit(kit);
    for (int i = 0; i < held_.count(); ++i)
        if (held_.tool(i).name && selName == held_.tool(i).name && held_.tool(i).carried) held_.select(i);
    invSaved_ = text;
    std::printf("  kit      as you left it: %d tools, in hand %s\n", got, selName.empty() ? "nothing" : selName.c_str());
}

}  // namespace v2
