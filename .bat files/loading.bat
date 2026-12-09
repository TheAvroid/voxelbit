@echo off
REM ---------------------------------------------------------------------------
REM loading.bat -- THE LOADING SCREEN, OVER AND OVER (user 2026-12-09: "create me a loading.bat. it only shows the loading
REM screen. when the loading is done, it just restarts").
REM   earth.bat's world (dia100, its trees and water) loads behind the loading screen as it does in the game; when the load
REM   is done THE BAR KEEPS RESTARTING (user, same day: "just have the loading bar keep restarting when its done loading"):
REM   the screen stays up, its ten voxels filling over and over, a fill every V2_LOADING_LOOP_S seconds (5); the game's
REM   window is never shown, and the game idles silent behind it (V2_LOADING_LOOP=1 -- engine\src\platform\app_frame.cpp
REM   + splash.h loopBar). (Until then the game ended at each load's end, exit 76, and this file started it again: still
REM   answered below, should anything exit 76.)
REM   TO STOP: the loading screen's close button [X] (exit 0) -- or a crash.
REM
REM UNDER BLINK, AS earth.bat (user 2026-12-09: "install it with blink"): engine\build-live under blink -- an edit to
REM engine\src reloads in the running round, and each new round starts on an exe rebuilt with every edit. One blink game at
REM a time: it will not start while earth.bat, test.bat, asset.bat, ui.bat or another blink launch runs (nor they while it
REM does). (It was a plain engine\build launcher for its first hours, the same day.)
REM
REM YOUR SAVES ARE NEVER TOUCHED: the game runs on its own LOCALAPPDATA (engine\build-live\loading-appdata) with a fresh
REM copy of your settings and window place each round, and writes nothing back.
REM Logs: engine\build-live\loading-live.log (the launcher), engine\build-live\loading-game.log (the game).
REM VOXELBIT_SHOW=1 a visible console; VOXELBIT_NOBUILD=1 the last live build as it is. Arguments pass through to the game.
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\loading-live.log"
set "GAMELOG=%OUT%\loading-game.log"

REM -- NO TERMINALS: this copy restarts the script HIDDEN (from a private copy in %TEMP%, so an edit to this file while
REM    it loops cannot change the lines cmd is reading -- see asset.bat) and closes. ------------------------------------
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-loading-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-loading-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
REM ...a small "voxelbit is starting" note while the hidden copy builds (VOXELBIT_NONOTE=1 to go without it)
set "VOXELBIT_NOTE=%ROOT%\tools\starting.ps1"
if "%VOXELBIT_NONOTE%"=="1" set "VOXELBIT_NOTE="
REM ...one at a time: a click while blink runs, or while a copy is building (run.starting, under 15 min old), does nothing
set "VOXELBIT_MARK=%OUT%\run.starting"
REM ...and no build when nothing under engine\src / engine\shaders (or CMakeLists.txt, build.bat) is newer than the exe
set "VOXELBIT_ENGINE=%ROOT%\engine"
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-Process blink -ErrorAction SilentlyContinue) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; $e = $env:VOXELBIT_ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; $stale = '1'; if ((Test-Path $exe) -and $env:VOXELBIT_BUILD -ne '1') { $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if (-not ($src | Where-Object { $_.LastWriteTime -gt $t })) { $stale = '0' } }; if ($env:VOXELBIT_NOBUILD -eq '1') { $stale = '0' }; $env:VOXELBIT_STALE = $stale; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF; if ($stale -eq '1' -and $env:VOXELBIT_NOTE -and (Test-Path $env:VOXELBIT_NOTE)) { Start-Process powershell -WindowStyle Hidden -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-WindowStyle','Hidden','-File',$env:VOXELBIT_NOTE }"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
echo starting> "%OUT%\run.starting"
call :main > "%LOG%" 2>&1
del "%OUT%\run.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
echo loading: %date% %time% -- the loading screen on a loop, under blink
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)
set "MAPDEM=%ROOT%\source\places\diablo\bake\dia100.vbdem"
if not exist "%MAPDEM%" (
  echo loading: no map at %MAPDEM%
  exit /b 1
)

if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run loading.bat once with VOXELBIT_NOBUILD=0 to build it.
    exit /b 1
  )
  echo live: VOXELBIT_NOBUILD -- starting the last build as it is, no build
  goto :built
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

set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
REM earth.bat's world, loaded the same way: every tree model, their reach and LOD, no reeds, the new water
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_NO_REEDS=1"
set "V2_NEW_WATER=1"
set "V2_FINE_BOX=4800 12800 7300 16800"
set "V2_BANK_CONE=1"
REM SILENT FOR NOW (user 2026-12-09: "turn off the volume of the loading screen for now. only on loading.bat"): no tick from the
REM loading screen (V2_SPLASH_MUTE), and the game's master volume 0 in this file's own copy of the settings (below, each round)
set "V2_SPLASH_MUTE=1"
REM THE LOOP: the game ends itself (76) the moment the loading screen is done
set "V2_LOADING_LOOP=1"
REM ITS OWN LOCALAPPDATA, so no round reads or writes your saves (position, kit, houses, settings)
set "REAL_LOCALAPPDATA=%LOCALAPPDATA%"
set "SCRATCH=%OUT%\loading-appdata"
if not exist "%SCRATCH%" mkdir "%SCRATCH%"
set GAMEARGS=--loading-window --build-mode --water smooth --clip-dem "%MAPDEM%" --no-dome --granite --forest-spawn %ARGS%

