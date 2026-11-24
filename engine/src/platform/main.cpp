// ---------------------------------------------------------------------------
// v2 -- an endless voxel pine forest, path traced on NVIDIA Falcor.
//
//   The world is 10 cm voxels, the same grid the pine_1..9 assets are authored
//   on, so a trunk stands in ground made of the same lattice it is. The terrain
//   is a height field evaluated as a pure function of position and meshed to
//   its exposed faces only -- interior voxels never become geometry. You walk
//   it as a person: 20 voxels to the eye, gravity, a jump, and a head bob.
//
//   WHAT IS NEW IS THE PIPELINE, and nothing else. The world, the walk, the
//   day/night clock, the sky, the BSDFs and the integrator are v2's, carried
//   across with their numbers untouched. What changed is that the renderer
//   underneath them stopped being an OptiX pipeline and became one compute
//   shader doing inline ray tracing.
//
//   THAT IS THE WHOLE POINT OF THIS ENGINE. OptiX is built for offline
//   rendering, and it shows in the shape it forces on a game: a shader binding
//   table that has to be allocated, published and kept in step with what is
//   resident; a device artefact on disk that has to match the exe field for
//   field or the next launch dies with an illegal address; a continuation stack
//   sized for the deepest path any thread might take. None of that is about
//   drawing a forest. Under DXR inline ray tracing there is no table, no
//   separate artefact, and no stack -- the path loop is an ordinary loop in an
//   ordinary kernel, and a ray is a call. See shaders/Trace.cs.slang.
//
// Run with no --out to walk around; with --out to render one frame and exit.
// Scene, camera and sun are all reproducible from --seed.
// ---------------------------------------------------------------------------
// The include list every ForestApp unit shares -- see platform/app_unit.h.
// V2_MAIN_UNIT: the few things a header may DEFINE only once -- blink's
// __blink_release (livereload.h) and the NRC SDK's VerifySignature (nrcsdk.h).
#define V2_MAIN_UNIT 1
#include "platform/app_unit.h"
#include "platform/args.h"   // the flags -- one table, see args.cpp
#include "platform/license.h"   // the bought key -- see LicenseUnlock
#include <setupapi.h>
#pragma comment(lib, "setupapi.lib")
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <cstring>
#include <cstdio>
#include <ctime>
#pragma comment(lib, "dxgi.lib")

// D3D12 reads this out of the PROCESS IMAGE before anything of ours runs, so it
// has to be exported from the executable and cannot live inside Falcor.dll.
// Without it the redistributable D3D12 runtime beside the exe is ignored, the
// OS one is used instead, and Falcor says so at startup.
FALCOR_EXPORT_D3D12_AGILITY_SDK

using namespace v2;


// ---------------------------------------------------------------------------
// RUN ON THE DISCRETE GPU OF A HYBRID LAPTOP.
//
// (user 2026-09-24: a friend's Ryzen 5 7535HS laptop -- Radeon integrated
// graphics AND an RTX 4050 -- died at start-up with "v2: string pointer is
// null".) Windows lists the integrated GPU first on these machines, Falcor
// takes adapter 0 by default, and this engine is NVIDIA-only. These two
// exported symbols are the drivers' documented opt-in: the NVIDIA and AMD
// switchable-graphics drivers both look for them in the EXE and hand it the
// high-performance GPU. main() also picks the NVIDIA adapter explicitly below,
// because the symbols steer the driver, not Falcor's own enumeration.
// ---------------------------------------------------------------------------
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

// ---------------------------------------------------------------------------
// IS THIS A HYBRID LAPTOP -- an NVIDIA GPU beside another one, on a machine
// with a battery?
//
// NOT "does the NVIDIA GPU drive a display", which was the first version and
// never fired on the laptop it was written for: NvOptimusEnablement (above)
// makes Optimus hand this process a DXGI view in which the NVIDIA adapter OWNS
// the panel's output, so the one question that should have told them apart
// answers "desktop". What does tell them apart:
//   * a second HARDWARE adapter that is not NVIDIA -- the integrated GPU. A
//     laptop switched to "dGPU only" (a MUX) hides it, and there the NVIDIA GPU
//     really does drive the panel, so that laptop correctly answers no;
//   * a system battery -- which a desktop that simply has its CPU's iGPU
//     enabled in the BIOS does not have.
// Plain system DXGI, because this runs BEFORE Streamline is started. The
// Microsoft Basic Render Driver (0x1414) and software adapters do not count.
// ---------------------------------------------------------------------------
// -- WINE / PROTON ------------------------------------------------------------
// Wine's ntdll exports wine_get_version; Windows' never has. The one test every
// Wine-aware Windows program uses -- see the minimised-window rule in main().
static bool runningUnderWine() {
    const HMODULE nt = GetModuleHandleA("ntdll.dll");
    return nt && GetProcAddress(nt, "wine_get_version") != nullptr;
}

static bool isHybridLaptop() {
    SYSTEM_POWER_STATUS ps{};
    const bool battery =
        GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128u && ps.BatteryFlag != 255u;
    if (!battery) return false;
    IDXGIFactory1 *fac = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&fac))))
        return false;
    bool nvidia = false, other = false;
    IDXGIAdapter1 *ad = nullptr;
    for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        ad->GetDesc1(&d);
        if (d.VendorId == 0x10DEu)
            nvidia = true;
        else if (d.VendorId != 0x1414u && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE))
            other = true;
        ad->Release();
    }
    fac->Release();
    return nvidia && other;
}

// IS THERE AN NVIDIA CARD AT ALL (2026-11-07, the RX 7600 version -- one game for AMD and NVIDIA): Streamline's
// interposer stands in the device and present path for DLSS-G and Reflex, NVIDIA only, so on a PC with only an AMD
// card -- or when --gpu picks the AMD one -- it is not started.
static bool hasNvidiaAdapter() {
    IDXGIFactory1 *fac = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&fac)))) return true;
    bool nvidia = false;
    IDXGIAdapter1 *ad = nullptr;
    for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        ad->GetDesc1(&d);
        if (d.VendorId == 0x10DEu) nvidia = true;
        ad->Release();
    }
    fac->Release();
    return nvidia;
}

