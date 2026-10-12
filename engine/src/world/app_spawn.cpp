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

namespace v2 {

float ForestApp::forestGain() const {
    const VoxelTerrain &t = world_.terrain;
    const float x = pos_.x, z = pos_.z;
    // THE STREAMED GROUND has no band, no stand field and no biome mixes (the facade
    // answers 0): its woods are the lidar crowns counted round the player -- streamWoods_
    if (clip_.ok) return streamWoods_;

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

static std::string lastPosFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    if (!base || !*base) return std::string();
    return std::string(base) + "\\voxelbit-lastpos.txt";
}
static std::string mapName(const std::string &dem) {
    const size_t s = dem.find_last_of("/\\");
    return s == std::string::npos ? dem : dem.substr(s + 1);
}

bool ForestApp::resumeLastPos() {
    const std::string path = lastPosFile();
    if (path.empty() || !clip_.ok) return false;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char name[260] = {};
    double wx = 0.0, wz = 0.0;
    float yaw = 0.0f, pitch = 0.0f, y = 0.0f;
    int fly = 0;
    const int got = std::fscanf(f, "%259s %lf %lf %f %f %f %d", name, &wx, &wz, &yaw, &pitch, &y, &fly);
    std::fclose(f);
    if (got < 5 || mapName(opt_.clipDem) != name) return false;
    opt_.camX = float(wx - clip_.originX);
    opt_.camZ = float(wz - clip_.originZ);
    opt_.yaw = yaw, opt_.pitch = pitch;
    // ...AND THE HEIGHT, IF FLYING (2026-10-11, user: "remember the players last position. even
    // remember the player camera position as well so he is looking the same way"): a flyer is
    // put back in the air where he was (a walker on the ground under him, as before)
    resumeFly_ = got >= 7 && fly != 0;
    resumeY_ = y;
    std::printf("  spawn    where you left off: %.0f, %.0f%s, facing %.0f, pitch %.0f (%s)\n", wx, wz,
                resumeFly_ ? " (flying)" : "", double(yaw), double(pitch), path.c_str());
    return true;
}

void ForestApp::saveLastPos() {
    if (opt_.background || !clip_.ok) return;
    const std::string path = lastPosFile();
    if (path.empty()) return;
    if (FILE *f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "%s %.2f %.2f %.2f %.2f %.2f %d\n", mapName(opt_.clipDem).c_str(), double(player_.pos.x) + clip_.originX,
                     double(player_.pos.z) + clip_.originZ, double(yaw_), double(pitch_), double(player_.pos.y),
                     player_.fly ? 1 : 0);
        std::fclose(f);
    }
}

}  // namespace v2
