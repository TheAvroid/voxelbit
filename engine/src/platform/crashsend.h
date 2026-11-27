// ===========================================================================
// platform/crashsend.h -- PLAYERS' CRASH REPORTS COME HOME
// ===========================================================================
//
// (user 2026-11-25: "I want you to send players crash reports to me")
//
// crash.log (platform/crashlog.h) is written beside the exe when the game dies, and until now it stayed on the
// player's PC. A crashed process is no place to open a network connection, so the report goes on the NEXT launch:
// what crash.log gained since the last report (crash.sent beside it keeps the byte offset) is POSTed to
// https://update.voxelbit.net/crash -- the VPS (cloud/crash/crashd.py) keeps each report as a file in /srv/crashes, and
// tools/crash_fetch.py copies the new ones to C:/voxelbit/crashes. (user: "can you just send it over through my vps?")
//
// Only text: the .dmp files stay on the PC (megabytes, and they hold memory). The player's Windows user name, PC name
// and profile path are replaced before it leaves. One background thread, never the frame's.
// On for the players' game (--player-saves); V2_CRASH_REPORTS=0 off, =1 on in any run (for testing).
// ---------------------------------------------------------------------------
#pragma once

#include <string>

namespace v2 {

// Send what crash.log gained since the last report, if anything. `about` is a line or two of context (the GPU, the
// place) put at the top of the report.
void crashReportsSend(const std::string &about);

// SENT THE MOMENT IT CRASHES (user 2026-11-25: "can you make it where when the game crashes the first time it gets
// sent?"): crashlog.h's report() calls crashlogAfterReport() once crash.log is written, and crashReportsArm sets it to
// start voxelbit-crash.exe (platform/crash_host.cpp, beside the game) -- a separate process, so the send does not depend
// on the dying one, and not a copy of the game (the launcher would take a running voxelbit.exe for "already running").
// Started once a run, no window. If it cannot send (offline), the next launch's crashReportsSend still does.
void crashReportsArm(const std::string &about);
void (*&crashlogAfterReport())();

// ONE REPORT, NOW, WAITED FOR (the self-test's summary -- main.cpp, --diagnose): scrubbed as every report is, POSTed to
// the same place. `body` must start "voxelbit crash report" (the server takes nothing else). True when it arrived.
bool crashReportPost(const std::string &body);

// voxelbit-crash.exe's whole job: wait a moment, send what crash.log gained (the same lock and crash.sent as the game's)
int crashSenderMain(const std::string &aboutLine);

}  // namespace v2
