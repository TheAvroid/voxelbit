@echo off
REM ---------------------------------------------------------------------------
REM fps.bat -- THE FOREST SHOOTER MAP, fpsforest (user 2026-11-08: "use our existing pine forest for the map and add
REM buildings and lanes like the redwoods map. put this on fps.bat" -- after "wipe the current fps.bat map", the voxel
REM level fps1). Our own 3-lane layout (not a copy of any CoD map) in the tallest pine + sequoia stand of tahoe80CC:
REM engine\tools\arcade_compose.py --out ...\fpsforest --buildings -- lanes, ridges, gaps, a dry creek, and a logging
REM camp: 2 fire lookouts (the height) + 6 log cabins on levelled pads (game\assets\build\fps-houses.txt, read through
REM V2_HOUSES_FILE with --build-mode). --fps-kit: the assault rifle in the hand, the pistol one scroll up, both loaded.
REM Arrives at spawn A (the .vbplace home). The plain build (engine\build) as vr.bat -- built first if the source is
REM newer. Hidden launch, one at a time; log engine\build\fps.log, the game's own fps-game.log.
REM ---------------------------------------------------------------------------
setlocal
set "ROOT=%~dp0"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build"
set "EXE=%OUT%\bin\Release\v1.exe"
set "LOG=%OUT%\fps.log"
set "GAMELOG=%OUT%\fps-game.log"
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden

set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-fps-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-fps-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
set "VOXELBIT_MARK=%OUT%\fps.starting"
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'v1.exe' -and $_.CommandLine -match 'fpsforest' }) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
echo starting> "%OUT%\fps.starting"
call :main > "%LOG%" 2>&1
del "%OUT%\fps.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
echo fps: %date% %time% -- the plain build, the forest map fpsforest
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 goto :built
echo fps: the build is older than the source -- building engine\build first
call "%ENGINE%\build.bat"
if errorlevel 1 echo fps: the build did not finish ^(run.bat's game holding the exe?^) -- starting the last build
:built
if not exist "%EXE%" (
  echo fps: no exe at %EXE% -- the build failed, see this log
  exit /b 1
)
set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_HOUSES_FILE=%ROOT%\game\assets\build\fps-houses.txt"
set "WORLD=--clip-dem %ENGINE%\assets\dem\fpsforest.vbdem --no-dome --granite --build-mode --fps-kit --time 13"
del "%OUT%\fps.starting" 2>nul
echo fps: starting the map
pushd "%OUT%\bin\Release"
if "%VOXELBIT_HIDDEN%"=="1" (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS% > "%GAMELOG%" 2>&1
) else (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS%
)
set "GAMECODE=%errorlevel%"
popd
echo fps: the game exited with code %GAMECODE%
exit /b 0