REM What blink runs when a file under engine\src changes: the compile of the object file(s) that file went into, with the
REM build's own flags (engine\tools\live-compile.ps1 -> build-live\live-objects.txt). It never links -- the running exe is
REM locked -- and the next round relinks. The compilers read build-live\live-mirror (--mirror), never engine\src.
set "NINJA=%ENGINE%\external\falcor\tools\.packman\ninja\ninja.exe"
set "MIRROR=%OUT%\live-mirror"
set "OBJ_MAIN=external_app\CMakeFiles\v1.dir\Release\src\platform\main.cpp.obj"
set "OBJ_GEN=external_app\CMakeFiles\v1.dir\Release\src\platform\gen.cpp.obj"
set "LCFAIL=0"
set "LCSTALE=1"
if "%VOXELBIT_STALE%"=="0" if exist "%OUT%\live-objects.txt" if exist "%OUT%\live-pch\cmake_pch.pch" (
  powershell -NoProfile -Command "$o = Get-Item $env:OUT\live-objects.txt; $p = Get-Item $env:OUT\live-pch\cmake_pch.pch; $zi = Get-Item $env:OUT\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch -ErrorAction SilentlyContinue; if ($zi -and $zi.LastWriteTime -gt $p.LastWriteTime) { exit 1 }; if (@(Get-Item $env:OUT\build-Release.ninja, $env:OUT\CMakeFiles\impl-Release.ninja, $env:ENGINE\tools\live-compile.ps1 -ErrorAction SilentlyContinue | Where-Object { $_.LastWriteTime -gt $o.LastWriteTime }).Count -eq 0) { exit 0 } else { exit 1 }"
  if not errorlevel 1 set "LCSTALE=0"
)
if "%LCSTALE%"=="0" goto :lcdone
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
if errorlevel 1 set "LCFAIL=1"
:lcdone
if "%LCFAIL%"=="1" (
  set BLINKBUILD=--build "%NINJA% -C %OUT% -f build-Release.ninja %OBJ_MAIN% %OBJ_GEN%"
) else (
  set BLINKBUILD=--object-builds "%OUT%\live-objects.txt"
)

REM Hidden: no console for the game either.
set "BLINKHIDE="
if "%VOXELBIT_HIDDEN%"=="1" set BLINKHIDE=--game-log "%GAMELOG%"

REM STAYING LIVE (see asset.bat): --layout-root refuses a reload that changes ForestApp's memory layout, --refresh
REM regenerates the compile commands mid-session, --mirror, --status (build-live\blink-status.json).
set BLINKSTATUS=--status "%OUT%\blink-status.json"
set BLINKSAFE=--mirror "%ENGINE%\src" "%MIRROR%\src" --mirror "%ENGINE%\shaders" "%MIRROR%\shaders" --layout-root v2::ForestApp --refresh "powershell -NoProfile -ExecutionPolicy Bypass -File %ENGINE%\tools\live-compile.ps1 -Ninja %NINJA% -Out %OUT% -All -Mirror %MIRROR%" --refresh-input "%OUT%\build-Release.ninja" --refresh-input "%OUT%\CMakeFiles\impl-Release.ninja" --refresh-input "%ENGINE%\tools\live-compile.ps1" --refresh-input "%OUT%\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch" --refresh-output "%OUT%\live-objects.txt"
if "%LCFAIL%"=="1" set "BLINKSAFE="
set "ROUND=0"

:round
set /a ROUND+=1
title voxelbit loading -- live reload
del "%OUT%\run.starting" 2>nul
REM ...your settings and window place, copied fresh each round (the game never writes them back)
for %%F in (voxelbit-settings.txt voxelbit-window.txt voxelbit-license.txt) do (
  if exist "%REAL_LOCALAPPDATA%\%%F" copy /y "%REAL_LOCALAPPDATA%\%%F" "%SCRATCH%\%%F" >nul
)
REM ...the copy's master volume 0 (yours untouched)
powershell -NoProfile -Command "$f = Join-Path $env:SCRATCH 'voxelbit-settings.txt'; if (Test-Path $f) { $l = @(Get-Content $f | Where-Object { $_ -notmatch '^volume ' }) + 'volume 0'; Set-Content -Path $f -Value $l -Encoding ascii }"
echo.
echo loading: round %ROUND% under blink -- %time%
set "LOCALAPPDATA=%SCRATCH%"
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% %BLINKSTATUS% "%EXE%" %GAMEARGS%
set "GAMECODE=%errorlevel%"
set "LOCALAPPDATA=%REAL_LOCALAPPDATA%"
if not "%GAMECODE%"=="76" (
  echo loading: the game ended with code %GAMECODE% -- the loop stops ^(the close button is 0^)
  exit /b 0
)
echo loading: round %ROUND% loaded -- again
call :buildifstale
if errorlevel 1 exit /b 1
goto :round

REM EACH ROUND COMES BACK WITH EVERY EDIT IN IT: an exe older than any source is rebuilt (build.bat live + the compile
REM commands) before the next round. Exit 1 = the build failed (the reason is above, in loading-live.log).
:buildifstale
if "%VOXELBIT_NOBUILD%"=="1" exit /b 0
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 exit /b 0
echo live: sources changed since the exe was built -- rebuilding it first
echo starting> "%OUT%\run.starting"
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo live: the build failed -- fix it and run loading.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0
