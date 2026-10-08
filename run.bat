@echo off
REM ---------------------------------------------------------------------------
REM run.bat IS THE LIVE LAUNCHER since 2026-10-04 (it was live.bat; user: "remove
REM run.bat ... just name live.bat to run.bat. but make an option to restore").
REM The old plain launcher (runs engine\build\ as it is: no build, no blink) is
REM kept at tools\run-plain.bat; tools\restore-plain-run.bat puts it back as
REM run.bat and this one back as live.bat.
REM ---------------------------------------------------------------------------
REM run.bat -- run voxelbit with LIVE CODE RELOAD: edit, save, and the running
REM game picks the change up. No quit, no rebuild, no 17 s boot, no walking back.
REM
REM   1. builds the live dev build (engine\build.bat live -> engine\build-live\);
REM      the first time that also builds Falcor into it and takes a few minutes
REM   2. starts the game under blink, the hot-patcher, with the plain launcher's defaults
REM   3. hides every console: the build and reload log go to engine\build-live\run.log
REM
REM Then edit anything under engine\src and save. This window prints
REM "Building ...", then "Linked in N ms" ~25 s later, and the game is running
REM the new code from its next call of whatever you changed -- same spot, same
REM world, same state. A compile error prints here and changes nothing.
REM
REM WHAT NEEDS A RESTART (quit, run this again):
REM   * changing what a class or struct STORES (adding/removing/reordering
REM     members) -- objects already in memory still have the old layout
REM   * a new global or static that needs a constructor -- it is never run
REM   * throwing an exception type the game never threw before (blink refuses)
REM   * the .cu CUDA kernels and anything in Falcor
REM   * code that is only ever reached from a loop that never returns
REM Shaders (engine\shaders) are not reloaded by this.
REM
REM WHAT YOU GET IS NOT THE SHIPPED EXE. This runs engine\build-live\, built
REM with three extra flags blink needs (see V2_LIVE in engine\CMakeLists.txt).
REM build.bat, the plain build (engine\build\) and the packaged game are untouched.
REM
REM Arguments pass straight through to the game, exactly like the plain launcher:
REM   run.bat                       the Tahoe pine forest
REM   run.bat --terrain-classic     the old world
REM
REM blink: C:\Users\mrwbh\blink-hotreload (crosire/blink, BSD-2, patched for
REM this engine: header edits, ninja builds, safe patching of a multithreaded
REM game). Set BLINK to use another copy.
REM ---------------------------------------------------------------------------
setlocal
REM The hidden copy runs from %TEMP% (see VOXELBIT_SELF below), so it is told
REM where the repo is rather than working it out from where it sits.
set "ROOT=%~dp0"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\run.log"
set "GAMELOG=%OUT%\game.log"

REM -- NO TERMINALS (user 2026-10-04: "when I launch the game with the new
REM    run.bat hide the terminals that open") ---------------------------------
REM This copy restarts the script HIDDEN and closes (a double-clicked .bat
REM still flashes for a moment -- Windows draws that window before any line
REM of it runs). The hidden copy writes everything to engine\build-live\run.log
REM -- the build, and blink's reload log -- and blink starts the game with NO
REM console of its own (--game-log), its output in engine\build-live\game.log.
REM A failure is written to run.log and nothing pops up; reloads say so on
REM screen (see engine\src\platform\livereload.h).
REM
REM The arguments ride in VOXELBIT_ARGS rather than on a command line, so no
REM path or quote has to survive cmd -> PowerShell -> cmd.
REM
REM   set VOXELBIT_SHOW=1 & run.bat     the old way: a visible console, no logs
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
REM ...AND IT RUNS A COPY OF THIS FILE, NOT THIS FILE (user 2026-10-04: "the game
REM keeps opening when I close it down"). cmd reads a .bat a line at a time from
REM a byte offset, so editing run.bat while a launch was still in it (the hidden
REM copy lives as long as the game) made cmd resume mid-line in the new text when
REM the game closed -- "'which' is not recognized" -- and run the launch lines
REM AGAIN, reopening the OLD exe without a build. A private copy in %TEMP% cannot
REM change under it. Copies older than a day are swept here -- by CreationTime, and
REM never this launch's own copy: copy keeps run.bat's LastWriteTime, so once run.bat
REM was a day unedited the sweep deleted the copy it had just made and the launch
REM died silently (user 2026-10-06: "the run.bat isnt working").
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-run-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-run-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
REM ...AND A SMALL "voxelbit is starting" NOTE while the hidden copy builds
REM (user 2026-10-04: "the run.bat doesnt work from the taskbar" -- it did, after
REM 40 silent seconds of building). tools\starting.ps1 closes itself when the
REM game starts or the build fails. set VOXELBIT_NONOTE=1 to go without it.
set "VOXELBIT_NOTE=%ROOT%\tools\starting.ps1"
if "%VOXELBIT_NONOTE%"=="1" set "VOXELBIT_NOTE="
REM ...AND ONE AT A TIME (user 2026-10-04: "the game keeps opening when I close it down"): the
REM silent build made a second click look necessary, and each click queued a game. A click while
REM blink runs (the game is up) or while a copy is building (run.starting, under 15 min old) does nothing.
set "VOXELBIT_MARK=%OUT%\run.starting"
REM ...AND NO BUILD AT ALL WHEN NOTHING CHANGED (user 2026-10-04: "we didnt need that before these
REM new real time editing changes"). The newest file under engine\src and engine\shaders (and
REM CMakeLists.txt, build.bat) against the built exe: older means the exe is current, so the
REM hidden copy skips build.bat (whose deploy steps re-copy Falcor's folders on every run) and the
REM compile-command regeneration, and no "starting" note is shown -- a launch is as quick as the
REM plain one was. VOXELBIT_STALE carries the answer; VOXELBIT_BUILD=1 forces the build.
set "VOXELBIT_ENGINE=%ROOT%\engine"
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-Process blink -ErrorAction SilentlyContinue) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; $e = $env:VOXELBIT_ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; $stale = '1'; if ((Test-Path $exe) -and $env:VOXELBIT_BUILD -ne '1') { $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if (-not ($src | Where-Object { $_.LastWriteTime -gt $t })) { $stale = '0' } }; $env:VOXELBIT_STALE = $stale; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF; if ($stale -eq '1' -and $env:VOXELBIT_NOTE -and (Test-Path $env:VOXELBIT_NOTE)) { Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-WindowStyle','Hidden','-File',$env:VOXELBIT_NOTE }"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
REM the "already starting" mark -- see VOXELBIT_MARK above; gone once the game runs or the build fails
echo starting> "%OUT%\run.starting"
REM Nothing pops up on a failure either (user 2026-10-04: "stop opening up note
REM pad"): the reason is in run.log, and that is all.
call :main > "%LOG%" 2>&1
del "%OUT%\run.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)

if "%VOXELBIT_STALE%"=="0" if exist "%EXE%" (
  echo live: nothing changed since the last build -- starting it as it is
  goto :built
)
echo live: building the live dev build ^(engine\build-live^) ...
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo.
  echo live: the build failed -- fix it and run this again.
  exit /b 1
)
:built

REM blink compiles from THIS environment, and cl.exe needs MSVC's INCLUDE/LIB.
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
  echo live: could not enter the MSVC environment ^(vcvars64.bat^).
  exit /b 1
)

REM The same defaults as the plain launcher (tools\run-plain.bat).
set "PINES=%ROOT%\game\assets\foilage\pine9"
set "DECOR=%ROOT%\game\assets\decoration"
if not exist "%PINES%\pine_1.vox" set "PINES="
set "WORLD=--tahoe"
echo(%ARGS% | findstr /i /c:"--terrain-classic" /c:"--dem " /c:"--acadia" /c:"--ouachita" /c:"--colorado" /c:"--lauterbrunnen" /c:"--rocky" /c:"--tahoe" >nul && set "WORLD="
set "GAMEARGS=--loading-window %WORLD% %ARGS%"
if not "%PINES%"=="" set "GAMEARGS=--pines "%PINES%" --decor "%DECOR%" %GAMEARGS%"

REM What blink runs when a file under engine\src changes: the compile of the
REM object file(s) that file went into, with the build's own flags. It never
REM links -- the running exe is locked -- and the next run.bat relinks.
REM
REM EVERY OBJECT (2026-10-04): the engine is ~60 translation units now -- one
REM per topic (src\platform\app_*.cpp, src\world\world_*.cpp, a .cpp beside
REM each big class's header). blink reads from the PDB which files each was
REM compiled from and rebuilds only the affected one(s), 8 at a time. The list
REM is a FILE (build-live\live-objects.txt, blink --object-builds): sixty
REM object/command pairs do not fit on a cmd line.
REM
REM THE COMPILER DIRECTLY, NOT NINJA (user 2026-10-04: "can we make this
REM faster?") -- see engine\tools\live-compile.ps1, which asks ninja once, here,
REM for the exact commands. Regenerated on every start, so a changed flag in
REM CMakeLists.txt is picked up by the next run.bat; if anything goes wrong,
REM blink falls back to running ninja on main and gen only -- a reload of any
REM other object then waits for the next start.
set "NINJA=%ENGINE%\external\falcor\tools\.packman\ninja\ninja.exe"
set "OBJ_MAIN=external_app\CMakeFiles\v1.dir\Release\src\platform\main.cpp.obj"
set "OBJ_GEN=external_app\CMakeFiles\v1.dir\Release\src\platform\gen.cpp.obj"
set "LCFAIL=0"
REM ...and regenerated whenever the build files, or this script that writes
REM them, are newer than the list -- or the /Z7 precompiled header the live
REM compiles use is missing (see live-compile.ps1). A stale list once made
REM EVERY reload of a session fail (2026-10-05). blink checks the same thing
REM again before each build (--refresh below), for a CMake run mid-session.
set "LCSTALE=1"
if "%VOXELBIT_STALE%"=="0" if exist "%OUT%\live-objects.txt" if exist "%OUT%\live-pch\cmake_pch.pch" (
  powershell -NoProfile -Command "$o = Get-Item $env:OUT\live-objects.txt; $p = Get-Item $env:OUT\live-pch\cmake_pch.pch; $zi = Get-Item $env:OUT\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch -ErrorAction SilentlyContinue; if ($zi -and $zi.LastWriteTime -gt $p.LastWriteTime) { exit 1 }; if (@(Get-Item $env:OUT\build-Release.ninja, $env:OUT\CMakeFiles\impl-Release.ninja, $env:ENGINE\tools\live-compile.ps1 -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt $o.LastWriteTime }).Count -eq 0) { exit 0 } else { exit 1 }"
  if not errorlevel 1 set "LCSTALE=0"
)
if "%LCSTALE%"=="0" goto :lcdone
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All
if errorlevel 1 set "LCFAIL=1"
:lcdone
if "%LCFAIL%"=="1" (
  set BLINKBUILD=--build "%NINJA% -C %OUT% -f build-Release.ninja %OBJ_MAIN% %OBJ_GEN%"
) else (
  set BLINKBUILD=--object-builds "%OUT%\live-objects.txt"
)

REM Hidden: no console for the game either -- see the note at the top.
set "BLINKHIDE="
if "%VOXELBIT_HIDDEN%"=="1" set BLINKHIDE=--game-log "%GAMELOG%"

REM -- STAYING LIVE (2026-10-08, "how can you improve the blink architecture so
REM    that it can stay live as much as possible?") ---------------------------
REM   --layout-root   blink refuses a reload that changes what the running game
REM                   keeps in memory -- a member added to anything ForestApp
REM                   holds, a resized global -- instead of linking it and the
REM                   game crashing frames later (the cow count, 10-04). The HUD
REM                   says "needs a restart" and why. See blink's layout_check.
REM   --refresh       the compile commands, regenerated before a build if the
REM                   build files changed mid-session.
REM   A crash IN reloaded code undoes that reload instead of ending the game
REM   (the engine's frame guard asks blink -- platform/livereload.h).
set BLINKSAFE=--layout-root v2::ForestApp --refresh "powershell -NoProfile -ExecutionPolicy Bypass -File %ENGINE%\tools\live-compile.ps1 -Ninja %NINJA% -Out %OUT% -All" --refresh-input "%OUT%\build-Release.ninja" --refresh-input "%OUT%\CMakeFiles\impl-Release.ninja" --refresh-input "%ENGINE%\tools\live-compile.ps1" --refresh-input "%OUT%\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch" --refresh-output "%OUT%\live-objects.txt"
if "%LCFAIL%"=="1" set "BLINKSAFE="

REM -- A RESTART KEEPS YOUR PLACE -------------------------------------------
REM The game writes where you are (build-live\resume.txt) every couple of
REM seconds, as game arguments (--cam-x --cam-z --yaw --pitch --time [--fly]).
REM It exits 75 for "restart where I am" (Ctrl+F8, or /restart): this rebuilds
REM and starts it again with those appended -- the same spot, facing the same
REM way, the same time of day (see v2::liveResumeWrite). And a CRASH (a negative NTSTATUS, or
REM abort's 3) while you were playing -- resume.txt under 30 s old -- brings
REM it back the same way, at most three times a session. A quit (0) or a kill
REM from Task Manager (1) ends it, as always.
set "RESUMEFILE=%OUT%\resume.txt"
set "RESUMEARG="
set "RELAUNCHES=0"

:launch
title voxelbit live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting the game under blink. Edit engine\src and save; reloads print here.
echo.
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% "%EXE%" %GAMEARGS% %RESUMEARG%
set "GAMECODE=%errorlevel%"
echo live: the game exited with code %GAMECODE%
if "%GAMECODE%"=="75" goto :restartinplace
if %GAMECODE% GEQ 0 if not "%GAMECODE%"=="3" exit /b 0
if %RELAUNCHES% GEQ 3 (
  echo live: it crashed a fourth time this session -- not bringing it back again.
  exit /b 0
)
powershell -NoProfile -Command "if ((Test-Path $env:RESUMEFILE) -and ((Get-Date) - (Get-Item $env:RESUMEFILE).LastWriteTime).TotalSeconds -lt 30) { exit 0 } else { exit 1 }"
if errorlevel 1 (
  echo live: it crashed before you were playing -- not relaunching.
  exit /b 0
)
set /a RELAUNCHES+=1
echo live: it CRASHED -- bringing it back where you were ^(%RELAUNCHES% of 3^). See bin\Release\v2-crash.log.
goto :resumeargs

:restartinplace
echo live: restart asked for -- rebuilding, then back where you were
echo starting> "%OUT%\run.starting"
if defined VOXELBIT_NOTE if exist "%VOXELBIT_NOTE%" start "" powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%VOXELBIT_NOTE%"
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo live: the build failed -- fix it and run run.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All

:resumeargs
REM The last line the game wrote, as it is: later flags win, so these override
REM any --cam-x/--yaw/--time given to run.bat itself.
set "RESUMEARG="
if exist "%RESUMEFILE%" for /f "usebackq delims=" %%L in ("%RESUMEFILE%") do set "RESUMEARG=%%L"
echo live: resuming with %RESUMEARG%
goto :launch
REM THE WINDOW GOES WITH THE GAME (user 2026-10-04: "make the voxelbit live
REM reload terminal close automatically when I exit the game"). A crash still
REM leaves engine\build-live\bin\Release\v2-crash.log; only a failed BUILD,
REM above, holds the window open -- and only when VOXELBIT_SHOW=1 made one.
