# The Falcor fork, and what was changed in it

`v1/external/` is not committed — it is 678 MB, and 18 directories under
`external/falcor/external/` are NTFS junctions into `C:\packman-repo` rather
than real trees. **`external/falcor` is not a git repository of its own**, so
there is no diff to take against upstream Falcor 8.0 and no patch file to
apply. This document is the record instead.

Without these changes v2 does not build. Rebuilding the fork from a clean
Falcor 8.0 checkout means re-applying all eight by hand.

## 1. `ShaderModel::SM6_10` — `Source/Falcor/Core/API/Types.h:51-75`

The enum stops at SM6_9 upstream. Cooperative vectors need 6.10.

The trap: the enum's values are `major*10 + minor`, so the obvious next value
is 70 — and 70 is *SM7_0*. SM6_10 must be **610**, and the `/100` and `%100`
accessors alongside it exist because of that. Registered in the feature table
at `Core/API/Device.cpp:409` (`"sm_6_10"`), which slang-gfx reports as a
feature string.

## 2. `Gui::setSliderWidth()` — `Utils/UI/Gui.h:100`, `Gui.cpp:891-894, 972`

Falcor hardcodes `PushItemWidth(200)` for every slider. The settings menu needs
longer ones.

The trap: the call to patch is in `addScalarSliderHelper`, **not**
`addScalarVarHelper` — the two look nearly identical and patching the wrong one
changes nothing visible.

## 3. `Device::Desc::existingVulkanHandles` — `Core/API/Device.h:178`

Lets v2 hand slang-gfx a VkInstance/VkPhysicalDevice/VkDevice it already made,
which is what the CUDA and cooperative-vector paths need.

## 4. `experimentalFeaturesDesc` pushed only when non-empty — `Core/API/Device.cpp:502-504`

Passing a zero-length experimental-features list to D3D12 fails device creation
outright rather than being ignored.

## 5. `gfxEnableDebugLayer(true)`

Left on deliberately; the validation output is how several of the bugs above
were found.

## 6. `/wd4996`

Falcor 8.0 does not compile clean against the MSVC that ships with VS2026
without it.

## 7. `FALCOR_WINDOW_START_HIDDEN` — `Core/Window.cpp` (the constructor)

When the environment variable is set, the window is made with `GLFW_VISIBLE`
off (and `GLFW_FOCUS_ON_SHOW` on), and the final `glfwShowWindow` /
`glfwFocusWindow` pair is skipped. The Minimized path is untouched.
`#include <cstdlib>` added for `std::getenv`.

Why: the game draws its own loading screen (`src/platform/splash.h`) and sets
the variable in `main.cpp` when it runs. Falcor's window, shown and focused
two seconds in with nothing painted, was a white window over that screen.
`onFrameRender` shows the window itself once the first frame is presented.

## 8. No "Initializing Falcor" bar under the same variable — `Core/SampleApp.cpp` (the constructor)

`mProgressBar.show(...)` is skipped when `FALCOR_WINDOW_START_HIDDEN` is set.
`#include <cstdlib>` added.

Why: that bar is a real window that calls `SetForegroundWindow`; closing it a
moment later handed the focus to whatever program was next, which came up over
the loading screen. Closing it early (`getProgressBar().close()` in the app's
constructor, still there) was not enough -- it had to never be made.

## 9. A safe `reloadAllPrograms(false)` — `Core/Program/ProgramManager.cpp`

Upstream `reset()` every program whose files changed and let the next frame
link it, so a shader with a typo threw (or raised a message box) in the middle of
a frame and took the game down. Now each changed program is compiled right away,
its kernels are built right away (`ProgramVars` from the new reflector, then
`getKernels`), and its bindings are compared with the running version: a
recursive signature of the default parameter block, covering member names,
offsets and sizes plus every resource range's type, count, flavour and register.
Only a program that passes all three checks is swapped in. Anything else keeps
the old version, and its file times are re-stamped so the same broken save is
not recompiled every frame. `forceReload = true` still behaves as upstream.
`#include "ProgramVars.h"` added.

Also new: `extern "C" FALCOR_API const char* falcorShaderReloadError()`, the
reason the last reload kept something ("" when everything went in). It is plain
C on purpose: the engine declares it itself (`src/platform/livereload.h`), so no
Falcor header changed and nothing else rebuilt.

