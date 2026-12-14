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

## 17. No NVAPI, no crash — `Core/API/Device.cpp` (the `Device` constructor)

The NVAPI pipeline dispatcher is made only when `NvAPI_Initialize()` succeeds; otherwise a warning is logged and
the device is created without it (`gfxDesc.apiCommandDispatcher` stays null).

Why (2026-11-08, the RX 7600 tester's `v2-crash.log`): `PipelineCreationAPIDispatcher`'s constructor threw
"Failed to initialize NVAPI." on every start of an AMD card -- NVAPI is NVIDIA's driver library and is not there --
so the AMD route (FSR, AMD frame gen) never got past device creation. No shader in the game uses the NVAPI shader
extension, and the other NVAPI calls (SER check, cluster caps) already treat a failure as "unsupported".

## 18. A call after the GUI — `Core/SampleApp.h` / `SampleApp.cpp` (`onAfterGuiRender`)

A new virtual `SampleApp::onAfterGuiRender(RenderContext*, const ref<Fbo>&)` (empty by default), called in
`renderFrame` right after `renderUI()`, before the pixel zoom and the copy to the swapchain.

Why (2026-11-19, user: "the ui circle seems different then the ingame circle in ui.bat"): the menu pointer was a
Windows cursor, which cannot invert what is under it smoothly, so it never matched the HUD ring
(Crosshair.ps.slang, `1 - backdrop`). The game now draws the menu pointer with the crosshair's own pass at the mouse,
and it has to go OVER the GUI -- `onFrameRender` runs before it (ForestApp::onAfterGuiRender, ui/app_hud.cpp).

## 19. Sealed shaders — `Core/Program/ProgramManager.cpp` (`createSlangCompileRequest`)

The Slang session is given a file system of our own (`SealedShaderFileSystem`, `sessionDesc.fileSystem`): it reads
every file Slang asks for, and a file that begins with the 4 bytes `7f 'v' 'b' 's'` is unscrambled in memory with a
splitmix64 keystream (`kShaderSealKey` and the payload's length) before Slang sees it. Any other file is passed
through untouched -- the developer's build, Falcor's own shaders, NVIDIA's.

Why (2026-12-14, user: "pursue the rest of the fixes" -- the exe review's fix 3): Falcor compiles Slang at run time, so
the game's own shaders shipped as source (comments stripped and names renamed since 09-29 / 10-05, but still readable
code). `tools/package.py seal_shaders` now scrambles shaders/v1 in the stage with the same key (SHADER_SEAL_KEY);
the two must change together. Honest ceiling: the key is in Falcor.dll.
