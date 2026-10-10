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

}  // namespace v2
