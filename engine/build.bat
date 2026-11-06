@echo off
REM ---------------------------------------------------------------------------
REM build.bat -- build v2 against NVIDIA Falcor.
REM
REM ONE CMAKE INVOCATION, and the arrangement is worth explaining because it is
REM not the obvious one. Falcor is configured as the SOURCE tree and this
REM directory is pulled in through its FALCOR_EXTERNAL_APP_DIR hook, while the
REM BINARY directory is pointed back here. So:
REM
REM   * Falcor stays the top-level project, which it has to -- several of its
REM     rules copy data/ and scripts/ relative to CMAKE_SOURCE_DIR, and making
REM     v2 the top level breaks them.
REM   * Everything BUILT lands under v2\build: v1.exe, Falcor.dll, slang, the
REM     shaders, the lot. This tree is self-contained and nothing is written
REM     into the Falcor checkout.
REM
REM The first build compiles Falcor as well and takes a couple of minutes.
REM Every build after that is incremental and only recompiles what changed.
REM
REM Usage:  build.bat            normal build
REM         build.bat clean      discard the build directory
REM         build.bat debug      build the Debug configuration instead
REM         build.bat live       the LIVE-RELOAD dev build, into build-live\ (see
REM                              V2_LIVE in CMakeLists.txt and run.bat at the root)
REM ---------------------------------------------------------------------------
setlocal enabledelayedexpansion

set "HERE=%~dp0"
if "%HERE:~-1%"=="\" set "HERE=%HERE:~0,-1%"
set "OUT=%HERE%\build"

REM --- the live-reload build lives in its OWN tree ------------------------------
REM Its exe is never shipped (package.py takes build\), so it must never
REM overwrite build\ -- and two trees also mean the live session's background
REM recompiles (blink runs ninja in build-live\) never fight a normal build.
set "LIVE=OFF"
if /i "%~1"=="live" set "LIVE=ON"
if /i "%~2"=="live" set "LIVE=ON"
if "%LIVE%"=="ON" set "OUT=%HERE%\build-live"

if /i "%~1"=="clean" (
  echo cleaning %OUT%
  if exist "%OUT%" rmdir /s /q "%OUT%"
  echo done.
  exit /b 0
)

set "CONFIG=Release"
if /i "%~1"=="debug" set "CONFIG=Debug"

REM --- the preview D3D12 stack, opted into ------------------------------------
REM
REM "build.bat preview" asks for the 1.721.2-preview Agility runtime and the DXC
REM 1.10 preview. Together they give Shader Model 6.10 and therefore cooperative
REM vectors -- neural shading on D3D12 ALONGSIDE DLSS, which is the only
REM configuration where both work at once.
REM
REM IT NEEDS WINDOWS DEVELOPER MODE, AND A REBOOT AFTER TURNING THAT ON. The
REM D3D12 runtime latches the setting at boot; without it D3D12CreateDevice
REM returns DXGI_ERROR_SDK_COMPONENT_MISSING (0x887E0003) and v2 cannot open a
REM device at all -- which Falcor reports only as "Failed to create device".
set "PREVIEW=OFF"
if /i "%~1"=="preview" set "PREVIEW=ON"
if /i "%~2"=="preview" set "PREVIEW=ON"

REM A CHANGED FLAG MUST DISCARD THE CACHE. The configure below runs only when
REM there is no cache, so without this "build.bat preview" on an existing build
REM tree would silently do nothing at all -- the worst way for a flag to behave.
set "WAS="
if exist "%OUT%\CMakeCache.txt" for /f "tokens=2 delims==" %%V in ('findstr /b /c:"V2_D3D12_PREVIEW:" "%OUT%\CMakeCache.txt" 2^>nul') do set "WAS=%%V"
if defined WAS if not "%WAS%"=="%PREVIEW%" (
  echo   preview stack %PREVIEW% ^(was %WAS%^) -- discarding the cache
  rmdir /s /q "%OUT%" 2>nul
)

