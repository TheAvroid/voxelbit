#pragma once
// ---------------------------------------------------------------------------
// obsrec.h -- THE RECORD KEY DRIVES OBS (user 2026-11-22: "I want to import a new video recording... as ours doesnt work
// great" -> "Drive OBS from the game"; ours was "choppy / stutters" and "slows the game down"). OBS Studio stays its own
// program (GPL -- nothing of it is linked in); the game talks to it over obs-websocket v5, the remote control built into
// OBS 28+, on 127.0.0.1. Enter / F9 (ForestApp::toggleRecording) asks it to record a "voxelbit" scene holding a Game
// Capture of this window, and again to stop -- OBS records with its own NVENC encoder, off the game's frame.
// V2_RECORDER=builtin brings back the old in-game recorder (platform/recorder.h). The work runs on a thread of its own.
// ---------------------------------------------------------------------------
#include <string>

namespace v2 {
namespace obsrec {
bool enabled();                // OBS is the recorder (not V2_RECORDER=builtin)
void toggle(void *gameHwnd);   // start (or stop) OBS recording this window -- returns at once, the work is on a thread
bool active();                 // OBS is recording (as last confirmed)
bool busy();                   // a start or stop is still being sent
std::string takeMessage();     // a new line for the screen ("OBS: recording", "OBS: saved ...") -- empty when none
std::string takeSaved();       // a finished take's file, once (for the game's video editor) -- empty when none
void shutdown();               // the game is closing: a take still running stopped, and the OBS THIS GAME started closed
}   // namespace obsrec
}   // namespace v2
