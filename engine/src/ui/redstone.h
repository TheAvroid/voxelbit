// =====================================================================================================================
// REDSTONE.BAT'S RIG (user 2026-12-12: "make me a redstone.bat. give me a flat white voxel platform. give me light grey 1
// meter x 1 meter grid lines. install it with blink. put the bitclients lever object and connect it to red wire. when the
// red wire is off, its diffuse, when its on it is emmissive. also dont make the signal [instant] when it travels down the
// line. make it travel correctly" + "also find my lightbulb.vox file and put it at the end of the redstone wire").
//
// The deck (World::buildStage -- the asset editor's white floor, its rules light grey under V2_REDSTONE) with, on one row
// of its 1 m cells: BitClient's lever (bitclient/vox/lever.vox -- its stone base, its wooden handle tilted 40 degrees one
// way when off and the other when on), a wire of 2-voxel-wide red dust one cell after another, and the user's lightbulb
// (source/wip/technology/lightbulb.vox) at its far end. All of it flyer models in the deck's kit slots -- ForestApp::
// publishRedstone (ui/app_redstone.cpp); the lever is flipped by a click on it, left or right (redstoneClick).
//
// THE SIGNAL TRAVELS: one wire piece a redstone tick (0.1 s, V2_REDSTONE_TICK), out from the lever -- and when the lever
// goes off the power drains down the line the same way, piece by piece. A powered piece is drawn with the LIT wire model,
// whose one colour is in the tracer's emitter table (glows); an unpowered one with the dull model (diffuse). The bulb's
// glass glows while the last piece is powered.
// =====================================================================================================================
#pragma once

#include <cstdint>
#include <vector>

namespace v2 {

struct RedstoneRig {
    bool tried = false, built = false;
    // the models (flyer indices) -- wire pieces by length: [0] the lever's 2-voxel stub, [1] a whole 1 m cell, [2] the
    // 4-voxel stub into the bulb's cell
    int leverBase = -1, leverHandle = -1, bulbOff = -1, bulbOn = -1;
    int wireOff[3] = {-1, -1, -1}, wireOn[3] = {-1, -1, -1};
    // their sizes in voxels, world axes (x across, y up, z along)
    int baseX = 0, baseY = 0, baseZ = 0, handleX = 0, handleY = 0, handleZ = 0, bulbX = 0, bulbY = 0, bulbZ = 0;
    uint8_t wireOnMtl = 0, bulbOnMtl = 0;
    // the state
    bool leverOn = false, bulbLit = false;
    float handleAngle = 0.7f;            // radians about world z; + = toward -x (off), - = toward the wire (on)
    std::vector<uint8_t> powered;        // one per wire piece, lever end first
    double tickAcc = 0.0, lastT = -1.0;  // the signal's clock
    double flipAt = -1.0;                // V2_REDSTONE_FLIP_AT: a headless look flips the lever itself (s after the build)
    double builtT = 0.0;
};

}  // namespace v2
