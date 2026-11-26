// ===========================================================================
// platform/discord.h -- "PLAYING VOXELBIT" ON DISCORD, WITH THE APPLE COVER
// ===========================================================================
//
// (user 2026-11-24: "can I add a game under games I like but it be voxelbit?" -> "now how do I change the cover
//  image" -> made the Discord application "voxelbit", id 1574959913426227380, its Rich Presence art asset `cover` =
//  website/icon-512.png)
//
// Discord Rich Presence over Discord's local pipe (\\.\pipe\discord-ipc-N) -- no SDK, no DLL, nothing to ship or
// license. One thread of its own: it finds Discord, says hello with the application id, sets the activity (the
// place, "Exploring", the time since the launch, the cover) and holds the pipe open; Discord clears it when the pipe
// closes, which is when the game exits. Discord not running = nothing happens (it looks again every 20 s).
// The frame never waits on it. V2_DISCORD=0 turns it off.
// ---------------------------------------------------------------------------
#pragma once

#include <string>

namespace v2 {

// Start (once) showing `details` (the place, e.g. "North Cascades") and `state` (e.g. "Exploring") on the player's
// Discord. Empty strings are left out. Later calls change what is shown.
void discordPresence(const std::string &details, const std::string &state);

}  // namespace v2