REM --- refuse to start if the game is holding its own exe ----------------------
REM A running v1.exe cannot be overwritten, and the failure arrives at the very
REM END of the build as a bare "LNK1104: cannot open file v1.exe", which says
REM nothing about why. That is a long wait for a message you cannot act on --
REM and it is exactly what happens after a "Bake as default", because the
REM natural thing to do next is rebuild with the game still open.
REM
REM So it is checked first, and said plainly.
REM
REM The live build checks only ITS OWN exe, by full path: the normal game running
REM from build\ holds nothing in build-live\ and must not block it. (Not by
REM opening the exe for append -- that bumps its mtime, ninja then believes the
REM link is newer than main.cpp.obj, and the relink after a live session is skipped.)
if "%LIVE%"=="ON" (
  powershell -NoProfile -Command "if (Get-Process v1 -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq '%OUT%\bin\%CONFIG%\v1.exe' }) { exit 1 }"
  if errorlevel 1 (
    echo.
    echo v1: the live build is still running, and the linker cannot overwrite a running exe.
    echo     Quit it first, then run this again. Nothing has been changed.
    exit /b 1
  )
  goto :guard_done
)
REM (BY ITS OWN PATH, as the live build checks -- 2026-11-06: the live game running from build-live\ holds nothing
REM  in build\, and the old by-name test refused every build while anyone played)
powershell -NoProfile -Command "if (Get-Process v1 -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq '%OUT%\bin\%CONFIG%\v1.exe' }) { exit 1 }"
if errorlevel 1 (
  echo.
  echo v1: v1.exe is still running, and the linker cannot overwrite a running exe.
  echo     Quit it first -- ESC, then the red button -- then run this again.
  echo.
  echo     Nothing has been changed. The build you have still works.
  exit /b 1
)
:guard_done

REM --- Falcor, and why v2 has its own copy -------------------------------------
REM
REM v6 builds against the shared checkout at C:\Users\mrwbh\Falcor. v2 does NOT,
REM and the reason is one line of C++.
REM
REM v2 needs Slang 2026.13 for cooperative vectors (see the configure block
REM below). Between 2024.1.34 and 2026.13.1 exactly one slang-gfx signature that
REM Falcor uses changed -- gfxEnableDebugLayer gained an enable flag -- and
REM Falcor 8.0 calls it the old way. Fixing that in the shared tree would edit a
REM file the FINISHED v6 engine compiles, to buy a feature v6 does not use.
REM
REM So the source is forked instead: 75 MB, which is what the tree costs without
REM its build directory. The eighteen packman junctions underneath it still
REM point at the SHARED C:\packman-repo -- those are read-only binary
REM dependencies and nothing here writes to them, so copying them would buy
REM nothing. Only the source is v2's own, and only one line of it differs.
REM
REM Set FALCOR_DIR to override, e.g. to build v2 against upstream again.
if "%FALCOR_DIR%"=="" set "FALCOR_DIR=%HERE%\external\falcor"
if not exist "%FALCOR_DIR%\CMakeLists.txt" (
  echo v1: no Falcor checkout at %FALCOR_DIR%.
  echo     Set FALCOR_DIR, or clone https://github.com/NVIDIAGameWorks/Falcor there.
  exit /b 1
)

REM Falcor ships its own cmake and ninja through packman. They are used rather
REM than whatever is on PATH deliberately: Falcor 8 and several of its vendored
REM dependencies declare cmake_minimum_required below 3.5, which CMake 4 refuses
REM outright, so a modern system cmake cannot configure this tree at all.
set "CMAKE=%FALCOR_DIR%\tools\.packman\cmake\bin\cmake.exe"
set "NINJA=%FALCOR_DIR%\tools\.packman\ninja\ninja.exe"
if not exist "%CMAKE%" (
  echo v1: Falcor's dependencies are not fetched yet.
  echo     Run %FALCOR_DIR%\setup.bat first, then this again.
  exit /b 1
)