Why (user 2026-10-04: "make it live"): the live build copies a saved
`engine/shaders/*.slang` over the deployed one and calls this. Tested headless:
Tonemap recompiled in 63 ms, Trace in 587 ms, and a deliberate syntax error kept
the old shader with Slang's error in the log.

### 9b. A reload may change the bindings — `ProgramManager.cpp`, `Core/Pass/ComputePass.{h,cpp}`

(2026-10-08, "stay live as much as possible".) Patch 9 refused a shader whose
binding signature changed ("restart the game for it"), because every
`ComputePass` kept the `ProgramVars` it laid out from the old reflector. Now such
a shader goes in, and the program is recorded with its new reflector
(`gLayoutReflector`, cleared in `unregisterProgramForReload`). `ComputePass`
lays its vars out again from it, once, at the next `getRootVar()` — moved out of
line for this — or `execute()`/`executeIndirect()`. The engine binds every
resource every frame (`bindTrace` and the rest), so the fresh vars are filled
before the first dispatch; a binding the C++ side does not set yet is null
(reads zero). A shader saved together with the C++ that binds its new resource
(blink reloads that) is live end to end. A signature that did NOT change keeps
the old vars exactly as before.

## 10. No fatal-error box for a minimised window — `Core/SampleApp.cpp` (the constructor)

Upstream turns on `ErrorDiagnosticFlags::ShowMessageBoxOnError` for every
windowed run. Now it does so only when the window does not start minimised:
`--background` and `--shot` runs (every test and tool) report a fatal error to
the log and `v2-crash.log` and exit, with no dialog.

Why (2026-10-05): a headless walk test that hit a device removal left its
"Fatal Error" box on the user's screen, and the process sat on it instead of
exiting.

## Slang

The build uses a **local Slang 2026.13.1**, not the packman one, via
`-DFALCOR_LOCAL_SLANG=ON`, `-DFALCOR_LOCAL_SLANG_DIR`, and
`-DFALCOR_LOCAL_SLANG_BUILD_DIR:STRING=.`

The trap: that last one must be typed `STRING`. CMake absolutises anything
typed `PATH`, which turns `.` into the build directory and mangles the lookup.

## 11. A registry of live resources — `Core/API/Resource.h` / `Resource.cpp`

`Resource`'s constructor and destructor add and remove `this` in a mutex-guarded
set. The new `Falcor::liveResourceCensus()` returns each live resource's name,
type, size and dimensions:

- a texture reports `getTextureSizeInBytes()`;
- a buffer reports `getSize()`.

`~Resource` is no longer pure virtual; it is defined in Resource.cpp. The set
and the mutex are leaked on purpose, because resources outlive static
destruction.

**Why:** user 2026-10-06, "Find out what's using the 9.3 GB. Measure each
consumer". The engine's `ForestApp::vramCensus` (ui/app_hud.cpp) groups the
census by resource name and prints it at the end of `--stats` and on `/vram`.
It compares the total against DXGI's figure for the process; the difference is
what Falcor never created: DLSS, frame generation, the swapchain and the
driver.

## 12. A cached GPU address — `Core/API/RtAccelerationStructure.h` / `.cpp`

`getGpuAddress()` used to compute the address as `mDesc.mBuffer->getGpuAddress() + mDesc.mOffset` on every call. It now computes it once and keeps it in a new member, `mCachedGpuAddress`. The buffer and the offset are fixed for the object's lifetime, so the cached value can never go stale.

**Why:** the engine asks for the address of every chunk structure on every TLAS rebuild, about 4,000 calls each time. Each call is a chain of pointer chases. The far-ring planning loop measured 1.0 to 7.6 ms for the same work as the mesh workers churned the caches (2026-10-06, 1% lows pass).

## 13. `FALCOR_WINDOW_NO_SHOW` — `Core/Window.cpp` (the constructor)

When the environment variable is set, a `WindowMode::Minimized` window is left as it was made —
invisible — instead of being iconified and shown "to make it available if user clicks on it". It
gets no taskbar button.

Why (user 2026-10-12: "why is there an instance keep popping up?"): every headless test and every
autobuild shader warm-up runs the game minimised, and each one put a "voxelbit [background]" button
on the taskbar. `main.cpp` sets the variable for `--background`, `--shot` and `--shot-ui` runs; the
swap chain still renders and captures. `app_frame.cpp` never shows such a window after loading.

