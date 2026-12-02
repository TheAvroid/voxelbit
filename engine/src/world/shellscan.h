#pragma once
// THE SEASHELLS, FROM REAL SCANS (user 2026-12-01: "revoxelize the seashells to be twice as big. find a high quality
// seashell model somewhere that free and open, then voxelize it for the different colors we have"): three Smithsonian
// 3D scans, all CC0 (3d.si.edu) -- the scallop a Spondylus americanus (thorny oyster, the scallops' kin), the clam a
// Lampsilis ovata (pocketbook mussel), the conch a Scaphella junonia (junonia) -- voxelised by
// scratchpad shellvox.py: laid flat, the long side 6 / 4 / 6 voxels (twice the old hand-drawn 3 / 2 / 3), each voxel's tone
// from the scan's own texture brightness (1 base, 2 light, 3 dark; 0 empty), x fastest then y then z; z 0 the row
// buried in the sand. shellModel paints them orange, purple or cyan
struct ShellScan { const char *name; int sx, sy, sz; const char *tone; };
static const ShellScan kShellScan[3] = {
    {"scallop", 6, 5, 3, "001110011111111111011110010110001130011233331121011220030110000000000000001200000000000000"},
    {"clam", 4, 3, 2, "111111111111331312112213"},
    {"conch", 6, 3, 3, "111111111111011110111112111112011110311120333310021110"},
};