REM --- locate and enter the MSVC environment ----------------------------------
REM vswhere is the documented way, but it lives in a fixed place that is not on
REM PATH and is absent on some installs -- hence the explicit fallback sweep.
set "VCVARS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
  for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * ^
      -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 ^
      -property installationPath 2^>nul`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist "!VCVARS!" (
  for %%R in ("%ProgramFiles%\Microsoft Visual Studio" "%ProgramFiles(x86)%\Microsoft Visual Studio") do (
    for %%V in (2022 2019 18 17) do (
      for %%E in (Enterprise Professional Community BuildTools) do (
        if not defined FOUNDVC if exist "%%~R\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
          set "VCVARS=%%~R\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat"
          set "FOUNDVC=1"
        )
      )
    )
  )
)
if not exist "!VCVARS!" (
  echo v1: no MSVC x64 toolchain found.
  echo     Install "Desktop development with C++" from the Visual Studio
  echo     Installer, or set VCVARS to your vcvars64.bat.
  exit /b 1
)
call "!VCVARS!" >nul 2>nul
if errorlevel 1 ( echo v1: vcvars64 failed. & exit /b 1 )

REM --- configure --------------------------------------------------------------
REM Only when there is no cache: reconfiguring every build costs twenty seconds
REM and CMake re-runs itself anyway whenever a CMakeLists.txt changes.
if not exist "%OUT%\CMakeCache.txt" (
  echo   cmake configure ^(Falcor + v1^)
  REM SLANG IS v2's OWN, AND THAT IS THE WHOLE REASON THIS ENGINE EXISTS.
  REM
  REM Falcor's packman package is Slang 2024.1.34, which has no cooperative
  REM vectors in it at all -- no CoopVec type, no coopVecMatMul, nothing. In-
  REM shader neural inference is not a feature you switch on in that compiler,
  REM it is a language construct it has never heard of. RTX Neural Shading wants
  REM 2026.10 or newer.
  REM
  REM THE OBVIOUS FIX WOULD BREAK v6. Falcor's checkout is SHARED -- v6 builds
  REM against the same tree -- and its Slang arrives through a packman junction
  REM into external/packman/slang. Upgrading that upgrades the shader compiler
  REM underneath an engine that is finished and working, to buy a feature it
  REM does not use.
  REM
  REM So the override is made HERE instead, in v2's own configure line. Falcor
  REM has a first-class hook for it -- FALCOR_LOCAL_SLANG and friends are CACHE
  REM variables, and a cache belongs to a BUILD TREE, not to the source. v2
  REM builds into v2\build with v2's cache; v6 builds into v6\build with its
  REM own. Nothing is written into the Falcor checkout by either. See
  REM external/slang, staged from the Vulkan SDK's 2026.13.1.
  REM
  REM :STRING ON THE BUILD_DIR IS LOAD-BEARING, not a style choice. That
  REM variable is declared CACHE PATH by Falcor, and CMake rewrites a -D value
  REM of type PATH into an ABSOLUTE one -- so a plain "." became the build
  REM directory, was pasted onto the end of the slang directory, and ninja went
  REM looking for "external/slang/c:/voxelbit/engine/lib". Typing it STRING seeds
  REM the cache entry before Falcor'"'"'s set(... CACHE PATH) runs, and a cache
  REM entry that already exists keeps the type it was given.
  REM
  REM WHY THIS IS SAFE RATHER THAN A PORT: slang-gfx, which Falcor links, still
  REM ships in 2026.13.1, and its header gained five types between the two
  REM versions and lost none. The legacy slang.h names Falcor uses moved into
  REM slang-deprecated.h, which slang.h includes unconditionally.
  REM
  REM USD is off: it is the single largest thing in the Falcor build, it pulls
  REM in boost and openvdb, and v2 loads .vox files and nothing else.
  REM The system version is pinned because Falcor's presets ask for a Windows
  REM 10 SDK that is no longer what gets installed.
  "%CMAKE%" -S "%FALCOR_DIR%" -B "%OUT%" -G "Ninja Multi-Config" ^
    -DCMAKE_MAKE_PROGRAM="%NINJA%" ^
    -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl ^
    -DFALCOR_EXTERNAL_APP_DIR="%HERE:\=/%" ^
    -DFALCOR_ENABLE_USD=OFF ^
    -DFALCOR_LOCAL_SLANG=ON ^
    -DFALCOR_LOCAL_SLANG_DIR="%HERE:\=/%/external/slang" ^
    -DFALCOR_LOCAL_SLANG_BUILD_DIR:STRING=. ^
    -DV2_D3D12_PREVIEW=%PREVIEW% ^
    -DV2_LIVE=%LIVE%
  if errorlevel 1 ( echo v1: configure failed. & exit /b 1 )
)

REM --- build ------------------------------------------------------------------
echo   ninja %CONFIG%
"%CMAKE%" --build "%OUT%" --config %CONFIG% --target v1
if errorlevel 1 (
  echo.
  echo v1: build failed -- nothing was changed. The previous build still runs.
  echo     If the link failed, close any running v1.exe and build again.
  exit /b 1
)
REM ...AND THE PRE-LAUNCH LOADING SCREEN beside it (src/platform/splash_host.cpp -- run.bat shows it while it builds).
REM Not fatal: a game without it still starts, run.bat just shows nothing while it builds.
if /i not "%LIVE%"=="ON" (
  "%CMAKE%" --build "%OUT%" --config %CONFIG% --target voxelbit-splash
  if errorlevel 1 echo v1: the pre-launch loading screen did not build -- the game is fine
)

REM --- ...AND SAY WHEN THE EXE WAS WRITTEN ------------------------------------
REM
REM "built" is not the same as "relinked". A build that finds nothing to do
REM prints exactly the same cheerful line as one that recompiled the world, and
REM on 2026-09-14 that cost a full round trip: an app.h change was reported as
REM built, the engine that got launched was the one from before it, and the
REM behaviour report that came back described code that no longer existed.
REM Reading the SOURCE cannot settle that question -- only the binary can.
REM
REM The write time is the one fact that separates the two. If it is not within
REM a few seconds of now, nothing was linked and whatever you are about to test
REM is the previous build.
for %%F in ("%OUT%\bin\%CONFIG%\v1.exe") do echo built %%~fF  ^(written %%~tF^)

REM The live build is never packaged, so whether the shipped exe is stale is not its question.
if "%LIVE%"=="ON" exit /b 0

REM --- ...AND THE SHIPPED EXE IS NOW A BUILD BEHIND ---------------------------
REM
REM dist\voxelbit.exe is a SNAPSHOT of a past build, not a link to this one.
REM A stale one still launches and still plays, which is what makes it dangerous:
REM the bug you just fixed is still in it, and the hour goes into chasing a ghost.
REM
REM This does NOT repackage. Packaging reads 530 MB, writes 780 MB and takes
REM minutes, against a relink of a few seconds; hanging it off every build would
REM make a one-line change cost a full package. It prints one line instead, and
REM only when there is something to say -- no dist means nobody is shipping yet.
REM See tools/package.py --check, and the rule in CLAUDE.md that says when the
REM exe must actually be refreshed.
REM ...AND IT IS AT THE ROOT, NOT IN dist\. package.py writes OUT_SETUP to
REM the repository root and always has; this tested a path nothing has ever
REM written, so the staleness line could not fire. dist\ is swept after every
REM package now (user 2026-09-22), which would have made it permanently false.
if exist "%~dp0..\website\voxelbit.exe" (
  for /f "delims=" %%P in ('python "%~dp0..\tools\package.py" --check 2^>nul') do echo   %%P
)
exit /b 0