**On Linux (2026-11-04) it covers every mode, and `SampleApp.cpp` follows it too.** Vulkan cannot make a
swapchain on a minimised window, so `SampleApp` turns a Minimized request into Normal before the window is
made -- the hidden path above never ran, and every `--background` test mapped a full-size "voxelbit
[background]" window. Under the variable the window is now made with `GLFW_VISIBLE`, `GLFW_FOCUSED` and
`GLFW_FOCUS_ON_SHOW` off whatever the mode, and never shown. Also, `SampleApp` decides the "Initializing
Falcor" bar (patch 8) and the error box (patch 10) from the mode the caller asked for (`config.windowDesc`), not
the mode after that change, and skips the bar under this variable too. That bar is a GTK window on Linux. Under
2x scaling it centred itself at the screen's bottom-right (wmctrl 7376,1992, 304x68), and it was never painted,
so the user saw a black box flicker near the bottom of the screen on every launch (also reported by the other
session). Measured after the fix: a 600-frame `--background --shot` run mapped 0 windows (`wmctrl -lp` sampled
every second).

## 14. The Python path in native separators — `Utils/Scripting/Scripting.cpp` (`Scripting::start`)

The directory holding the `falcor` package is appended to `sys.path` through `os.path.normpath`, so on
Windows it reads `C:\voxelbit\python` instead of `C:/voxelbit/python`.

