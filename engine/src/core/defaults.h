// ---------------------------------------------------------------------------
// defaults.h -- the settings v2 starts with.
//
// GENERATED FILE. Everything below is rewritten wholesale by "Bake as
// default" in the in-viewer settings menu (Y), so hand edits survive only
// until the next bake -- but hand edits are perfectly fine, the format is just
// constants and the file is checked in.
//
// The point of it is that the settings menu and the command line stop being
// separate universes: fly around, tune the picture until it looks right, bake,
// rebuild, and the thing you tuned is what v2 opens with.
// ---------------------------------------------------------------------------
#pragma once

namespace v2 {
namespace defaults {

constexpr float kScale = 1.00f;
constexpr int kDepth = 6;   // 3 on 2026-10-07 only (with [\] toggling 6/3); 6 again 10-08 (user: "make the bounces 6 by default and remove it from the \")
constexpr int kMovingDepth = 4;
constexpr float kExposure = 0.500f;
constexpr float kShadowLift = 0.350f;
constexpr float kSpeed = 4.97f;   // (a quarter off for an hour on 2026-10-18, then back: "return the running/walking speed of the player back to what it was")
constexpr float kSensitivity = 0.087f;   // user 2026-10-04: "make 0.087 sensitivty the default and put the slider half way"
constexpr float kEye = 2.00f;
constexpr float kFov = 90.0f;
constexpr float kSunAz = 6.9f;
constexpr float kSunEl = 24.0f;
constexpr int kWidth = 3820;
constexpr int kHeight = 1990;
constexpr int kTrees = 900;
constexpr float kTimeOfDay = 0.333333f;  // 08:00 (user 2026-11-19: "can you make the start time 8am" -- was 06:30, 08:30, 06:20, 09:00, 08:00)
constexpr float kCycleSpeed = 1.00f;
constexpr bool kAtmosphere = true;

// HOW DARK THE NIGHT IS, as a multiplier over the moon's key light and the
// airglow floor together. 1.00 is the night v2 has always rendered; below it
// the wood goes dark, and 0 is the black the scattering model on its own
// actually implies. Menu row "Night brightness", or --night-brightness.
constexpr float kNightBrightness = 1.00f;

// The three settings added on 2026-09-06, all OFF so that every screenshot and
// every tuning decision taken before that date still reproduces exactly. Turn
// them on here, or with --blue-noise / --auto-exposure / --bloom, or from the Y
// menu (blue noise only -- the other two are command line and bake) and bake.
constexpr bool kBlueNoise = false;
constexpr bool kAutoExposure = false;
constexpr float kBloom = 0.0f;

// HOW LOUD THE WOOD IS, as a master gain over the ambience bed -- what
// actually reaches the voice is this times the canopy closure at your feet.
// 1.00 is the bed at the level it was baked; a quarter of that is a
// background rather than a foreground, and it is where the Volume slider
// sits at its MIDPOINT. Menu row "Volume", or --ambience.
constexpr float kAmbience = 0.278f;   // (0.25 until 2026-11-19 -- see kVolume below)
// THE AUDIO SLIDERS EACH IN THEIR MIDDLE AT TODAY'S LEVELS (user 2026-11-19: "make all of the audio sliders in the middle but
// keep the current values"): the user's saved levels -- master 0.556, ambient 0.278, effects 1.111 (footsteps 0.500, see
// kFootsteps) -- are the defaults, and each [Y] slider runs 0 to twice its default, so that level sits in the middle
constexpr float kVolume = 0.556f;
// THE EFFECTS' MIDDLE AT 0.80 (user 2026-12-08: "make it .80 of the default sound effect slider" + "but make that default
// so it should be in the middle"; 1.111 until then) -- the slider runs 0..1.6, so 0.80 sits in its middle
constexpr float kSfx = 0.80f;
// THE FOOTSTEPS' LEVEL (user 2026-09-30: "make the default footstep sound set to
// 0.25. then make it half way on the slider") -- a gain over the footfalls on
// top of the SFX bus; the Footsteps slider runs 0 to twice this, so the default
// sits in the middle of the track, as the Ambient one does. --footsteps.
// ...0.50 SINCE 2026-11-19 (user: "make the footsteps in the middle of the bar.... but keep the current sound... the defaults
// should be set to the middle of the slider. but whatever the current footsteps sound is.. keep it that way"): the user's
// saved level was 0.500 -- the slider's END on the 0..0.5 track -- so the default is that level and the track 0..1.0
constexpr float kFootsteps = 0.50f;

// HOW MUCH THE THING IN YOUR HAND MOVES as you walk -- a gain over the
// stride and the breath in render/helditem.h, not a speed and not a shape.
// 1.00 is the look those constants describe, so 2.00 is twice it; 0 nails
// the tool to its pose for a reference screenshot. No menu row -- this one
// is --hand-sway and a bake, as kBloom and kAutoExposure are.
constexpr float kHandSway = 2.00f;

}  // namespace defaults
}  // namespace v2