// AN NVIDIA DISPLAY ADAPTER IN THE PC, asked of the device manager (SetupAPI) -- NOT of DXGI, because this is asked
// before anything may load dxgi.dll (amdFrameGenRoute)
static bool nvidiaDisplayPresent() {
    static const GUID kDisplayClass = {0x4d36e968, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
    HDEVINFO set = SetupDiGetClassDevsW(&kDisplayClass, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return true;   // cannot tell: assume the usual (NVIDIA) route
    bool nv = false;
    SP_DEVINFO_DATA dev{};
    dev.cbSize = sizeof(dev);
    for (DWORD i = 0; !nv && SetupDiEnumDeviceInfo(set, i, &dev); ++i) {
        wchar_t ids[1024] = {};
        if (SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_HARDWAREID, nullptr, reinterpret_cast<BYTE *>(ids),
                                              sizeof(ids) - sizeof(wchar_t), nullptr))
            nv = std::wcsstr(ids, L"VEN_10DE") != nullptr;
    }
    SetupDiDestroyDeviceInfoList(set);
    return nv;
}

// THE AMD ROUTE (2026-11-07, AMD frame generation): AMD's frame-generation swap chain crashed on its first present
// under ReShade (app/dxgi.dll, the RTX 40 frame-generation unlock -- tested on the 4070: with ReShade, an access
// violation in the first Present; the same build without it, running). So on this route the SYSTEM dxgi.dll is
// loaded by full path before anything asks for "dxgi.dll" -- every later request by that name gets it, and ReShade
// never loads. dxgi.dll, d3d11.dll, MFPlat, MFReadWrite and NRC_D3D12 are delay-loaded (CMakeLists) for exactly this:
// each would otherwise pull ReShade's dxgi.dll in before main(). Decided from the raw command line, before
// parseArgs and before the MFG unlock's D3D11 device below: --fsr-fg forces it; --no-fsr-fg, --no-fsr, --sl and
// --vulkan rule it out; --gpu amd/intel picks it; otherwise it is a PC with no NVIDIA card.
static bool amdFrameGenRoute(int argc, char **argv) {
    std::string gpu;
    bool force = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--no-fsr-fg" || a == "--no-fsr" || a == "--sl" || a == "--vulkan") return false;
        if (a == "--fsr-fg") force = true;
        if (a == "--gpu" && i + 1 < argc) gpu = argv[i + 1];
    }
    if (force) return true;
    if (gpu == "amd" || gpu == "radeon" || gpu == "intel" || gpu == "arc") return true;
    if (!gpu.empty()) return false;
    return !nvidiaDisplayPresent();
}
static bool g_amdRoute = false;

// THE RTX 4050 SETTINGS, BUILT IN (user 2026-11-07: "include the 4050.bat as well into the game for the 4050 card"):
// 4050.bat's memory cuts (memory low-spec-4050-bat -- the friend's 6 GB laptop crashed at the load peak without them),
// applied by the game itself when the GPU it draws on is an RTX 4050 -- the installed game, player.bat, all of them.
// An env var already set, or a flag given on the command line, wins (4050.bat still sets the same ones).
static void apply4050Settings(Options &o, int argc, char **argv) {
    auto given = [&](const char *flag) {
        for (int i = 1; i < argc; ++i)
            if (std::strcmp(argv[i], flag) == 0) return true;
        return false;
    };
    static const char *kEnv[][2] = {
        {"V2_DRED", "1"},           {"V2_NO_GMESH", "1"},         {"V2_LOW_VRAM", "1"},
        {"V2_FLYER_DRAIN", "32"},   {"V2_TREE_RADIUS", "1200"},   {"V2_TREE_SLOTS", "1048576"},
        {"V2_SHRUB_RADIUS", "300"}, {"V2_ROCK_RADIUS", "1230"},   {"V2_FLOWER_RADIUS", "90"},
        {"V2_MUSHROOM_RADIUS", "100"},
    };
    for (const auto &e : kEnv)
        if (!std::getenv(e[0])) _putenv_s(e[0], e[1]);
    if (!given("--view")) o.view = 8;
    if (!given("--far")) o.farView = 14;
    if (!given("--grass")) o.grass = 0.05f;
    if (!given("--flowers")) o.flowers = 0.25f;
    std::printf("v2: RTX 4050 -- its low-memory settings (view %d, far %d, trees to 1200 m, the lean load)\n", o.view,
                o.farView);
}

// A CARD THAT IS NOT NVIDIA, BUILT IN (user 2026-11-08, the friend's RX 7600 XT: "DEVICE REMOVED 0x887A0006 HUNG" --
// then "I dont want the amd card to use a seperate bat file. everything needs to update on the exe file that he already
// downloaded"). Measured from his game.log against the 4070 on the same map and spawn: AMD's driver asks for ~3.6x the
// acceleration-structure BUILD memory NVIDIA's does (the prime's build buffers 7,951 MB vs 2,216 MB), so the load stood
// at 22.5 GB on a 14 GB budget -- and the automatic lean load only switches on under 7.5 GB of budget (app_load). So on
// any card that is not NVIDIA the game itself turns on, before the device exists:
//   V2_LOW_VRAM + V2_FLYER_DRAIN 32 -- the load hands its build buffers back after every batch (World::addFlyerModel)
//   V2_DRED -- if the GPU still hangs, the crash log names the GPU operation that did not finish (platform/dred.h)
// An env var already set wins; V2_NO_AMD_SAFE=1 skips it all (to compare).
static void applyNonNvidiaSettings(const std::string &name) {
    static const char *kEnv[][2] = {{"V2_LOW_VRAM", "1"}, {"V2_FLYER_DRAIN", "32"}, {"V2_DRED", "1"}};
    for (const auto &e : kEnv)
        if (!std::getenv(e[0])) _putenv_s(e[0], e[1]);
    std::printf("v2: %s is not an NVIDIA card -- the lean load (build buffers handed back as it goes) and the GPU hang "
                "recorder (DRED) are on\n", name.c_str());
}

// --gpu amd|nvidia|intel -> the PCI vendor id; 0 = not a vendor name (an index, or nothing)
static uint32_t gpuPickVendor(const std::string &p) {
    if (p == "amd" || p == "radeon") return 0x1002u;
    if (p == "nvidia" || p == "rtx") return 0x10DEu;
    if (p == "intel" || p == "arc") return 0x8086u;
    return 0u;
}

