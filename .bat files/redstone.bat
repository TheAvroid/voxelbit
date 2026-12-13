@echo off
REM ---------------------------------------------------------------------------
REM redstone.bat -- REDSTONE ON A WHITE DECK (user 2026-12-12: "make me a redstone.bat. give me a flat white voxel platform.
REM give me light grey 1 meter x 1 meter grid lines. install it with blink. put the bitclients lever object and connect it to
REM red wire. when the red wire is off, its diffuse, when its on it is emmissive ... make it travel correctly" + "also find
REM my lightbulb.vox file and put it at the end of the redstone wire").
REM   The asset editor's white deck (16 m, light grey rules every metre), BitClient's lever (bitclient\vox\lever.vox), a
REM   red wire down one row of cells and your lightbulb (source\wip\technology\lightbulb.vox) at its end.
REM   CLICK THE LEVER (left or right): the power runs down the wire one piece a redstone tick (0.1 s), lit pieces glowing,
REM   and lights the bulb when it gets there; flip it back and the power drains down the line the same way.
REM   The code: engine\src\ui\app_redstone.cpp (+ ui\redstone.h), only under V2_REDSTONE -- no other launcher sees it.
REM   V2_REDSTONE_TICK=s: another speed (seconds a piece).
REM
REM UNDER BLINK, AS earth.bat: engine\build-live under blink -- an edit to engine\src reloads in the running game, and a
REM restart (Ctrl+F8) comes back on an exe rebuilt with every edit. One blink game at a time: it will not start while
REM earth.bat, test.bat, asset.bat, loading.bat, ui.bat or another blink launch runs (nor they while it does).
REM
REM YOUR SAVES ARE NEVER TOUCHED: the game runs on its own LOCALAPPDATA (engine\build-live\redstone-appdata) with a fresh
REM copy of your settings and window place each start, and writes nothing back.
REM Logs: engine\build-live\redstone-live.log (the launcher), engine\build-live\redstone-game.log (the game).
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
set "LOG=%OUT%\redstone-live.log"
set "GAMELOG=%OUT%\redstone-game.log"

REM -- NO TERMINALS: this copy restarts the script HIDDEN (from a private copy in %TEMP%, so an edit to this file while
REM    it loops cannot change the lines cmd is reading -- see asset.bat) and closes. ------------------------------------
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-redstone-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-redstone-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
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
echo redstone: %date% %time% -- the redstone deck, under blink
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)
if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run redstone.bat once with VOXELBIT_NOBUILD=0 to build it.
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
REM THE RIG (engine\src\ui\app_redstone.cpp) and the deck's light grey rules (world\world_level.cpp buildStage)
set "V2_REDSTONE=1"
REM ITS OWN LOCALAPPDATA, so no round reads or writes your saves (position, kit, houses, settings)
set "REAL_LOCALAPPDATA=%LOCALAPPDATA%"
set "SCRATCH=%OUT%\redstone-appdata"
if not exist "%SCRATCH%" mkdir "%SCRATCH%"
REM the deck straight away (--stage), no map under it, no wind, late morning
set GAMEARGS=--loading-window --no-clip --no-dome --stage --no-wind --time 11 --exposure 0.5 %ARGS%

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
title voxelbit redstone -- live reload
del "%OUT%\run.starting" 2>nul
REM ...your settings and window place, copied fresh each round (the game never writes them back)
for %%F in (voxelbit-settings.txt voxelbit-window.txt voxelbit-license.txt) do (
  if exist "%REAL_LOCALAPPDATA%\%%F" copy /y "%REAL_LOCALAPPDATA%\%%F" "%SCRATCH%\%%F" >nul
)
echo.
echo redstone: start %ROUND% under blink -- %time%
set "LOCALAPPDATA=%SCRATCH%"
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% %BLINKSTATUS% "%EXE%" %GAMEARGS%
set "GAMECODE=%errorlevel%"
set "LOCALAPPDATA=%REAL_LOCALAPPDATA%"
if not "%GAMECODE%"=="75" (
  echo redstone: the game ended with code %GAMECODE%
  exit /b 0
)
echo redstone: restart asked ^(Ctrl+F8^) -- again, rebuilt if anything changed
call :buildifstale
if errorlevel 1 exit /b 1
goto :round

REM EACH ROUND COMES BACK WITH EVERY EDIT IN IT: an exe older than any source is rebuilt (build.bat live + the compile
REM commands) before the next round. Exit 1 = the build failed (the reason is above, in redstone-live.log).
:buildifstale
if "%VOXELBIT_NOBUILD%"=="1" exit /b 0
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 exit /b 0
echo live: sources changed since the exe was built -- rebuilding it first
echo starting> "%OUT%\run.starting"
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo live: the build failed -- fix it and run redstone.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0
