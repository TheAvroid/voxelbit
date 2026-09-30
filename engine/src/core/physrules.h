// ===========================================================================
// core/physrules.h -- THE ONE RULE OF GRAVITY AND MOMENTUM
// ===========================================================================
//
// (user 2026-09-30: "there should be a rule that all objects in the game all
//  follow the same rules of gravity/phyiscs", then, asked which: "I want all
//  things to carry momentum as the object falls. momentum needs to be a
//  standing rule in physics" and 9.81 m/s^2, real gravity.)
//
// EVERY THING THAT FALLS FALLS BY THIS. The PhysX scene (felled trees, chunks,
// chips, rocks, dead animals' pieces), the player, arrows, bullets, a leaping
// fish, a spark, an animal walked off a ledge -- one constant, applied the
// same way: velocity gains kGravity every second it is in the air, and nothing
// takes it away again. That IS the momentum: no terminal speed, no fall
// damping, no per-object multiplier. A long fall keeps winding up until it
// lands.
//
// Before this there were six gravities: PhysX and the player at 20 (the
// player's ramping to many times that), arrows 17, fish 16.5, sparks 8.5 and
// bullets 0, plus a 10.2 lift that only felled trunks got.
//
// NOT GRAVITY, AND SO NOT HERE: smoke and gas rise (buoyancy), an arrow in
// water is buoyed (kArrowWaterG), the fly mode and the dead player's drift are
// the player's own controls, and flyers (birds, insects) are flying.
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>

namespace v2 {

inline constexpr float kGravity = 9.81f;   // m/s^2, down, for everything

// ---------------------------------------------------------------------------
// ...AND BUOYANCY (user 2026-09-30). The Earth pass also brought air drag, a
// human-scale player and real animal speeds; the user kept only buoyancy and
// the bullets' real muzzle speeds ("restore everything else"). So there is NO
// air drag anywhere: a fall still winds up for as long as it lasts. Water is
// the only thing that holds a body back, and it lifts by density.
// ---------------------------------------------------------------------------
inline constexpr float kWaterDensity = 1000.0f;   // kg/m^3

// WHAT THINGS ARE MADE OF, kg/m^3.
inline constexpr float kDensityStone = 2600.0f;   // granite
inline constexpr float kDensityWood = 750.0f;     // green conifer / oak
inline constexpr float kDensitySoil = 1500.0f;    // dry earth
inline constexpr float kDensityFlesh = 1050.0f;   // an animal
inline constexpr float kDensityArrow = 1150.0f;   // an aluminium shaft with a steel head -- it sinks, slowly

// QUADRATIC WATER DRAG as an acceleration, a = -k |v| v, with
// k = rho_water * Cd * A / (2 m). A body is taken as a rough lump: A = V^(2/3).
inline float waterDragK(float massKg, float densityKgM3, float cd = 1.0f) {
    if (massKg <= 0.0f || densityKgM3 <= 0.0f) return 0.0f;
    const float v = massKg / densityKgM3;
    const float a = std::cbrt(v) * std::cbrt(v);
    return 0.5f * kWaterDensity * cd * a / massKg;
}

}  // namespace v2
