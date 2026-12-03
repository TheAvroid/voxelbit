@echo off
REM ---------------------------------------------------------------------------
REM icon.bat -- THE ICON ROOM, UNDER BLINK (user 2026-12-02: "compile it with blink"). apple.bat's white room
REM (ui\app_room.cpp buildDeckApple / publishDeckApple, --deck-apple) held still (V2_ICON_ROOM) on engine\build-live under
REM blink, as asset.bat and water.bat: an edit to engine\src reloads in the running room; it builds the live tree when the
REM source is newer (a small "starting" note while it does), Ctrl+F8 restarts it.
REM   THE ROOM: left drag turns the camera round the model, the wheel zooms, shift + the wheel steps the take; the [L] card
REM   has the time of day, the sun's direction, the apple's turn and "save view" (source\wip\icon\icon-view.txt, read back
REM   at every launch -- V2_ICON_VIEW).
REM   ANY MODEL IN THE APPLE'S PLACE: drop a .vox file onto icon.bat (or: icon.bat "C:\path\thing.vox") -- it falls,
REM   bounces and spins as the apple does, at the apple's voxel size, with no bites and no leaf (V2_APPLE_VOX). Its own
REM   .vox must be ONE model (the mango: source\wip\culinary\mango_fruit.vox).
REM One blink game at a time: it will not start while earth.bat, asset.bat, water.bat or ui.bat runs.
REM Logs: engine\build-live\icon.log (the launcher, its build, blink's reloads), engine\build-live\icon-game.log (the game).
REM VOXELBIT_SHOW=1 a visible console; VOXELBIT_NOBUILD=1 start the last live build as it is.
REM (the plain engine\build launcher it replaces: backups\icon.bat.plain-2026-12-02)
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\icon.log"
set "GAMELOG=%OUT%\icon-game.log"
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden

REM -- STAGE 1: a .vox dropped on it is the model; then hand over to a hidden copy of this file (asset.bat's -- see there
REM    for why a COPY in %TEMP%, why hidden, and the one-at-a-time mark)
if /i "%~x1"==".vox" (
  set "V2_APPLE_VOX=%~f1"
  set "VOXELBIT_ARGS="
) else (
  set "VOXELBIT_ARGS=%*"
)
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-icon-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-icon-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_NOTE=%ROOT%\tools\starting.ps1"
if "%VOXELBIT_NONOTE%"=="1" set "VOXELBIT_NOTE="
set "VOXELBIT_MARK=%OUT%\run.starting"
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
if /i "%~x1"==".vox" (
  set "V2_APPLE_VOX=%~f1"
  set "ARGS="
) else (
  set "ARGS=%*"
)
call :main
if errorlevel 1 pause
exit /b 0

:main
echo icon: %date% %time% -- the live build, under blink
if defined V2_APPLE_VOX (echo icon: the model -- %V2_APPLE_VOX%) else (echo icon: the model -- the apple)
if defined V2_APPLE_AT echo icon: held still at %V2_APPLE_AT% s
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)
if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing.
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
REM (THE ICON ROOM'S OWN WAYS -- user 2026-12-02: held still, the left drag turns the camera round it, no words; see
REM  app_room.cpp iconRoom -- and its saved view, read at the start: app_room.cpp iconViewLoad)
set "V2_ICON_ROOM=1"
if not defined V2_ICON_VIEW set "V2_ICON_VIEW=%ROOT%\source\wip\icon\icon-view.txt"
set "WORLD=--no-clip --no-dome --deck-apple --time 11 --fov 30 --no-sound --dlss quality --fg off --exposure 0.5"
set GAMEARGS=--windowed --loading-window --load-trace %WORLD% %ARGS%

REM -- BLINK'S COMPILES (asset.bat's, word for word -- see there): the compiler directly, from the mirror, every object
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
set "BLINKHIDE="
if "%VOXELBIT_HIDDEN%"=="1" set BLINKHIDE=--game-log "%GAMELOG%"
set BLINKSTATUS=--status "%OUT%\blink-status.json"
set BLINKSAFE=--mirror "%ENGINE%\src" "%MIRROR%\src" --mirror "%ENGINE%\shaders" "%MIRROR%\shaders" --layout-root v2::ForestApp --refresh "powershell -NoProfile -ExecutionPolicy Bypass -File %ENGINE%\tools\live-compile.ps1 -Ninja %NINJA% -Out %OUT% -All -Mirror %MIRROR%" --refresh-input "%OUT%\build-Release.ninja" --refresh-input "%OUT%\CMakeFiles\impl-Release.ninja" --refresh-input "%ENGINE%\tools\live-compile.ps1" --refresh-input "%OUT%\external_app\CMakeFiles\v1.dir\Release\cmake_pch.cxx.pch" --refresh-output "%OUT%\live-objects.txt"
if "%LCFAIL%"=="1" set "BLINKSAFE="

REM -- CTRL+F8 RESTARTS IT (exit 75): rebuilt if the sources changed, started again. No resume of a place -- the room's
REM    camera is its own (the saved view), so build-live\resume.txt (the wood's place) is not appended here
:launch
title voxelbit icon -- live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting the icon room under blink. Edit engine\src and save; reloads print here.
echo.
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% %BLINKSTATUS% "%EXE%" %GAMEARGS%
set "GAMECODE=%errorlevel%"
echo live: the icon room exited with code %GAMECODE%
if not "%GAMECODE%"=="75" exit /b 0
echo live: restart asked for
call :buildifstale
if errorlevel 1 exit /b 1
goto :launch

REM -- A RESTART COMES BACK WITH EVERY EDIT IN IT (asset.bat's :buildifstale)
:buildifstale
if "%VOXELBIT_NOBUILD%"=="1" (
  echo live: VOXELBIT_NOBUILD -- starting the last build as it is
  exit /b 0
)
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = Join-Path $e 'build-live\bin\Release\v1.exe'; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 (
  echo live: the exe already has every edit -- no build
  exit /b 0
)
echo live: sources changed since the exe was built -- rebuilding it first
echo starting> "%OUT%\run.starting"
if defined VOXELBIT_NOTE if exist "%VOXELBIT_NOTE%" start "" powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "%VOXELBIT_NOTE%"
call "%ENGINE%\build.bat" live
if errorlevel 1 (
  echo live: the build failed -- fix it and run icon.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0
