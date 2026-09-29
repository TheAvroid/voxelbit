// Does the windowed loading screen stay alive, and on top, while the game's
// window belongs to a thread that pumps nothing? (user 2026-09-28: "the
// voxelbit loading screen shows, but then the white loading screen pops up".)
//
// Run with no arguments: it re-launches itself on a NEW, HIDDEN DESKTOP, so
// nothing appears on the user's screen, and prints what the child saw.
//
// The child: the splash in --loading-window mode, then a captioned "game"
// window on the main thread, which then SLEEPS for 8 s without pumping -- as
// the real main thread does while it loads. A watcher thread pings the splash
// every 500 ms (SendMessageTimeout WM_NULL, 250 ms) and checks that it sits
// directly above the game in the z-order.
//
// cl /nologo /std:c++20 /EHsc /O2 /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I engine\src
//    engine\tests\splash_hang_probe.cpp /Fe:splash_hang_probe.exe
#include "platform/splash.h"

#include <cstdio>
#include <cstring>

static int child(const char *dir, bool owned) {
    v2::Splash::get().start(dir, /*windowed=*/true, 1280, 720);
    Sleep(500);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"fakeGame";
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    RegisterClassW(&wc);
    HWND game = CreateWindowExW(0, wc.lpszClassName, L"fake game", WS_OVERLAPPEDWINDOW, 100, 100, 1280, 760,
                                nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(game, SW_SHOW);
    SetForegroundWindow(game);
    // --owned: what the splash USED to do -- the game's window as its owner.
    // The probe should fail this way; that is how it is known to measure.
    if (owned) {
        Sleep(100);
        if (HWND sp = FindWindowW(L"voxelbitSplash", nullptr))
            SetWindowLongPtrW(sp, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(game));
    }

    // ANOTHER PROGRAM'S WINDOW OVER THE GAME'S -- Chrome, in the user's
    // splash.log. Its own thread, pumping, shown after the game so it sits
    // above it. "Just above the game" put the splash UNDER this one.
    std::atomic<bool> otherQuit{false};
    std::thread other([&] {
        WNDCLASSW oc = {};
        oc.lpfnWndProc = DefWindowProcW;
        oc.hInstance = GetModuleHandleW(nullptr);
        oc.lpszClassName = L"otherApp";
        RegisterClassW(&oc);
        HWND ow = CreateWindowExW(0, oc.lpszClassName, L"other app", WS_OVERLAPPEDWINDOW, 150, 150, 900, 600,
                                  nullptr, nullptr, oc.hInstance, nullptr);
        ShowWindow(ow, SW_SHOW);
        SetWindowPos(ow, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        MSG om;
        while (!otherQuit) {
            while (PeekMessageW(&om, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&om);
            Sleep(10);
        }
        DestroyWindow(ow);
    });
    Sleep(200);

    int alive = 0, dead = 0, above = 0, below = 0;
    std::thread watch([&] {
        for (int k = 0; k < 16; ++k) {
            Sleep(500);
            HWND sp = FindWindowW(L"voxelbitSplash", nullptr);
            DWORD_PTR r = 0;
            if (sp && SendMessageTimeoutW(sp, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 250, &r)) ++alive;
            else ++dead;
            // ON TOP BY ITS OWN TOPMOST BIT, and visible -- see splash.h's
            // note on why "just above the game" was the wrong test.
            if (sp && IsWindowVisible(sp) && (GetWindowLongW(sp, GWL_EXSTYLE) & WS_EX_TOPMOST)) ++above;
            else ++below;
        }
    });
    Sleep(8000);   // THE LOAD: this thread pumps nothing
    watch.join();
    otherQuit = true;
    other.join();
    std::printf("splash responsive %d/16, visible and topmost %d/16\n", alive, above);
    std::fflush(stdout);
    v2::Splash::get().finish();
    MSG m;
    for (int k = 0; k < 60; ++k) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(16);
    }
    return (dead == 0 && below <= 1) ? 0 : 1;
}

int main(int argc, char **argv) {
    const char *dir = "C:/voxelbit/engine/assets/loading";
    if (argc > 1 && std::strcmp(argv[1], "--child") == 0) return child(dir, argc > 2);
    // THE PARENT: a hidden desktop, and itself again on it.
    HDESK desk = CreateDesktopW(L"vbSplashProbe", nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk) { std::printf("CreateDesktop failed %lu\n", GetLastError()); return 2; }
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string cmd = std::string("\"") + exe + "\" --child" + (argc > 1 ? " --owned" : "");
    STARTUPINFOA si = {};
    si.cb = sizeof(si);
    si.lpDesktop = const_cast<char *>("vbSplashProbe");
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        std::printf("CreateProcess failed %lu\n", GetLastError());
        return 2;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 99;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseDesktop(desk);
    std::printf("child exit %lu -- %s\n", code, code == 0 ? "PASS" : "FAIL");
    return int(code);
}
