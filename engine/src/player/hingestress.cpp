// hingestress.cpp -- see hingestress.h. NVIDIA Blast's StressProcessor (BSD-3, notices/physx-flow-blast.md) on a felled
// tree's hinge. Its own files are compiled beside this one (CMakeLists.txt: external/physx/blast/.../stress.cpp).
#include "player/hingestress.h"

#include "stress.h"   // (Blast: source/shared/stress_solver -- StressProcessor, SolverNodeS, SolverBond, AngLin6)

#include <algorithm>
#include <cmath>

namespace v2 {

HingeStress solveHinge(const std::vector<HingeColumn> &cols, const Vec3 &treeCentre, float treeMassKg, float g) {
    HingeStress out;
    const int nc = int(cols.size());
    if (nc == 0 || !(treeMassKg > 0.0f)) return out;
    // THE NODES: 0 the stump (mass 0 = fixed -- Blast's own convention), 1 the tree, 2.. the columns
    Vec3 base{0.0f, 0.0f, 0.0f};
    float baseY = 1.0e30f;
    for (const HingeColumn &c : cols) base.x += c.at.x, base.z += c.at.z, baseY = std::min(baseY, c.at.y);
    base.x /= float(nc), base.z /= float(nc);
    constexpr float kStumpDepthM = 0.5f;   // (the stump's centre this far under the cut)
    const float h = std::max(0.5f, treeCentre.y - baseY);
    std::vector<SolverNodeS> nodes(size_t(nc) + 2);
    nodes[0].CoM = {base.x, baseY - kStumpDepthM, base.z}, nodes[0].mass = 0.0f, nodes[0].inertia = 0.0f;
    nodes[1].CoM = {treeCentre.x, treeCentre.y, treeCentre.z};
    nodes[1].mass = treeMassKg;
    nodes[1].inertia = treeMassKg * h * h / 3.0f;   // (a rod about its end -- the scalar inertia the solver takes)
    constexpr float kWoodDensity = 750.0f, kColumnM = 0.1f;   // (a column's own mass: its voxel of wood at the cut)
    for (int k = 0; k < nc; ++k) {
        SolverNodeS &n = nodes[size_t(k) + 2];
        n.CoM = {cols[size_t(k)].at.x, cols[size_t(k)].at.y, cols[size_t(k)].at.z};
        n.mass = std::max(0.1f, kWoodDensity * cols[size_t(k)].areaM2 * kColumnM);
        n.inertia = n.mass * kColumnM * kColumnM / 6.0f;
    }
    // THE BONDS: first each column to the stump (the wood across the cut -- the ones whose stress is read), then each to
    // the tree (rigid in the solve; never read)
    std::vector<SolverBond> bonds(size_t(nc) * 2);
    for (int k = 0; k < nc; ++k) {
        const Vec3 &a = cols[size_t(k)].at;
        SolverBond &s = bonds[size_t(k)];
        s.centroid = {a.x, a.y, a.z}, s.nodes[0] = 0, s.nodes[1] = uint32_t(k + 2);
        SolverBond &t = bonds[size_t(nc + k)];
        t.centroid = {a.x, a.y + 0.05f, a.z}, t.nodes[0] = 1, t.nodes[1] = uint32_t(k + 2);
    }
    StressProcessor sp;
    StressProcessor::DataParams dp;
    // (NOT equalized, as Blast's ExtStressSolver prepares its chunks: that sets every node to the masses' geometric mean -- fair for a
    //  wall of like chunks, but here it made the 60 t tree weigh what a column of wood does, ~0.8 kg, and every bond carried nothing)
    dp.equalizeMasses = false;
    dp.centerBonds = false;     // (the bonds where the wood is, not halfway between the centres)
    sp.prepare(nodes.data(), uint32_t(nodes.size()), bonds.data(), uint32_t(bonds.size()), dp);
    // GRAVITY, as Blast loads it: every node that has mass accelerated down by g; the bonds' impulses hold it up
    std::vector<AngLin6> vel(nodes.size()), imp(bonds.size());
    for (size_t k = 0; k < nodes.size(); ++k) {
        vel[k].ang = {0.0f, 0.0f, 0.0f};
        vel[k].lin = {0.0f, nodes[k].mass > 0.0f ? -g : 0.0f, 0.0f};
    }
    for (AngLin6 &f : imp) f.ang = {0.0f, 0.0f, 0.0f}, f.lin = {0.0f, 0.0f, 0.0f};
    StressProcessor::SolverParams sparams;
    sparams.maxIter = 400;
    sparams.tolerance = 1.0e-6f;
    out.iterations = sp.solve(imp.data(), vel.data(), sparams);
    // THE STRESS IN EACH COLUMN'S WOOD -- ExtStressSolver::calcSolverBondStresses: the linear impulse along the bond's
    // normal (up, stump to column) over its area is tension (+) or compression (-); across it, shear; the moment's bend
    // over the nodes' spacing (stump centre to column) adds to the normal stress
    const float nodeDist = kStumpDepthM;
    for (int k = 0; k < nc; ++k) {
        const AngLin6 &f = imp[size_t(k)];
        const float area = std::max(1.0e-4f, cols[size_t(k)].areaM2);
        const float nl = f.lin.y;   // (the normal is up)
        float sN = nl / area;
        float sS = std::sqrt(std::max(0.0f, f.lin.x * f.lin.x + f.lin.y * f.lin.y + f.lin.z * f.lin.z - nl * nl)) / area;
        const float twist = std::fabs(f.ang.y) / area;
        const float bend = std::sqrt(std::max(0.0f, f.ang.x * f.ang.x + f.ang.y * f.ang.y + f.ang.z * f.ang.z - f.ang.y * f.ang.y)) / area;
        sS += twist * 2.0f / nodeDist;
        sN += std::copysign(bend * 2.0f / nodeDist, sN);
        if (sN > out.maxTensionPa) out.maxTensionPa = sN, out.worst = k;
        if (-sN > out.maxCompressionPa) out.maxCompressionPa = -sN;
        out.maxShearPa = std::max(out.maxShearPa, sS);
    }
    out.ok = true;
    return out;
}

}  // namespace v2