Why (Linux/Proton test for cloud play, 2026-10-15): under Wine, the package path Python builds from a
forward-slash entry mixes `/` and `\`, and Wine's LoadLibrary refuses `falcor_ext.pyd` from it ("DLL load
failed while importing falcor_ext"). Windows accepts either. Backslashes import under both.

## 15. `FALCOR_DUMP_SHADERS` — `Core/Program/ProgramManager.cpp` (the Slang request)

When the environment variable is set, every program is compiled with Slang's dump-intermediates switch
on, so the generated HLSL and the final DXIL land in the working directory.

Why (cloud play, 2026-10-15): dxil-spirv, inside vkd3d-proton, recurses forever on `Trace.cs.slang`
(dxil-spirv issue #320). Working round it means editing the shader and re-running the converter on the
result; this is how that result is obtained on Windows, without a Linux machine.

## 16. A handle of the wrong API comes back empty — `Core/API/NativeHandle.h` (`NativeHandle::as`)

`as<T>()` returns `T{}` (a null pointer or handle) when the handle holds a different type, instead of
asserting in Debug and reinterpreting the bits in Release.

Why (Vulkan mode, 2026-10-17, for cloud play on Linux): the game asks for its device as `ID3D12Device*`
in a dozen places (DRED, DLSS, DDGI, clusters, NRC SDK, the load checks). On a `--vulkan` run that
returned the `VkDevice` handle cast to a D3D12 pointer, and the first method call through it crashed.
With an empty answer each of those places can see that it is not on D3D12 and step aside.

## 17. Slang's versioned libraries deployed on Linux — `build_scripts/deploycommon.sh` (Copy slang)

`cp -fP ${SLANG_DIR}/lib/lib*.so* ${OUT_DIR}` (was `lib*.so`), plus the `slang-standard-module-*`
folder beside them.

Why (native Linux port, 2026-11-04): in Slang 2026.13.1 `libslang.so` and `libgfx.so` are symlinks to
`libslang-compiler.so.0.2026.13.1` and `libgfx.so.0.2026.13.1`, and those SONAMEs are what the linked
binary asks the loader for. Copying `lib*.so` only would leave both behind, so every app would build and
then fail at startup. `-P` keeps the symlinks as symlinks instead of making two copies of each library.

## 18. NVAPI only on Windows — `external/CMakeLists.txt` (# nvapi)

`if(FALCOR_WINDOWS AND EXISTS ${NVAPI_DIR}/nvapi.h)` (was `if(EXISTS ...)`).

Why (native Linux port, 2026-11-04): `external/packman/nvapi` is a real folder in the fork, not a packman
link, so it came across to Linux with the source. Its header alone switched `FALCOR_HAS_NVAPI` ON and
pointed the link at `amd64/nvapi64.lib`, a Windows import library. NVAPI has no Linux build.

## 19. `packSnorm2x16` renamed `falcorPackSnorm2x16` — `Utils/Math/FormatConversion.slang`, `PackedFormats.slang`

Why (native Linux port, 2026-11-04): Slang 2026.13.1 has a builtin `packSnorm2x16(float2)`, and Falcor's own
(`precise float2` parameter) tied with it -- "ambiguous call to 'packSnorm2x16'" when HelloDXR compiled
`Scene/Material/MaterialSystem.slang`. Renamed rather than deleted so Falcor keeps its exact rounding.
These two files are the only callers in the fork.

**Known and NOT fixed -- Falcor's scene shaders under Slang 2026:** after this, HelloDXR stops in
`Scene/HitInfo.slang:144` and `:176`, `this = {};` inside structs that have an `__init(PackedHitInfo)`
("not enough arguments to call (got 0, expected 1)"). Slang 2026 no longer default-constructs a struct
that declares a constructor. Left alone on purpose: voxelbit does not use Falcor's Scene (no shader of
ours imports it, checked 2026-11-04), and on Windows these shaders were never compiled with 2026.13.1
either. Fix them only if something we use starts importing `Scene/`.

## 20. `Window::getGLFWWindow()` — `Core/Window.h`

A public accessor for `mpGLFWWindow`.

Why (native Linux port, 2026-11-04): on Windows the game drives its cursor, capture, fullscreen and placement through
the HWND `getApiHandle()` returns (and a subclassed window procedure). On Linux that handle is an X11 display + window
id, there is no WM_SETCURSOR to answer, and GLFW -- which made the window -- is the portable way in. Every `glfw*`
function is already exported from `libFalcor.so` (checked: 133 of them), so `src/platform/glfwwin.h` calls GLFW
directly; this is only the pointer. Inline, so it needs no rebuild of Falcor to take effect.

## 21. A present hook, extra presents and real vsync -- `Core/SampleApp.h` / `SampleApp.cpp`

- `virtual void onBeforePresent(RenderContext*, const ref<Texture>& finalColor)`, called in `renderFrame` just
  before the frame is copied to the swapchain (UI drawn; not while the swapchain is occluded).
- `bool presentExtra(RenderContext*, const Texture*)`: one more present, the same acquire / copy / barrier / submit
  / present steps `renderFrame` takes.
- `void setSwapchainVsync(bool)` / `bool swapchainVsync()`: the swapchain made again with the asked present mode
  (Falcor's own `toggleVsync` and its V key only flip a flag -- "we'd need to recreate the swapchain here").

Why (native Linux port, 2026-11-04): frame generation on Linux is NGX DLSS-G called directly
(`src/render/dlssg_linux.h` -- Streamline has no Linux build), and NGX only MAKES the in-between frame: the app
presents it, then the real one (the DLSS-FG Programming Guide, section 7). On Windows Streamline's interposer does
that inside the swapchain. The pacing is the display's FIFO queue (vsync on while frame generation runs): Falcor
submits from one thread and Vulkan forbids sharing a queue, so the guide's asynchronous present thread is not
available.

## 22. The present hook runs headless too -- `Core/SampleApp.cpp` (`renderFrame`)

`onBeforePresent` (patch 21) was called only with a swapchain that is not occluded. It is now also called when there
is no swapchain at all (`config.headless`): `if (!mpSwapchain || !mpSwapchain->isOccluded())`. A windowed run is
unchanged.

Why (native Linux port, 2026-11-04, user: "implement a headless output path wired to the video encoder"): a rented
GPU (vast.ai) has no display, so `--headless-stream` runs Falcor headless, and the finished frame -- with DLSS frame
generation's in-between frames before it -- has to reach the encoder (`platform/streamer.h`, `Config::feed`) from the
same place a windowed run presents. The game's override returns at once for a headless run without a feed (the tests).

### Rebuilding the fork on Linux (2026-11-04)

The fork came from the Windows checkout, so also:
- **CRLF line endings.** Every `.sh` and `tools/packman/packman` was saved with Windows line endings,
  and bash fails on them with "cannot execute: required file not found". Converted with `sed -i 's/\r$//'`
  (C++/CMake files keep CRLF, which GCC and CMake accept).
- **`setup.sh` cannot be used as is.** It starts with `git submodule update`, and the fork is not a git
  repository. The submodule trees came across in the copy, so only its packman step is run:
  `tools/packman/packman pull --platform linux-x86_64 dependencies.xml`, then the nvtt `.so` copy
  (`cp external/packman/nvtt/libnvtt.so.30106 external/packman/nvtt/libnvtt.so`, into the cache the link
  points at -- the link must resolve first, or the build stops with "libnvtt.so ... missing").
  Let packman use its default cache (`~/.cache/packman`): configure calls packman again without
  `PM_PACKAGES_ROOT`, and a different root downloads all 3.2 GB a second time.
