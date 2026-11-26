// voxelbit-crash.exe -- SENDS A PLAYER'S CRASH REPORT THE MOMENT THE GAME DIES (user 2026-11-25: "can you make it where
// when the game crashes the first time it gets sent?"). The dying game starts this (crashlog.h report() ->
// crashlogAfterReport -> platform/crashsend.cpp startSender) with one argument, the context line ("gpu ...|map ..."),
// and it posts what crash.log gained to the VPS and exits. No window, no Falcor: crashsend.cpp and WinHTTP only.
// A separate exe and not the game itself: the launcher reads a running voxelbit.exe as "the game is already running".
#include <windows.h>
#include <shellapi.h>

#include <string>

#include "platform/crashsend.h"

#pragma comment(lib, "shell32.lib")

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::string about;
    if (argv && argc >= 2) {
        const int n = WideCharToMultiByte(CP_ACP, 0, argv[1], -1, nullptr, 0, nullptr, nullptr);
        if (n > 1) {
            about.resize(size_t(n - 1));
            WideCharToMultiByte(CP_ACP, 0, argv[1], -1, about.data(), n, nullptr, nullptr);
        }
    }
    if (argv) LocalFree(argv);
    return v2::crashSenderMain(about);
}
