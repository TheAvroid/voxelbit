#pragma once
// ---------------------------------------------------------------------------------------------------------------------
// hingestress.h -- THE WOOD LEFT ACROSS A CUT, AS NVIDIA BLAST'S STRESS SOLVER SEES IT (user 2026-11-28, physics.bat:
// "implement the blasts stress solver" -- the raw felling's hinge).
//
// A tree being cut stands on what wood is left across the cut. Whether it holds is not a count of voxels (the old rule,
// kHingeFrac of the trunk's narrowest row): it is whether that wood can carry the tree's WEIGHT and the BENDING its
// weight puts on it, which depends on where the wood is against where the weight is. Blast's StressProcessor (BSD-3,
// external/physx/blast/source/shared/stress_solver -- the solver under its ExtStressSolver) answers that: a graph of
// nodes (mass, centre) and bonds (a centroid between two nodes), loaded by gravity, solved for the impulse each bond
// carries; Blast's own conversion (ExtStressSolver::calcSolverBondStresses) turns impulse into stress -- along the bond's
// normal (tension or compression), across it (shear), and its moment as a bend over the nodes' spacing.
//
// The graph here: node 0 the STUMP (mass 0: fixed), one node a COLUMN of wood left across the cut (its own small mass,
// at the cut), and one node the TREE above (its mass at its centre of mass). Each column is bonded to the stump (the
// wood across the cut -- these are the bonds whose stress decides it) and to the tree (rigid: never checked).
// ---------------------------------------------------------------------------------------------------------------------
#include "core/vecmath.h"

#include <vector>

namespace v2 {

struct HingeColumn {
    Vec3 at;          // the column's middle at the cut, metres (any frame -- the same as the tree's centre)
    float areaM2;     // the wood it holds across the cut, m^2
};

struct HingeStress {
    float maxTensionPa = 0.0f;       // the most-pulled column: tension along the grain, Pa
    float maxCompressionPa = 0.0f;   // ...the most-pushed
    float maxShearPa = 0.0f;
    int worst = -1;                  // which column is pulled hardest
    int iterations = 0;              // the solver's (negative: it did not converge)
    bool ok = false;                 // false: nothing to solve (no columns, no mass)
};

// Solve the hinge under gravity (g m/s^2 down, y up). treeMassKg at treeCentre; the columns as given.
HingeStress solveHinge(const std::vector<HingeColumn> &cols, const Vec3 &treeCentre, float treeMassKg, float g = 9.81f);

}  // namespace v2
