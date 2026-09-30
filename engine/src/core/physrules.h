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

namespace v2 {

inline constexpr float kGravity = 9.81f;   // m/s^2, down, for everything

}  // namespace v2
