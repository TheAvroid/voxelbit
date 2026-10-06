// ---------------------------------------------------------------------------
// args.h -- the command line, read into Options.
//
// One TABLE of flags (platform/args.cpp), not the else-if chain it replaced
// on 2026-10-04: that chain had reached MSVC's nesting ceiling (C1061 at 128
// links), so new flags were being parked in front of it and in two helper
// functions just to keep it compiling. A flag is now one row, wherever it
// reads best, and `--help` lists every row.
// ---------------------------------------------------------------------------
#pragma once

#include <string>

namespace v2 {

struct Options;

// false: stop -- --help was asked for, or an argument was wrong (and said so).
bool parseArgs(int argc, char **argv, Options *o, bool *vulkan, bool *debugLayer);

void usage();

// THE SETTINGS MENU, REMEMBERED (user 2026-10-05: "make sure that the game
// remembers the players settings upon playing again"). %LOCALAPPDATA%\
// voxelbit-settings.txt, beside the window placement. Read BEFORE parseArgs, so
// a flag on the command line still wins; written by ForestApp::saveSettings.
// Skipped under --background / --out, so a headless test never sees what the
// player chose and never overwrites it.
std::string settingsFile();
void loadSettings(int argc, char **argv, Options *o);

}  // namespace v2