// -- THE FRAME THREAD ON A FAST CORE, AND NEVER THROTTLED (2026-10-04 pass) --
//
// (user: "keep optimizing the hitches ... we're looking for smooth experience")
// The dev machine's 14700K is hybrid: 8 P-cores (16 threads) and 12 E-cores at
// roughly half the speed. Windows' power throttling (EcoQoS) moves a process
// it judges to be in the background -- minimised, occluded, or simply not the
// one with focus a moment -- onto the E-cores, and the scheduler may park the
// frame thread there anyway while 26 mesh workers fill the machine. Either way
// a frame's CPU half runs at half speed, and with Reflex timing the GPU to the
// CPU that is a bubble the GPU sits in: the "life 15 ms" frames that are
// 0.7 ms on every other frame. Three settings every engine makes:
//   * the process opts OUT of execution-speed throttling (HighQoS always);
//   * the frame thread is asked to run on the most performant cores only
//     (SetThreadSelectedCpuSets -- a preference the scheduler keeps, not a
//     hard affinity, and only on a hybrid part);
//   * the frame thread runs one step above normal, so a worker never holds
//     its core for a quantum (the workers are already below normal).
// Threads made later do not inherit the core set or the priority.
// V2_CPU_OLD=1 skips all three, for A/B.
static void tuneFrameThreadCpu() {
    if (std::getenv("V2_CPU_OLD")) return;
    PROCESS_POWER_THROTTLING_STATE pt{};
    pt.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pt.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pt.StateMask = 0;
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pt, sizeof pt);
    THREAD_POWER_THROTTLING_STATE tt{};
    tt.Version = THREAD_POWER_THROTTLING_CURRENT_VERSION;
    tt.ControlMask = THREAD_POWER_THROTTLING_EXECUTION_SPEED;
    tt.StateMask = 0;
    SetThreadInformation(GetCurrentThread(), ThreadPowerThrottling, &tt, sizeof tt);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    ULONG len = 0;
    GetSystemCpuSetInformation(nullptr, 0, &len, GetCurrentProcess(), 0);
    if (!len) return;
    std::vector<uint8_t> buf(len);
    auto *first = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data());
    if (!GetSystemCpuSetInformation(first, len, &len, GetCurrentProcess(), 0)) return;
    BYTE top = 0, low = 255;
    for (ULONG o = 0; o < len;) {
        const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
        if (e->Type == CpuSetInformation) {
            top = (std::max)(top, e->CpuSet.EfficiencyClass);
            low = (std::min)(low, e->CpuSet.EfficiencyClass);
        }
        o += e->Size;
    }
    if (top == low) {   // not a hybrid part: every core is a fast one
        std::printf("v2: frame thread above normal, never throttled\n");
        return;
    }
    std::vector<ULONG> ids;
    for (ULONG o = 0; o < len;) {
        const auto *e = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION *>(buf.data() + o);
        if (e->Type == CpuSetInformation && e->CpuSet.EfficiencyClass == top) ids.push_back(e->CpuSet.Id);
        o += e->Size;
    }
    if (!ids.empty() && SetThreadSelectedCpuSets(GetCurrentThread(), ids.data(), ULONG(ids.size())))
        std::printf("v2: frame thread on the %zu fastest logical cores, above normal, never throttled\n", ids.size());
}

