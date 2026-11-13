@echo off
REM ---------------------------------------------------------------------------
REM vr.bat -- THE VR SHOWCASE on the PLAIN game build (engine\build, as run.bat) -- NO BLINK at all since 2026-11-06
REM (user: "remove blink from the game" ... "vr.bat still seems to ahve blink. remove it"): not the live build, so
REM nothing in it patches code or reloads shaders under you, and no "live"/"restart pending" notices. An edit shows on
REM the next launch: it builds engine\build first when the source is newer than its exe (if run.bat's game holds the exe
REM and the build cannot link, it starts the last build and says so in the log).
REM   Hidden; runs a COPY of itself from %TEMP% (editing this file while it runs is safe); refuses a second showcase.
REM   Logs: engine\build\vr.log (the launcher and its build), engine\build\vr-game.log (the game).
REM   VOXELBIT_SHOW=1 = a visible console; VOXELBIT_NOBUILD=1 = start the last build as it is.
REM
REM THE SHOWCASE (ui\app_room.cpp buildDeckVr / publishDeckVr, ui\vrheadset.h), --deck-vr: the Halo headset turning on a
REM white podium in a meadow (the game's grass, flowers, amanitas, rocks, nine deck trees, bushes, a buck and doe, a bear
REM and two cubs), under a blue sky cove, natural sunlight. Keys: W/S in and out, A/D round it, X + wheel the time of
REM day, [L] the showcase's settings (turn on/off, zoom), [Y] DLSS; no sound, no settings read or written.
REM DLSS performance + frame generation 3x, --exposure 0.5, the page's 30-degree lens.
REM (Under blink on engine\build-live 11-06 11:15 to 13:40 -- in git.)
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ since 2026-11-11 -- its space broke unquoted paths: VBROOT is the
REM  game folder itself, C:\voxelbit, resolved once; every path is built from it)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
set "ROOT=%VBROOT%\"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build"
set "EXE=%OUT%\bin\Release\v1.exe"
set "LOG=%OUT%\vr.log"
set "GAMELOG=%OUT%\vr-game.log"
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden

REM -- STAGE 1: hand over to a hidden copy of this file (never the file itself -- cmd reads a .bat by byte offset)
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-vr-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-vr-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
set "VOXELBIT_MARK=%OUT%\vr.starting"
REM (one showcase at a time: a v1.exe already showing it, or a launch still starting -- run.bat's game is no bar)
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'v1.exe' -and $_.CommandLine -match '--deck-vr( |$)' }) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
echo starting> "%OUT%\vr.starting"
call :main > "%LOG%" 2>&1
del "%OUT%\vr.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
echo vr: %date% %time% -- the plain build, no blink
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 goto :built
echo vr: the build is older than the source -- building engine\build first
call "%ENGINE%\build.bat"
if errorlevel 1 echo vr: the build did not finish ^(run.bat's game holding the exe?^) -- starting the last build
:built
if not exist "%EXE%" (
  echo vr: no exe at %EXE% -- the build failed, see this log
  exit /b 1
)
set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
set "WORLD=--no-clip --no-dome --deck-vr --time 11 --fov 30 --no-sound --dlss performance --fg 3x --exposure 0.5"
del "%OUT%\vr.starting" 2>nul
echo vr: starting the showcase
pushd "%OUT%\bin\Release"
if "%VOXELBIT_HIDDEN%"=="1" (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS% > "%GAMELOG%" 2>&1
) else (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS%
)
set "GAMECODE=%errorlevel%"
popd
echo vr: the showcase exited with code %GAMECODE%
exit /b 0
