// ---------------------------------------------------------------------------
// compass.h -- THE COMPASS ABOVE THE COORDS (user 2026-11-22: "when turning on coordinates add a sleek compass at the
// top... put it above the coords. make it modern using the modern text"), laid out once for both of its draws:
//   * the ticks and letters as quads for Compass.ps.slang, which INVERTS what is under them exactly as the crosshair's
//     ring does (user, the same day: "can you make the font match the circle color? dynamic") -- drawCompassPass;
//   * the N, which stays the settings switches' off red (user: "same red in the ui switches when off") -- app_gui.cpp.
// One layout, so the two can never drift apart.
// ---------------------------------------------------------------------------
#pragma once

#include <vector>

struct ImFont;

namespace Falcor {
class RenderContext;
class Device;
class Fbo;
}

namespace v2 {

struct CompassQuad {
    float x0, y0, x1, y1;   // screen px
    float u0, v0, u1, v1;   // the font atlas's (a letter), unused for a tick
    float a;                // how strongly it inverts (the ends fade)
    bool solid;             // a tick: filled, no atlas
    bool north;             // the N: drawn red by ImGui, not inverted
};

// Every tick and letter quad for a heading (degrees, 0 = north, 90 = east -- ForestApp::yaw_), centred at cx with its
// letters' tops at top; U = the HUD's scale (noticeUi_). Returns the y under the ticks
float compassLayout(float cx, float top, float U, float yaw, ImFont *face, std::vector<CompassQuad> *out);

// The inverting draw of every quad but the N's (one full-screen pass cut to the strip). False when it could not run
// (no font atlas yet): app_gui then draws the whole compass itself. Sets gCompassInverted for this frame
bool drawCompassPass(Falcor::Device *device, Falcor::RenderContext *ctx, Falcor::Fbo *target, float yaw, float U,
                     ImFont *face, bool on);
extern bool gCompassInverted;

}  // namespace v2
