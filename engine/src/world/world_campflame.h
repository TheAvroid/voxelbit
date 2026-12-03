// ---------------------------------------------------------------------------
// world_campflame.h -- A CAMPFIRE'S FLAME, SIMULATED (user 2026-12-03: "now there is no orange voxels in the vox file. I
// want you to create your own flame within the middle of the campfire. Use nvidia's libraries like flow, blast, and physx").
//
// NVIDIA Flow burns it: each placed campfire is a pocket of fuel and heat in the middle of its logs, and Flow's
// combustion, buoyancy and vorticity make the flame -- it rises, licks, flickers and goes out at the tip on its own,
// nothing keyframed. A steak laid over it is an obstacle the flame curls round. Each fire's temperature comes back
// every few steps on the campfire's own 10 cm lattice (ForestApp::tickCampFlames, ui/app_room.cpp, makes the voxels).
//
// ITS OWN THREAD AND ITS OWN FLOW DEVICE, apart from the wind's (world_wind.cpp): made the first time a fire burns,
// the grid given back when none has for a while. Each fire is simulated in its OWN frame (x across the logs, y up
// from the bottom of the campfire's box, z its depth), the fires side by side kFireGapM apart in the one grid -- so a
// fire's flame does not care where in the world it is, which way it faces, or that the map's origin moved.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace v2 {

constexpr int kCampFlameMax = 8;   // (= kCampfireSlots, world.h)

// ONE BURNING FIRE, asked each frame (index = its slot). All in its own frame, metres
struct CampFlameAsk {
    float halfX = 0.45f, halfZ = 0.45f;   // the logs' half width / depth
    float logTop = 0.3f;                  // the logs' top over the box's bottom
    float leanX = 0.0f, leanZ = 0.0f;     // the air round it (the wind), m/s, in its frame
    float steakY = -1.0f;                 // a steak's underside over the box's bottom, -1 none
    float steakHalfX = 0.25f, steakHalfZ = 0.3f;   // ...its half width / depth (the flame comes up round it)
    int nx = 13, ny = 18, nz = 13;        // its read box, in 10 cm cells, centred across, from the box's bottom up
};

// ONE FIRE'S READ BOX: cell (x, y, z) at x + z nx + y nx nz, its middle at ((x + .5 - nx/2) cell, (y + .5) cell,
// (z + .5 - nz/2) cell) in the fire's frame. The temperature Flow holds there (0 cold; ~1+ burning)
struct CampFlameCells {
    int nx = 0, ny = 0, nz = 0;
    float cell = 0.1f;
    std::vector<float> temp;
    float maxT = 0.0f;
};

struct CampFlames {
    std::vector<CampFlameCells> fire;   // as many as were asked for when it was simulated
    uint64_t step = 0;
};

// Each frame: the fires burning now (empty = none). Cheap -- copies under a lock, the worker reads them
void campFlameAsk(const std::vector<CampFlameAsk> &fires);
// The newest readback (null: none yet)
std::shared_ptr<const CampFlames> campFlames();
// At shutdown: the thread joined, the grid and its device given back
void campFlameStop();
// One line for a log: running, steps, ms a step
void campFlameDescribe(char *out, int n);

}  // namespace v2
