// websub.cpp -- voxelbit-web.exe, the game browser's helper processes (platform/webpanel.h): Chromium runs its renderer,
// GPU and utility processes as copies of this exe, which only hands itself to CEF. Built beside v1.exe when external/cef is
// there (CMakeLists).
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "include/cef_app.h"

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    CefMainArgs args(instance);
    return CefExecuteProcess(args, nullptr, nullptr);
}
