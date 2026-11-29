@echo off
REM physics.bat -- THE PHYSICS SANDBOX, UNDER BLINK (user 2026-11-26: "what if you just created a physics.bat file installed
REM with blink so we can iterate quickly" -- for the step-by-step move from PhysX to Jolt: chunks/debris first, then felled
REM trees and severed bodies, animals, the car, then PhysX out). apple.bat's launcher (engine\build-live, blink --watch
REM engine\src: save an edit and it reloads in place; a change to a class layout or the libraries still needs a restart).
REM THE PLACE (user 2026-11-26: "get a very small 1kmx1km peice of our earth.bat world and put it in physics.bat for
REM testing... make sure this 1km area has trees"): source\places\physics\bake\phys1 -- a 1 km square of earth.bat's dia100
REM cut by engine\tools\bakecrop.py at world (-11500, 5250): the Skagit valley floor west of Newhalem, old forest (9,837
REM trees, 8,300 over 15 m), 2,596 boulders, slope ~7 deg, the river along its north edge, a forest road. 7 MB. You start
REM at its home (-100, -150) facing the river. THE KIT (user: "spawn the player with an axe and hunting rifle"): --kit
REM names them (in the wheel, the bare hand in front; back on every respawn). [B] build mode, so a cabin can be placed and
REM collapsed. Logs: engine\build-live\physics.log (blink) and physics-game.log (the game).
REM (was the 10 km Smokies, smk10, for its first hour)
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\physics.log"
set "GAMELOG=%OUT%\physics-game.log"

if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-physics-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-physics-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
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

if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run ui.bat once with VOXELBIT_NOBUILD=0 to build it.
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

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`call "%VSWHERE%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
if errorlevel 1 (
  echo live: could not enter the MSVC environment ^(vcvars64.bat^).
  exit /b 1
)

set "PINES=%ROOT%\game\assets\foilage\pine9"
set "DECOR=%ROOT%\game\assets\decoration"
if not exist "%PINES%\pine_1.vox" set "PINES="
set "VOXELBIT_DATA=C:\voxelbit"
set "VOXELBIT_HOME=C:\voxelbit"
REM earth.bat's tree settings (every tree model, their reach and LOD), no reeds; NOT its hitch watch or online count
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_NO_REEDS=1"
REM THE PHYSICS ON JOLT (user 2026-11-26: "go ahead with everything and put it exclusively on physics.bat"): every body and
REM static in Jolt Physics instead of PhysX (engine\src\player\joltworld.cpp). Set V2_JOLT=0 before launching for PhysX,
REM to compare the two on the same ground.
REM ...BACK ON PHYSX since 2026-11-28 (user: "I want you to replace jolt with the current physX implemntation" + "on
REM physics.bat"): earth.bat's PhysX, the shipped one. The Jolt code stays in the engine, off -- set V2_JOLT=1 before
REM launching to compare.
if not defined V2_JOLT set "V2_JOLT=0"
REM THE FALL SIMULATED TOO (user 2026-11-28: "does the tree turn into a rigid body at all?" -> "yes" to PhysX falling it):
REM no classic kinematic tilt (World::classicFell) -- the cut tree is a PhysX body from the cut on, nudged about its foot
REM and taken over by gravity. Unset V2_FELL_PHYSICS before launching for the tilt.
if not defined V2_FELL_PHYSICS set "V2_FELL_PHYSICS=1"
REM ...AND NOTHING SCRIPTED IN IT (user 2026-11-28: "remove the scripted fall"): no push off the stump, no lean assist --
REM gravity and what it touches only (World::fellRaw)
if not defined V2_FELL_RAW set "V2_FELL_RAW=1"
REM ...AND RAW PHYSICS ACROSS THE BOARD (user 2026-11-28: "I want raw physics" -> "do everything but 1"): no freezing,
REM no floor backstop or teleports, no corpse sink, no rise cap on timber, trees weighed trunk and crown apart
REM (World::rawPhysics). The absorb keeps its flight.
if not defined V2_RAW_PHYSICS set "V2_RAW_PHYSICS=1"
REM ...AND THE CHUNKS GO ONE AT A TIME, FROM THE TOP DOWN, when their minute is up (user 2026-11-28 -- as Jolt had it:
REM world_debris.cpp gExpirePick, 3 a frame, the highest first)
if not defined V2_EXPIRE_TOPDOWN set "V2_EXPIRE_TOPDOWN=1"
REM THE WATCH (user 2026-11-26: "setup the watcher for physics.bat and watch the game to observe everything going on"):
REM every floating or jittering piece said in physics-game.log as it happens + a summary every 5 s
REM (world\app_physwatch.cpp), and earth.bat's hitch line for every frame over 60 ms
set "V2_PHYS_WATCH=1"
set "V2_HITCH_LIVE=60"
set "WORLD=--clip-dem %ROOT%\source\places\physics\bake\phys1.vbdem --no-dome --granite --build-mode --kit stone_axe,hunting_rifle"
echo(%ARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
set GAMEARGS=--loading-window --load-trace %WORLD% %ARGS%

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

set "RESUMEFILE=%OUT%\resume.txt"
set "RESUMEARG="
set "RELAUNCHES=0"

:launch
title voxelbit physics -- live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting the game under blink. Edit engine\src and save; reloads print here.
echo.
"%BLINK%" --watch "%ENGINE%\src" %BLINKHIDE% %BLINKBUILD% %BLINKSAFE% %BLINKSTATUS% "%EXE%" %GAMEARGS% %RESUMEARG%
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
call :buildifstale
if errorlevel 1 exit /b 1
goto :resumeargs

:restartinplace
echo live: restart asked for -- back where you were
call :buildifstale
if errorlevel 1 exit /b 1

:resumeargs
set "RESUMEARG="
if exist "%RESUMEFILE%" for /f "usebackq delims=" %%L in ("%RESUMEFILE%") do set "RESUMEARG=%%L"
echo live: resuming with %RESUMEARG%
goto :launch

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
  echo live: the build failed -- fix it and run ui.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0

