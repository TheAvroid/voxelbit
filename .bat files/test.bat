@echo off
REM ---------------------------------------------------------------------------
REM TEST.BAT (was WATER.BAT, renamed 2026-12-06) -- THE WATER REDONE FOR REALISM, ON ITS OWN (user 2026-11-28: "find me another high quality water library. I want to
REM completely rethink what we do for water. We're going for realism" -> Crest -> "go ahead on its own water.bat file. simulate a
REM pond"). Big Beaver pond, 1 km of the North Cascades cut from dia100 (engine\tools\bakecrop.py -> source\places\pond\bake\
REM pond1.*), home on its north shore looking south over the water. earth.bat is untouched: everything here is this file's
REM own settings.
REM
REM UNDER BLINK, AS asset.bat (user 2026-11-28: "does it run like asset.bat?" -> "yes"): engine\build-live under blink, so an
REM edit to engine\src reloads in the running game; it builds the live tree when the source is newer, comes back where you
REM were after a crash (up to three times) and on Ctrl+F8. One blink game at a time: it will not start while asset.bat,
REM ui.bat or another blink launch is running. (The plain engine\build launcher it replaces: backups\water.bat.plain-2026-11-28)
REM Logs: engine\build-live\test.log, test-game.log. VOXELBIT_SHOW=1 a visible console;
REM VOXELBIT_NOBUILD=1 start the last live build as it is.
REM
REM   THE RIPPLES (V2_RIPPLES=1 -- engine\src\render\ripplesim.h, shaders\RippleSim.cs.slang): Crest's dynamic waves -- a
REM   damped wave equation on 51 m of 10 cm cells round you, added to the waves. Wading, swimming and the odd fish rising
REM   make rings that run out, fade and cross. V2_RIPPLE_SPEED (m/s, 0.6), V2_RIPPLE_TAU (s a ring lives, 6).
REM   THE FISH make them too (user 2026-11-28: "have the fish cause ripples in the water, like the player"): every real fish
REM   swimming within 0.8 m of the top pushes a wake, harder the faster and the shallower (app_frame.cpp); V2_RIPPLE_FISH=0
REM   none.
REM   THE POND'S WAVES: JONSWAP's fetch laws, 800 m of fetch in a fresh 7.5 m/s breeze -- ~11 cm waves peaking near 2 m, no
REM   ripple under 0.8 m (V2_WATER_SHORTEST); V2_WATER_PEAK_MIN lets a lake's sea go under its 2 m floor (--water smooth).
REM   THE POND'S BED: layers cascading down to 10 m (V2_POND_TERRACES, V2_LAKE_MAX_DEPTH) -- not the 60 m a big lake's rule gives.
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\test.log"
set "GAMELOG=%OUT%\test-game.log"

REM -- NO TERMINALS: this copy restarts the script HIDDEN (from a private copy in %TEMP%, so an edit to this file while
REM    the game runs cannot change the lines cmd is reading -- see asset.bat) and closes. --------------------------------
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-test-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-test-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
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
echo test: %date% %time% -- earth.bat's lake (1 km), under blink
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)
REM (THE MAP: 1 km of earth.bats lake at local (-1973, -182) = world (6219, 16202) -- user 2026-11-29: "can you put a 1kmx1km
REM  section of [that] on water.bat... replace the current map". The pond stays in source\places\pond\bake\pond1.* -- set
REM  MAPDEM back to it to return)
REM THE 2 km MAP (user 2026-11-30: "expand our map in water.bat by 2kmx2km" / "but expand it north" / "switch map to the 2km
REM version"): lake3, cut from dia100 at (6219, 15702) -- lake1's south edge, a kilometre further north, 500 m wider each
REM side; its puddles filled, islands grown and shores smoothed (engine\tools\smoothshore.py). lake1 (1 km) is kept
set "MAPDEM=%ROOT%\source\places\lake\bake\lake3.vbdem"
if not exist "%MAPDEM%" (
  echo test: no map at %MAPDEM% -- cut it with engine\tools\bakecrop.py ^(see source\places\lake\bake\lake1.vbplace^)
  exit /b 1
)

if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run water.bat once with VOXELBIT_NOBUILD=0 to build it.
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
REM earth.bat's trees (every model, their reach and LOD), no reeds
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_NO_REEDS=1"
REM REFLEX 2 FRAME WARP, DEV TEST (user 2026-12-16: "Set up test.bat"): each frame re-projected to the newest mouse
REM look just before it is shown (engine\src\render\framewarp.h). Needs nvngx_latewarp.dll (NVIDIA's, out of THE FINALS,
REM never shipped) beside engine\build-live\bin\Release\v1.exe; without it the game says so in test-game.log and runs
REM as before. It starts OFF: ESC -> "reflex 2" turns it on (2026-12-16). Set V2_FRAMEWARP=0 here to hide the switch.
set "V2_FRAMEWARP=1"
REM THE POND = THE NEW WATER, held on ([L] -> water's "new water" switch; earth.bat's own is saved apart -- V2_NEW_WATER never
REM writes it). EVERY NUMBER OF IT LIVES IN THE ENGINE, NOT HERE (user 2026-11-28: "the new water on earth.bat doesnt match
REM the water on water.bat make sure they are exactly the same" -- this file's own V2_WATER_FETCH / V2_SMOOTH_WIND /
REM V2_WATER_SHORTEST / V2_WATER_PEAK_MIN / V2_LAKE_MAX_DEPTH / V2_GLACIAL_WATER / V2_POND_TERRACES / V2_RIPPLES and
REM --water-flags 573 are gone): ForestApp::applyNewWater (app_window.cpp) + kNewWater* (app_window.inl) -- the FFT sea in
REM a 7.5 m/s breeze over 800 m, nothing under 0.8 m; the glacial jade-cyan; the terms 0x23D (reflection on; caustics and
REM the small ripple normal off); the beds in organic layers cascading to 10 m and the smooth sand (clipground.cpp); the
REM ripples you and the fish make
set "V2_NEW_WATER=1"
REM THE WATER FLAT AGAIN, ONE LEVEL A BODY (user 2026-11-30: "I want you to make the water flat again on water.bat" / "as per
REM body of water"): no V2_EARTH_WATER here -- water.bat's own 1 m bodies, each connected stretch of water one level
REM THE BANKS ONE SMOOTH CURVE UP FROM THE WATER ("figure out the math involved on making the banks do a smooth transition from
REM water to bank"): every bank cut down to a curve rising from the water -- flat at the edge, then a steady slope (sand
REM 0.35, earth 0.7) -- and blended into the land; trees stand on the cut (clipground.cpp beachRampM, V2_BANK_CONE)
set "V2_BANK_CONE=1"
REM THE LIVE WATCHER (user 2026-11-30: "have a watcher looking at the scene ... and make changes in real time"): a request
REM file C:\voxelbit\live-watch\shot.req makes the game write that frame to live-watch\live.png and where it was taken to
REM live.txt -- quietly, no message (world\app_sun.cpp tickScreenshot). Code changes come in through blink as always
set "V2_SHOT_WATCH=C:\voxelbit\live-watch"
REM THE CLOUDS IN THE WATER (user 2026-11-28: "yes restore the cloud reflections on water.bat only"): the cumulus marched along
REM the water's reflected ray and laid over the reflected sky by its Fresnel (Trace.cs gCloudRefl, CumulusComposite)
REM ...OFF FOR NOW (user 2026-11-28 late: "keep the clouds reflections in code, but have them toggled off, but keep the tree
REM reflections"): the code stays (V2_WATER_CLOUDS=1 brings them back, on the [L] reflection row); the reflection row's
REM mirror ray -- the trees and banks in the water -- is unchanged
set "V2_WATER_CLOUDS=0"
REM THE /BENCH'S 8-BIT SOUNDS (user 2026-11-29: "can you add sounds from the 8 bit file to the crafting bench.. only in
REM water.bat for now") -- player/app_mapedit.cpp benchSfxOn: game/sound/bench_*.wav, here only
set "V2_BENCH_SFX=1"
REM (half the seashells -- user 2026-12-03: "reduce the seashells in half on water.bat"; 0.30 elsewhere)
set "V2_SHELL_P=0.15"
REM ([K]'s hand card in the main UI's look -- user 2026-12-03: "adjust the ui on water.bat")
set "V2_HAND_UI=1"
REM THE FOREST SUNBEAMS (user 2026-12-04, bitclient's sun rays -> "apply those 4 bulletpoints to water.bat"): a fine
REM  fog march over the first 22 m, forest air under the canopy measured from the player, 0.35 m near fog cells lifted
REM  4 m. Knobs: V2_RAYS_FOG (0.010 /m), V2_RAYS_NEAR (22), V2_RAYS_CELL (0.35), V2_RAYS_LIFT (4), V2_RAYS_ANISO (0.45)
REM  OFF 2026-12-04 (user: "turn off the rays" -- "in water.bat"); set it to 1 to bring them back
set "V2_FOREST_RAYS=0"
REM THE BLOCKY CLOUDS (user 2026-12-06: "import these clouds into our c++ voxelbit" -> "test these new clouds on water.bat....
REM then I want you to rename water.bat to test.bat. let me toggle with j keybind. only on test.bat"): our own blocky
REM clouds, made to look like bitclient's (engine\shaders\BlockyClouds.slang) -- on at the start, [J] flips them and the
REM Cumulus ones. Only here. V2_BLOCKY_CELL = a cell, metres (400). (THIS FILE WAS water.bat until 2026-12-06.)
set "V2_BLOCKY_CLOUDS=1"
set "WORLD=--clip-dem %MAPDEM% --no-dome --granite"
echo(%ARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
REM (THE KIT: a stone hoe alone, in hand -- user 2026-12-11: "on test.bat, only spawn me with a stone hoe"; was flint_and_steel)
set GAMEARGS=--loading-window --load-trace --build-mode --kit stone_hoe --water smooth %WORLD% %ARGS%

REM What blink runs when a file under engine\src changes: the compile of the object file(s) that file went into, with the
REM build's own flags (engine\tools\live-compile.ps1 -> build-live\live-objects.txt). It never links -- the running exe is
REM locked -- and the next start relinks. The compilers read build-live\live-mirror (--mirror), never engine\src.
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

REM A RESTART KEEPS YOUR PLACE: exit 75 (Ctrl+F8, /restart) relaunches with build-live\resume.txt's position; a crash while
REM you were playing (resume.txt under 30 s old) comes back the same way, at most three times a session.
set "RESUMEFILE=%OUT%\resume.txt"
set "RESUMEARG="
set "RELAUNCHES=0"

:launch
title voxelbit water -- live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting the pond under blink. Edit engine\src and save; reloads print here.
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

REM A RESTART COMES BACK WITH EVERY EDIT IN IT: an exe older than any source is rebuilt (build.bat live + the compile
REM commands) before a restart or a crash relaunch. Exit 1 = the build failed (the reason is above, in test.log).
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
  echo live: the build failed -- fix it and run water.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0