int main(int argc, char **argv) {
    // -- BEFORE ANYTHING ELSE, INCLUDING THE STOPWATCH ------------------
    //
    // A crash that happens during startup is still a crash, and the handler
    // costs one system call to install. See platform/crashlog.h for what it
    // writes and why the WER record on its own was not enough to act on.
    v2::installCrashHandler();
    // -- A PLACE SWITCH WAITS FOR THE OLD GAME TO BE GONE (user 2026-11-23: "typing /smokies... on the loading screen my
    //    game crashed"). switchPlace's relaunch (app_window.cpp) starts this process and then TerminateProcess's itself --
    //    but a process holding ~9 GB of VRAM and a DLSS-G swap chain takes seconds to die, and this one reached
    //    Swapchain::Swapchain in about one: ACCESS_VIOLATION in Streamline's NGX dll (190_E658703.dll + 0x4F765), frame 0,
    //    five times in crash.log since 11-11. So nothing touches the GPU (not even Streamline's preInit) until the old
    //    process has exited -- V2_WAIT_PID is its pid, set by the relaunch, cleared here so a later relaunch sets its own.
    if (const char *wp = std::getenv("V2_WAIT_PID"); wp && *wp) {
        const DWORD pid = DWORD(std::strtoul(wp, nullptr, 10));
        _putenv_s("V2_WAIT_PID", "");
        if (HANDLE h = pid ? ::OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr) {
            const auto w0 = std::chrono::steady_clock::now();
            const DWORD r = ::WaitForSingleObject(h, 30000);
            ::CloseHandle(h);
            std::printf("v2: places -- waited %.0f ms for the old game (pid %lu) to exit%s\n",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count(),
                        (unsigned long)pid, r == WAIT_OBJECT_0 ? "" : " -- GAVE UP after 30 s");
            std::fflush(stdout);
        }
    }
#if V2_LIVE
    v2::startFreezeWatch();   // (blink's game: a freeze leaves its stacks -- crashlog.h)
#endif
    // -- THE AMD ROUTE: the system's dxgi.dll first, so ReShade never loads (see amdFrameGenRoute) ----------------------
    g_amdRoute = amdFrameGenRoute(argc, argv);
    if (g_amdRoute) {
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        LoadLibraryW((std::wstring(sys) + L"\\dxgi.dll").c_str());
    }
    // -- THE FRAME-GENERATION UNLOCK STAYS LOADED (user 2026-11-02: "sometimes when launching run.bat, the window closes
    //    itself and does nothing") -------------------------------------------------------------------------------------
    // (not on the AMD route: no ReShade there, and its D3D11 device would only cost memory)
    // 7 start-up crashes since the MFG Unlock went in (10-30 15:16), all "execute at <no module> + ...498E" in frame 0:
    // the dump's unloaded-module list puts that address inside renodx-mfgunlock.addon64. ReShade loads its add-ons on
    // the first device anyone makes -- NGX's throwaway D3D11 WARP probe -- and UNLOADS them when the last one goes; when
    // that probe is released before Falcor's D3D12 device exists, the add-on's start-up thread wakes in freed code. So
    // a D3D11 device of our own, made first and never released: ReShade's count never reaches 0. A HARDWARE one -- a
    // WARP device of our own was tried first (08:47) and ReShade skips those, unloading at once: one more cycle, not
    // fewer. Only with the add-on beside the exe (no ReShade, no device).
    {
        wchar_t exe[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring addon(exe);
        addon = addon.substr(0, addon.find_last_of(L"\\/") + 1) + L"renodx-mfgunlock.addon64";
        if (!g_amdRoute && GetFileAttributesW(addon.c_str()) != INVALID_FILE_ATTRIBUTES)
            if (HMODULE d3d11 = LoadLibraryW(L"d3d11.dll")) {
                using CreateFn = HRESULT(WINAPI *)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *,
                                                   UINT, UINT, void **, D3D_FEATURE_LEVEL *, void **);
                if (auto create = reinterpret_cast<CreateFn>(GetProcAddress(d3d11, "D3D11CreateDevice"))) {
                    void *keep = nullptr;   // (held for the life of the process, on purpose)
                    create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, 7 /* D3D11_SDK_VERSION */, &keep,
                           nullptr, nullptr);
                }
            }
    }
    // -- NO CONSOLE WINDOW OF ITS OWN (user 2026-10-18: "are you still launching a cmd window when the game loads?";
    //    a friend's PC showed "an error message" -- the installed game's console, full of the log) ----------------
    // The exe is a console program, so started from anything without a console -- a double-click on the installed
    // game, a test run from a tool -- Windows gives it a new console window, the log scrolling in it. Hidden at once
    // when that console is this process's ALONE (one process attached): one it shares -- a terminal someone typed the
    // command into, run.bat's own hidden cmd -- is left as it is. Hiding is not closing: stdout still goes wherever it
    // was going (run.log, a redirect), and nothing is lost.
    {
        DWORD procs[2] = {};
        if (HWND con = GetConsoleWindow(); con && GetConsoleProcessList(procs, 2) == 1) ShowWindow(con, SW_HIDE);
    }
    // ...A WINDOWS PROGRAM SINCE 2026-10-25 (CMakeLists: WIN32_EXECUTABLE -- no console window at all, ever): with nothing
    // redirected (typed into a terminal) the log goes to the terminal that started it, if there is one; a redirect
    // (run.log, player.log, a test's capture) is already this process's stdout and is left alone
    {
        const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
        if ((out == nullptr || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE *f = nullptr;
            freopen_s(&f, "CONOUT$", "w", stdout);
            freopen_s(&f, "CONOUT$", "w", stderr);
        }
    }
    // THE CONSOLE OUTPUT INTO A FILE, WHEN THERE IS NO CONSOLE TO READ (Proton round 3, 2026-10-17):
    // under Wine every "v2 --" startup line and every --stats line went nowhere -- the umu log holds
    // Proton's own lines only -- so DLSS, PhysX and the frame rate could not be read off a Linux run.
    // V2_STDOUT_FILE=<path> sends stdout and stderr there; under Wine with none given, v2-stdout.log
    // beside the exe. Line-buffered, so a killed run keeps every line it printed.
    {
        std::string to;
        if (const char *e = std::getenv("V2_STDOUT_FILE"); e && *e) to = e;
        else if (runningUnderWine()) to = (Falcor::getRuntimeDirectory() / "v2-stdout.log").string();
        // ...AND THE INSTALLED GAME, STARTED BY THE LAUNCHER (2026-11-07, user: "when I hit esc for the esc ui, it lags
        // the game hard. this was on the exe file" -- and that run left no log at all: the launcher starts voxelbit.exe
        // with nowhere for its output to go). Only when nothing else took stdout (rx7600.bat / 4050.bat redirect it
        // themselves): game.log beside the exe, the last run's kept as game.prev.log. Its perf / PERF DROP lines say
        // what the frame rate did and why.
        else {
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring name(exe);
            name = name.substr(name.find_last_of(L"\\/") + 1);
            const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
            const bool noOut = out == nullptr || out == INVALID_HANDLE_VALUE || GetFileType(out) == FILE_TYPE_UNKNOWN;
            if (noOut && _wcsicmp(name.c_str(), L"voxelbit.exe") == 0) {
                const std::filesystem::path dir = Falcor::getRuntimeDirectory();
                std::error_code ec;
                std::filesystem::rename(dir / "game.log", dir / "game.prev.log", ec);
                to = (dir / "game.log").string();
            }
        }
        if (!to.empty() && std::freopen(to.c_str(), "w", stdout)) {
            std::setvbuf(stdout, nullptr, _IOLBF, 1 << 14);
            std::freopen(to.c_str(), "a", stderr);
            std::setvbuf(stderr, nullptr, _IONBF, 0);
        }
    }
    // PROVE IT WORKS, ON DEMAND. A crash reporter that has never reported a
    // crash is a guess; V2_CRASH_TEST=1 faults deliberately here and the run
    // should leave crash.log and a .dmp behind and nothing else. It is an
    // env var rather than a flag so it cannot be reached by accident from the
    // launcher, and it costs one getenv.
    if (const char *ct = std::getenv("V2_CRASH_TEST"))
        if (ct[0] == '1') {
            std::printf("v2: V2_CRASH_TEST -- faulting on purpose\n");
            std::fflush(stdout);
            volatile int *p = nullptr;
            *p = 1;
        }
    v2::loadT0();   // start the stopwatch before anything else -- see loadtrace.h
    tuneFrameThreadCpu();
    Options o;
    bool vulkan = false, debugLayer = false;
    loadSettings(argc, argv, &o);   // the menu as the player left it; flags below still win
    if (!parseArgs(argc, argv, &o, &vulkan, &debugLayer)) return 0;
    if (o.r.width < 8 || o.r.height < 8 || o.r.spp < 1) {
        std::fprintf(stderr, "v2: nonsensical image parameters\n");
        return 1;
    }
    o.scale = clampf(o.scale, 0.10f, 2.0f);

    // FULLSCREEN FOR PLAYERS, A WINDOW FOR THE DEVELOPER -- see
    // Options::fullscreen. The installer names the exe voxelbit.exe; the build
    // tree's is v1.exe, so the file's own name tells the two apart.
    if (!o.fullscreenGiven) {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        const char *base = std::strrchr(self, '\\');
        base = base ? base + 1 : self;
        o.fullscreen = _stricmp(base, "voxelbit.exe") == 0;
    }
    // ...AND THE SAME NAME DECIDES WHICH TOOLS THERE ARE -- see Options::playerBuild.
    if (!o.playerBuildGiven) {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        const char *base = std::strrchr(self, '\\');
        base = base ? base + 1 : self;
        o.playerBuild = _stricmp(base, "voxelbit.exe") == 0;
    }
    if (o.playerBuild) std::printf("v2: the players' build -- no flight, console, day speed or arcade key\n");
    if (o.playerBuild) o.playerSaves = true;   // (see Options::playerSaves)
    // ...AND earth.bat's OWN SETTINGS on the players' game (2026-11-24, "the same earth.bat that I play"): the launcher
    // cannot hand the game an environment, so the ones earth.bat sets that change what is seen are set here
    if (o.playerSaves) {
        static const char *kEarth[][2] = {{"V2_DECK_ALL", "1"}, {"V2_CANOPY_FAR", "1.334"}, {"V2_CANOPY_LOD", "-2"}};
        for (const auto &e : kEarth)
            if (!std::getenv(e[0])) _putenv_s(e[0], e[1]);
        std::printf("v2: the players' saves%s\n", o.playerBuild ? "" : " on the developer's build (earth.bat's keys and commands)");
    }
    // THE KEY IS ASKED FOR AGAIN -- AFTER TEN FREE MINUTES (user 2026-11-05: "let them play for 10 minutes for free.
    // then after 10 minutes, it requires them to buy it/enter a key. similar to how it was before"). The shipped game
    // (voxelbit.exe, or V2_LICENSE_FORCE=1 / new) starts licenseUnlock(): a saved or bought key plays at once, no key
    // plays the trial (license.h kTrialSeconds) and then the 10-24 buy panel holds the world. (11-01..11-05 the sandbox
    // was free and this was never started.)
    {
        char self[MAX_PATH] = {};
        ::GetModuleFileNameA(nullptr, self, MAX_PATH);
        const char *base = std::strrchr(self, '\\');
        base = base ? base + 1 : self;
        const char *force = std::getenv("V2_LICENSE_FORCE");
        // THE GAME IS FREE AGAIN (user 2026-11-06: "update the game on the servers to require no buy panel. it is free
        // now" -- the download is free, no barrier; money comes from cloud play at $10/hr): the shipped voxelbit.exe no
        // longer starts licenseUnlock() -- no trial, no countdown, no buy panel. V2_LICENSE_FORCE=1 / new / panel still
        // show them for a test. Flip kDownloadIsFree to sell the download again.
        // (PAID AGAIN 2026-11-07 -- user: "return the, the player can play for 10 minutes before the buy screen pops up,
        //  where then they use stripe to pay 10 dollars": the 10-minute trial (license.h kTrialSeconds 600) and then
        //  the $10 buy panel, buy.php's Stripe checkout open again)
        constexpr bool kDownloadIsFree = false;
        const bool shipped = (!kDownloadIsFree && _stricmp(base, "voxelbit.exe") == 0) || (force && force[0] == '1');
        // ...and V2_LICENSE_FORCE=new is a NEW CUSTOMER on this PC (gLicenseNewCustomer, tools/launcher-buy-test.lnk)
        v2::gLicenseNewCustomer = force && std::strcmp(force, "new") == 0;
        if (force && std::strcmp(force, "panel") == 0) v2::licenseUnlock().holdForTest();
        else if ((shipped || v2::gLicenseNewCustomer) && !o.background && o.shotPath.empty() && o.shotUi.empty())
            v2::licenseUnlock().start();
        // ...AND THE SAME GAME COUNTS AS A PLAYER ONLINE on the website (onlineTick); V2_ONLINE_FORCE=1 from any build
        const char *onlineForce = std::getenv("V2_ONLINE_FORCE");
        v2::gOnlineOn = ((shipped || v2::gLicenseNewCustomer) && !o.background && o.shotPath.empty() && o.shotUi.empty()) ||
                        (onlineForce && onlineForce[0] == '1');
    }
    // THE PLAYERS' WORLD IS WHOLE (player.bat, 2026-10-11): the WORLD and LIFE boxes are [L]'s, a
    // developer's panel a player cannot open, and their defaults are the wiped world's (all off) --
    // so every layer is on. What the settings file said is kept, and written back as it was
    // (saveSettings), so a players' run never changes the developer's build-back.
    //
    // ...AND THE WIND (user 2026-10-16: player.bat "seems to be missing foliage sway"): the WIND box is
    // [L]'s too, and its default is the sway-off one, so a player never saw a tree move.
    if (o.playerSaves) {   // (--player-saves too since 2026-11-24 -- the players' game runs --dev now)
        o.worldFile = {o.showTrees, o.showShrubs, o.showBoulders, o.showFlowers, o.showGrass, o.showWater, o.lifeOn,
                       o.showMushrooms, o.swayOn};
        o.showTrees = o.showShrubs = o.showBoulders = o.showFlowers = o.showGrass = o.showWater = o.lifeOn = true;
        o.showMushrooms = true;
        o.swayOn = true;
    }
    std::printf("v2: %s%s\n", o.fullscreen ? "fullscreen" : "windowed",
                o.fullscreenGiven ? "" : o.fullscreen ? " (installed game)" : " (dev build)");

    // -- Streamline, BEFORE Falcor exists --------------------------------
    //
    // slInit has to run before the D3D12 device is created, because what
    // Streamline does is stand underneath device and swapchain creation. Once
    // Falcor has made a real device it is too late -- there is nothing left to
    // interpose on, and Frame Generation has nowhere to put a frame.
    //
    // That is why this is in main() and not in onLoad(): SampleApp creates the
    // device in its own constructor, so onLoad is already past the point of no
    // return. See gpu/streamline.h for the whole mechanism.
    //
    // Vulkan is skipped deliberately. This integration is D3D12 -- it asks for
    // sl::RenderAPI::eD3D12 and hands Streamline an ID3D12Device -- and calling
    // it on a Vulkan run would initialise a Streamline that then refuses every
    // feature, printing failures for something nobody asked for.
    // UNCONDITIONAL, matching v6. Guarding this on the backend looked tidy --
    // the integration is D3D12 -- but preInit only loads the interposer and
    // resolves entry points; it is init() that needs a device. Skipping it on
    // Vulkan changed nothing there and was one more way for the two engines to
    // differ while chasing why frame generation was inert.
    //
    // ...EXCEPT ON A HYBRID LAPTOP (user 2026-09-24). An RTX 4050 laptop whose
    // panel is on the integrated Radeon died on its first present() with E_FAIL
    // -- and still did with --fg off and with --no-dlss, so it was not a
    // feature: it was Streamline's interposer standing in the present path at
    // all. --vulkan, which never goes near it, got past that frame, and --no-sl
    // RAN THE GAME on that laptop. So on a hybrid laptop (isHybridLaptop)
    // Streamline is not started; the game then runs as it does on a machine
    // without it (no frame generation, no Reflex, Ray Reconstruction straight
    // through NGX). --sl / --no-sl decide it by hand.
    const bool hybrid = !vulkan && isHybridLaptop();
    if (hybrid) std::printf("v2: hybrid-graphics laptop\n");
    // ...AND NOT UNDER WINE (Proton round 3, 2026-10-17): --vulkan with Streamline hung at the end of
    // loading in vkWaitSemaphores, a timeline value never signalled, GPU idle; --vulkan --no-sl ran and
    // rendered the forest. Frame generation is off for a streamed session anyway, so a Linux / cloud run
    // starts without Streamline unless --sl asks for it. Ray Reconstruction is NGX direct (dlss.h) either way.
    const bool wine = runningUnderWine();
    if (wine) std::printf("v2: running under Wine/Proton\n");
    // ...AND NOT ON A CARD THAT IS NOT AN NVIDIA ONE (2026-11-07): --gpu amd/intel, or no NVIDIA card in the PC
    const uint32_t pickVendor = gpuPickVendor(o.gpuPick);
    const bool notNvidia = (pickVendor && pickVendor != 0x10DEu) || !hasNvidiaAdapter();
    if (notNvidia) std::printf("v2: not an NVIDIA GPU -- no Streamline (no DLSS frame generation or Reflex)\n");
    const bool useSl = o.streamline == 1 || (o.streamline == -1 && !hybrid && !wine && !notNvidia);
    // FRAME GENERATION UNDER PROTON (round 5, 2026-10-17): --vulkan --sl hung after the first frame and the
    // only clue was one line -- Streamline could not load Release/NvLowLatencyVk.dll (Reflex on Vulkan; the
    // SDK's signed copy now ships beside the exe, CMakeLists). Streamline's own log is the one place that says
    // why DLSS-G stops, and a live USB keeps nothing, so under Wine it is on by default and lands in
    // Release/sl-log on the Windows drive. V2_SL_LOG=0 turns it off.
    if (useSl && wine && !std::getenv("V2_SL_LOG")) _putenv_s("V2_SL_LOG", "1");
    if (useSl)
        Streamline::preInit(Falcor::getRuntimeDirectory(), vulkan);   // Vulkan: slang-gfx's loader is Streamline too
    else
        std::printf("v2: Streamline off%s -- no frame generation or Reflex\n",
                    o.streamline == 0 ? " (--no-sl)" : wine ? " (Wine/Proton; --sl turns it on)" : " (--sl turns it on)");

    // AMD FRAME GENERATION'S SWAP CHAIN (render/fsr.h, fsrfg), ALSO BEFORE FALCOR EXISTS: it is made inside gfx.dll
    // when the window is, so the factory's creation call is hooked now. Not with Streamline (DLSS-G owns the swap
    // chain then) and not on Vulkan.
    if (!vulkan && !useSl && g_amdRoute) {
        const bool hooked = v2::fsrfg::installSwapchainHook(Falcor::getRuntimeDirectory());
        std::printf("v2: AMD frame generation -- %s\n", v2::fsrfg::status().c_str());
        (void)hooked;
    }

    SampleAppConfig c;
    c.deviceDesc.type = vulkan ? Falcor::Device::Type::Vulkan : Falcor::Device::Type::D3D12;
    c.deviceDesc.enableDebugLayer = debugLayer;
    // SHADER COMPILE MEASUREMENT (2026-10-12, "why does the game freeze when the loading bar is
    // almost done"): V2_SHADER_CACHE_DIR points the shader cache elsewhere (an empty dir = a cold
    // compile without touching bin/Release/.shadercache), V2_SHADER_LOG=1 prints Falcor's
    // "Created program version/kernels in N s" line per program.
    if (const char *sc = std::getenv("V2_SHADER_CACHE_DIR"); sc && *sc) c.deviceDesc.shaderCachePath = sc;
    // ROOM FOR EVERY LAUNCH'S SHADERS (the loading screen pass, user 2026-10-25: "optimize the loading screen to make the
    // loading screen faster"): Falcor keeps 1000 entries and evicts the least recently used, and the folder held 997 --
    // run.bat's programs, the autobuild's --warm-shaders --player, the headless tests' each a few hundred, so whichever
    // ran last pushed another's out and run.bat met a cold Trace compile (35-41 s on its first frame) after builds that
    // changed no shader. 8000 (~220 KB an entry: under 2 GB at the very most). V2_SHADER_CACHE_MAX overrides.
    c.deviceDesc.maxShaderCacheEntryCount = 8000;
    if (const char *sm = std::getenv("V2_SHADER_CACHE_MAX"); sm && std::atoi(sm) > 0) c.deviceDesc.maxShaderCacheEntryCount = uint32_t(std::atoi(sm));
    if (const char *sl = std::getenv("V2_SHADER_LOG"); sl && *sl == '1') Falcor::Logger::setVerbosity(Falcor::Logger::Level::Debug);
    // THE NVIDIA ADAPTER, NOT ADAPTER 0 -- see NvOptimusEnablement above. On a
    // desktop with one card this picks the same GPU it always did; on a hybrid
    // laptop it is the difference between the RTX and the integrated Radeon.
    {
        const auto gpus = Falcor::Device::getGPUs(c.deviceDesc.type);
        for (size_t i = 0; i < gpus.size(); ++i) {
            std::printf("v2: GPU %zu: %s%s\n", i, gpus[i].name.c_str(),
                        gpus[i].vendorID == 0x10DEu ? "  (NVIDIA)" : "");
            if (gpus[i].vendorID == 0x10DEu && c.deviceDesc.gpu == 0 &&
                (i == 0 || gpus[0].vendorID != 0x10DEu))
                c.deviceDesc.gpu = uint32_t(i);
        }
        // --gpu: a vendor's first card, or an index into the list above (the RX 7600 version, 2026-11-07)
        if (!o.gpuPick.empty()) {
            bool found = false;
            if (pickVendor) {
                for (size_t i = 0; i < gpus.size() && !found; ++i)
                    if (gpus[i].vendorID == pickVendor) c.deviceDesc.gpu = uint32_t(i), found = true;
            } else if (std::isdigit((unsigned char)o.gpuPick[0]) && size_t(std::atoi(o.gpuPick.c_str())) < gpus.size()) {
                c.deviceDesc.gpu = uint32_t(std::atoi(o.gpuPick.c_str()));
                found = true;
            }
            if (!found) std::printf("v2: --gpu %s: no such GPU here -- keeping GPU %u\n", o.gpuPick.c_str(),
                                    unsigned(c.deviceDesc.gpu));
        }
        if (!gpus.empty())
            std::printf("v2: using GPU %u\n", unsigned(c.deviceDesc.gpu));
        // V2_NO_4050=1 skips it (to compare on the friend's laptop)
        if (c.deviceDesc.gpu < gpus.size() && gpus[c.deviceDesc.gpu].name.find("4050") != std::string::npos &&
            !std::getenv("V2_NO_4050"))
            apply4050Settings(o, argc, argv);
        // ...and a card that is not NVIDIA (AMD, Intel): the lean load + the hang recorder, see applyNonNvidiaSettings
        if (c.deviceDesc.gpu < gpus.size() && gpus[c.deviceDesc.gpu].vendorID != 0x10DEu && !std::getenv("V2_NO_AMD_SAFE"))
            applyNonNvidiaSettings(gpus[c.deviceDesc.gpu].name);
        // THE PLACES' OWN SETTING, WITHOUT earth.bat (user 2026-11-17: "make sure the current game is updated and published"
        // -- the shipped game is earth.bat's four places now, and the launcher cannot hand the exe an environment): a
        // --places launch has no reeds, as earth.bat's V2_NO_REEDS=1 (user 2026-11-12: "remove the reeds from the water")
        if (!o.places.empty() && !std::getenv("V2_NO_REEDS")) _putenv_s("V2_NO_REEDS", "1");

        // Frame generation needs Streamline, which a hybrid laptop does not get
        // (see useSl above) -- so it starts off there unless --fg asked for it.
        if (hybrid && !o.frameGenGiven) o.frameGen = FrameGen::Off;
        std::fflush(stdout);
    }
    c.windowDesc.width = o.r.width;
    c.windowDesc.height = o.r.height;
    // THE NAME THE GAME HAS, NOT THE ONE THE BRANCH HAD (user 2026-09-21).
    // "v2 -- pine forest (Falcor)" is three internal facts -- the engine
    // revision, the biome it opened on when it only had one, and the renderer
    // it links -- none of which is the product. The [background] tag stays:
    // that is a state of THIS window and the only way to tell two apart.
    c.windowDesc.title = o.background ? "voxelbit v1.8 [background]" : "voxelbit v1.8";
    c.windowDesc.resizableWindow = true;
    // Straight to the taskbar rather than shown and then minimised: the latter
    // flashes a window across whatever the person at the keyboard is looking at.
    //
    // ...AND ANY AUTOMATED CAPTURE IMPLIES IT. A --shot or --shot-ui run is a
    // script taking a picture; it needs a window because it photographs the
    // swap chain WITH the interface on it, but it has no business appearing in
    // front of whoever is at the keyboard. Forgetting --background on one of
    // those is a mistake with no upside, so it is not a mistake that can be
    // made any more.
    //
    // ...EXCEPT UNDER WINE (the Linux/Proton test for cloud play, 2026-10-15). vkd3d-proton's swap
    // chain spins forever presenting to a minimised (0x0) window, where Windows answers "occluded"
    // and moves on, so every --shot / --background run hung at its first Present. A cloud box has
    // nobody at the keyboard to steal a window from: there the window stays a normal one.
    if ((o.background || !o.shotUi.empty() || !o.shotPath.empty()) && !runningUnderWine()) {
        c.windowDesc.mode = Falcor::Window::WindowMode::Minimized;
        // ...AND NOT EVEN ON THE TASKBAR (user 2026-10-12: "why is there an instance keep popping up?"):
        // every test and every autobuild shader warm-up put a "[background]" button there. The swap
        // chain renders to an invisible window all the same (PATCHES.md 13).
        _putenv_s("FALCOR_WINDOW_NO_SHOW", "1");
    }

    // -----------------------------------------------------------------------
    // NO WINDOW AT ALL FOR ANYTHING THAT ONLY PRINTS.
    //
    // SampleApp then skips the message loop and simply runs, which is what a
    // one-frame render wants -- and it is equally what the three HEADLESS
    // DIAGNOSTICS want. They were not on this list, so --fell-test,
    // --float-test and --dig-test each opened a real window, took the focus and
    // sat on top of whatever the user was doing, for a run whose entire output
    // is text on stdout. Reported, twice.
    //
    // A test that has to be watched is a test with a bug in it. If one of these
    // ever needs pixels it should take a --shot like everything else, which is
    // covered by the minimise above.
    // -----------------------------------------------------------------------
    // -- ...AND --spawn-pick IS ONE OF THEM (user 2026-09-21: "stop opening
    //    up the game on my screen") -- THE FOURTH REPORT OF THIS -----------
    //
    //    It prints a position, an openness and a yaw and then exits. There was
    //    never a frame worth looking at, and it was missing from this list for
    //    no reason but that nobody had added it: the gate is a hand-written
    //    disjunction, so a flag that does not run the game is headless only if
    //    somebody remembered to say so, and the cost of forgetting lands on
    //    whoever is at the keyboard.
    c.headless = o.spawnPick || o.outGiven || o.fellTest || o.floatTest || o.digTest ||
                 o.hopTest > 0 || o.locateTest ||
                 o.clipTest || o.wheatTest || o.hoeTest || o.foodTest || o.floatAudit || o.floatSweep || o.ripTest || o.chipHoldTest || o.glideTest || o.poleTest || o.levelResetTest ||
                 o.shaftTest || o.killTest || o.soilTest || o.duckTest || o.lbugTest ||
                 o.recTest;

    // Every device failure in this engine arrives as an exception carrying the
    // call that failed and the driver's own description of why. Catching it
    // here means the exit path prints that, rather than the "terminate called
    // after throwing" an uncaught one would.
    // -- THE GPU'S OWN BLACK BOX, BEFORE THE DEVICE EXISTS --------------
    //
    // (user 2026-09-21: "when killing a peice of life my game crashes",
    //  with DXGI_ERROR_DEVICE_REMOVED.)
    //
    // A removed device is not a CPU fault, so crashlog.h cannot see it: the
    // GPU faults, the driver tears the device down, and the stack then names
    // whatever innocent call happened to be next (Gui::render, in the report
    // this was written for). DRED records what the GPU actually did.
    //
    // BEFORE ForestApp, WHICH CREATES THE DEVICE. The settings object only
    // affects devices made after it; called later, every field reads back
    // empty and that looks exactly like "DRED found nothing".
    //
    // --debug implies it, since anybody passing that is already hunting.
    {
        const char *e = std::getenv("V2_DRED");
        v2::enableDred(debugLayer || (e && e[0] == '1'));
        // ...and the slow one, only when asked by name.
        const char *g = std::getenv("V2_GBV");
        v2::enableGbv(g && g[0] == '1');
    }
    v2::loadTraceOn = o.loadTrace;
    v2::loadMark("args parsed  (this gap is the C runtime, Streamline and NGX)");
    // THE VOXELBIT LOADING SCREEN, in place of Falcor's -- see platform/splash.h.
    // Only for a launch somebody is going to look at: never headless, never
    // minimised (--background, --shot), which is every test and every tool.
    // -- ...AND NO "NOT RESPONDING" GHOST OVER IT (user 2026-09-28: "the
    //    voxelbit loading screen shows breifly then gets replaced by the white
    //    screen, then at the end the voxelbit loading screen appears again").
    // The main thread pumps no messages while it loads, so after five seconds
    // Windows swaps the game's window for a white ghost of it -- which sits
    // over the windowed splash until the load ends and the ghost goes. The
    // splash is what tells the player the game is alive; the ghost is not
    // needed.
    DisableProcessWindowsGhosting();
    if (!c.headless && c.windowDesc.mode != Falcor::Window::WindowMode::Minimized) {
        v2::Splash::get().start(v2::asset("engine/assets/loading"), o.loadingWindow, o.r.width, o.r.height);
        // -- AND THE GAME'S WINDOW STAYS HIDDEN UNTIL IT HAS A FRAME (user
        //    2026-09-28: "theres still a white screen that pops up in the
        //    beggining"). splash.log showed it: Falcor showed and focused its
        //    window two seconds in, unpainted -- white -- and on top, until
        //    the splash's next frame put itself back over it. With this
        //    Falcor makes the window hidden (external/falcor Window.cpp) and
        //    onFrameRender shows it once the first frame is presented, so the
        //    loading screen is the only window there is while the game loads.
        _putenv_s("FALCOR_WINDOW_START_HIDDEN", "1");
    }
    try {
        // ON THE HEAP, NOT THE STACK. The app holds the World by value, and
        // the World holds its debris table inline -- at 2048 slots that pushed
        // the object past the main thread's 1 MB stack and the exe died before
        // its first line of output with 0xC00000FD. The heap has no such
        // ceiling, so the table can be sized for what it holds.
        const auto appHeap = std::make_unique<ForestApp>(c, o);
        ForestApp &app = *appHeap;
        v2::loadMark("Falcor device + window");
        // Remembered for the crash path, which runs when the device is
        // already dead and cannot go looking for it.
        v2::noteDredDevice(
            app.getDevice()->getNativeHandle().as<ID3D12Device *>());
        // ...AND HANG THE REPORT ON EVERY DOOR OUT. Falcor does not always
        // throw -- see the note in dred.h -- so the catch below is the least
        // reliable of the three.
        v2::installDeviceRemovedReporter(
            (Falcor::getRuntimeDirectory() / "crash.log").string());
        // ...AND A FATAL ERROR LEAVES ITS WORDS (2026-10-12: the live game ended "exit code 1" twice with
        // nothing in any log): Falcor's fatal path ends in std::quick_exit(1), which flushes NOTHING -- its
        // message and the game's last lines died in the stdio buffers. This flushes them (game.log, the
        // Falcor log) and marks the crash log, so the next one says what it was.
        std::at_quick_exit([] {
            std::fflush(nullptr);
            if (FILE *f = std::fopen((Falcor::getRuntimeDirectory() / "crash.log").string().c_str(), "a")) {
                const std::time_t now = std::time(nullptr);
                char when[32] = {};
                std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
                std::fprintf(f, "\n=== v2 QUICK EXIT at %s ===\n  a Falcor fatal error (exit 1): its message is the last lines of\n"
                                "  game.log / the newest v1.exe.N.log beside this file\n", when);
                std::fclose(f);
            }
        });
        std::printf("v2 -- Falcor 8.0, %s, on %s\n", vulkan ? "Vulkan" : "D3D12",
                    app.getDevice()->getInfo().adapterName.c_str());
        std::fflush(stdout);
        return app.run();
    } catch (const std::exception &e) {
        std::fprintf(stderr, "\nv2: %s\n", e.what());
        // ...AND IF THE DEVICE IS GONE, WHY. Silent for every other failure
        // -- it asks GetDeviceRemovedReason first. The log is the same file
        // crashlog.h appends to, so a bug report carries both halves.
        {
            const std::string log =
                (Falcor::getRuntimeDirectory() / "crash.log").string();
            v2::reportDeviceRemoved(log.c_str());
            // ...AND THE EXCEPTION ITSELF (2026-10-11: a live session ended "exit code 1" with
            // nothing anywhere -- stderr is not in blink's game.log, so the message was lost)
            if (FILE *f = std::fopen(log.c_str(), "a")) {
                const std::time_t now = std::time(nullptr);
                char when[32] = {};
                std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
                std::fprintf(f, "\n=== v2 EXCEPTION at %s ===\n  what      %s\n", when, e.what());
                std::fclose(f);
            }
        }
        return 1;
    }
}
