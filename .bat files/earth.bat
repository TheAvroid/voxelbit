@echo off
REM ---------------------------------------------------------------------------
REM earth.bat -- THE DIGITAL TWIN, THE SAME GAME AS run.bat IN ANOTHER PLACE (user 2026-11-11: "setup earth.bat exactly
REM like run.bat except its a different location. everything should load in on start" -> "could you erase whats on
REM earth.bat... and recenter the map on the lake" + "keep the 10kmx10km").
REM   DIABLO LAKE, NORTH CASCADES NATIONAL PARK -- 10 x 10 km round the lake (engine\tools\places.py 'diablo'): Diablo Dam,
REM   Ross Dam, the Diablo Lake Overlook (you arrive there, looking west down the lake), Colonial Creek, Thunder Arm.
REM   Baked like Tahoe from the public data (source\places\diablo\chain10.sh: USGS 1 m DEM + QL1 lidar 2016, NAIP,
REM   LANDFIRE) into source\places\diablo\bake\dia10 -- read from disk at the start, no streaming, nothing made as you go.
REM Everything else is run.bat's: the build check, the trees' reach and LODs, the deck, the online count, --granite,
REM --build-mode, the log kept for five sessions (engine\build\logs\earth-N.log), the loading screen while it builds.
REM The game's output goes to engine\build\earth.log. Arguments pass through to the game.
REM
REM UNDER BLINK, AS water.bat AND asset.bat (user 2026-11-29: "can you make earth.bat compile with blink"): engine\build-live
REM under blink -- an edit to engine\src reloads in the running game; it builds the live tree when the source is newer, comes
REM back where you were after a crash (up to three times) and on Ctrl+F8. One blink game at a time: it will not start while
REM water.bat, asset.bat, ui.bat or another blink launch runs. engine\build stays the publish tree (package.py), untouched here.
REM The plain engine\build launcher it replaces: backups\earth.bat.plain-2026-11-29.
REM BACK UNDER BLINK 2026-12-01 (user: "install earth.bat with blink again. make sure everything compiles"): taken from git
REM  branch saved/before-restore-2026-11-30, every setting of the day's plain earth.bat carried over; that plain one is kept
REM  as backups\earth.bat.plain-2026-12-01.
REM Logs: the game's own still engine\build\earth.log (five kept, engine\build\logs\earth-N.log); the launcher's
REM engine\build-live\earth-live.log. VOXELBIT_SHOW=1 a visible console; VOXELBIT_NOBUILD=1 the last live build as it is.
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build-live"
set "EXE=%OUT%\bin\Release\v1.exe"
if "%BLINK%"=="" set "BLINK=C:\Users\mrwbh\blink-hotreload\bin\blink.exe"
set "LOG=%OUT%\earth-live.log"
set "GAMELOG=%ENGINE%\build\earth.log"

REM -- NO TERMINALS: this copy restarts the script HIDDEN (from a private copy in %TEMP%, so an edit to this file while
REM    the game runs cannot change the lines cmd is reading -- see asset.bat) and closes. --------------------------------
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-earth-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-earth-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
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
echo earth: %date% %time% -- North Cascades, under blink
if not exist "%BLINK%" (
  echo live: blink not found at %BLINK%
  echo     Build it with C:\Users\mrwbh\blink-hotreload\build_blink.bat, or set BLINK.
  exit /b 1
)

REM (50 x 50 km since 2026-11-13 -- source\places\diablo\chain50.sh + chain50b.sh, the same centre; dia20 and dia10 are
REM  still on disk: put dia20 or dia10 back here to play the smaller maps; the 20 km earth.bat is source\places\diablo\earth.bat.dia20)
REM THE 80 KM NORTH CASCADES since 2026-11-20 (user: "build out the 80kmx80km north cascades map ... keep all the rules the
REM same"): dia80, the same middle, ~8 km into Canada (tools/ca_sources.py). dia50 kept beside it -- the old line:
REM BACK ON dia50 (user 2026-11-20, dia80 showing lines and dock outlines in its lakes, the speckled Ross Lake flats, walls
REM  and trenches at its height sources' seams, late loading: "back to dia50 while I fix") -- dia80 is cleaned offline,
REM  checked headless, then swapped back here.
REM BACK ON dia80 (2026-11-20 13:25, cleaned and checked headless: Ross Lake at full pool 488.4 m (reservoir_pool), the
REM  docks/booms/pens gone and every lake levelled (water_clean A-F), sand to the tree line, the border's gap strip refilled
REM  from GLO-30 (border_seam)). The dia50 line, to go back:
REM set "MAPDEM=%ROOT%\source\places\diablo\bake\dia50.vbdem"
REM THE 100 KM NORTH CASCADES since 2026-11-23 (user: "yes" to putting it on the main map): dia100, the same middle, ~18 km
REM  into Canada, lidar fillers where B16 did not fly; baked 11-23 03:31, cleaned (reservoir_pool, water_clean, shore_sand,
REM  border_seam) and checked headless (8.4-8.5 GB with 2x trees). The dia80 line, to go back:
REM set "MAPDEM=%ROOT%\source\places\diablo\bake\dia80.vbdem"
set "MAPDEM=%ROOT%\source\places\diablo\bake\dia100.vbdem"
REM THE SMOKIES BY DEFAULT (user 2026-11-14: "open earth.bat on the smokies on default"): the game starts there; Diablo is
REM the other place (--places). The 50 km Smokies (5 fps at first -- its 1359 bridge tiles all built at load and a peak-snow
REM copy of every tree; both fixed 11-14: 38 fps, 9 GB). smk10 is still on disk
set "SMKDEM=%ROOT%\source\places\smokies\bake\smk50.vbdem"
REM (ROCKY MOUNTAIN NATIONAL PARK 50 km REMOVED from the places 2026-11-23 -- user: "remove the rockies from the files and
REM  add the 10kmx10km joshua desert". It was source\places\rmnp\chain50.sh, baked 11-15, Bear Lake spawn.)
REM (JOSHUA TREE 10 km, added 2026-11-23 and DELETED the same day -- user: "delete joshua and joshua.bat", the map, its
REM  launcher and the engine code made for it)
REM YOSEMITE 50 km (user 2026-11-17, source\places\yosemite\chain50.sh + chain50b.sh, baked 11-17 14:31): Olmsted Point
REM spawn, 20.3 M trees (lidar in 39 windows, Meta canopy in 61), 18 new foothill tree models, 54 fps / 9.4 GB headless
set "YOSDEM=%ROOT%\source\places\yosemite\bake\yos50.vbdem"
REM YELLOWSTONE 50 km (user 2026-11-19: "the teleport tab is missing the other locations.. add the other locations including
REM yellowstone"): source\places\yellowstone\chain50.sh .. chain50f.sh + after50.sh -- FULLY BAKED 11-19 15:15 (100 of 100
REM lidar windows, rocks, moss, caves, roads, layers without soil colours, tint, water_fix, shore sand, 68 thermal areas
REM painted; OSM houses + town water skipped -- Overpass was down, user "skip the houses")
set "YELDEM=%ROOT%\source\places\yellowstone\bake\yel50.vbdem"
REM run.bat's: every tree on the asset editor's deck, the trees' reach (5.5 Mi slots: the models to ~4.7 km, no far-forest
REM columns) and their LOD, counted online on the website
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_ONLINE_FORCE=1"
REM (no reeds in Diablo's water -- user 2026-11-12: "remove the reeds from the water")
set "V2_NO_REEDS=1"
REM (THE FOREST THINNED 25% was here, 2026-11-27 night -> REMOVED 2026-11-28, user: "remove the 25% tree density... the 25%
REM  thinning we did earlier": every crown drawn again. set "V2_FOREST_THIN=25" brings it back -- treestream forestThinned)
REM (THE GPU'S OWN CRASH REPORT -- user 2026-11-13, "the game crashed": two GPU hangs that day, cause unknown -- D3D12
REM  DRED names the GPU operation that hung in crash.log. A little slower; remove once the hang is found)
set "V2_DRED=1"
REM (THE HITCH WATCH -- user 2026-11-24: "monitor the game as Im playing it to identify the hitching": a line in the log
REM  for every frame over 60 ms and 1.8x the recent -- "hitch:" -- text only. Remove once the hitching is found)
set "V2_HITCH_LIVE=60"
REM (THE LIVE CAMERA, as water.bat -- 2026-12-01, the black banks I could not see: shot.req in this folder -> live.png + live.txt, the frame without the interface, nothing on screen)
set "V2_SHOT_WATCH=C:\voxelbit\live-watch"
REM (the tree fills by their parts in the log -- 2026-12-01 hitch watch: "pre: trees update" 206-379 ms standing still; REMOVE with V2_HITCH_LIVE)
set "V2_SLOW_FILL=1"
REM (...and the top-level rebuilds over 5 ms by their stages -- the same hunt; remove with it)
set "V2_TLAS_PROF=1"
REM THE /BENCH'S 8-BIT SOUNDS (user 2026-11-29: "turn on the 8 bit sounds for the bench in earth.bat" -- water.bat's first):
REM player/app_mapedit.cpp benchSfxOn -- game/sound/bench_*.wav
set "V2_BENCH_SFX=1"
REM WHERE YOU LEFT IT (user 2026-11-29: "remember my position on earth.bat"): the launch resumes this map's line of
REM %LOCALAPPDATA%\voxelbit-lastpos-dev.txt (app_load.cpp V2_RESUME_POS) instead of starting at /home
set "V2_RESUME_POS=1"
REM ...AND THE KIT YOU HAD (user 2026-11-29: "when I spawn into earth.bat make sure to remember whats in my inventory"):
REM    loaded and saved in voxelbit-inventory-dev.txt -- the rest of a developer launch still starts fresh
set "V2_RESUME_KIT=1"
REM WATER.BAT'S WATER ACROSS THE WHOLE MAP (user 2026-11-29: "I want you to apply water.bat across earth.bats map"): the
REM new water held on as water.bat holds it -- one level a body, every bank eased into it, its beds, colour, breeze and ripples
set "V2_NEW_WATER=1"
REM WATER.BAT'S WATER AROUND THE MAIN LAKE (user 2026-12-01: "did you make earth.bat have water.bat same settings? the wall issue is still occuring"): one flat level per body of water in this box -- the lake (x 4914..6432, z 12974..15498) and the 2 km square water.bat was cut from -- at 1 m (clipground.cpp V2_FINE_BOX), and water.bat's bank curve (V2_BANK_CONE)
set "V2_FINE_BOX=4800 12800 7300 16800"
REM (OFF 2026-12-01 -- user: "Im still having the black shore issues" + "bridge isnt connected": on earth.bat the curve cut every bank map-wide, roads' embankments and dark earth banks too -- black trenches, a bridge left in the air. water.bat keeps it)
REM (ON AGAIN 2026-12-01 -- user: "do 2": with --water smooth the banks stood as walls over the lowered lakes; the curve now fades out within 12 m of any road -- none within 4 m -- so roads, embankments and bridge ends keep their ground: clipground.cpp gRoadGround)
set "V2_BANK_CONE=1"
REM THE RIPPLES (user 2026-12-01: "make the fish cause ripples in the water when they jump out and back in" -- "an actual
REM ripple ... make the ripple circular"): water.bat's ripple sim (engine\src\render\ripplesim.h) -- wading, swimming and every
REM fish leap (out and back in) drop round rings that run out, fade and cross, 51 m round you
set "V2_RIPPLES=1"
REM WATER.BAT'S 12-03 SETTINGS HERE TOO (user 2026-12-03: "can you port all of the things today implemented or fixed inside of
REM water.bat into earth.bat") -- the day's code (the campfire's Flow flame, embers, burn and shatter, the mallards, the birdsong
REM a quarter quieter, the hand in front of the bench's words, the shadows) is the one build both run; these were water.bat's own:
REM (half the seashells -- "reduce the seashells in half on water.bat"; 0.30 without it)
set "V2_SHELL_P=0.15"
REM ([K]'s hand card in the main UI's look -- "adjust the ui on water.bat")
set "V2_HAND_UI=1"
REM PHYSICS.BAT'S PHYSICS ON EARTH (user 2026-12-07: "go ahead and implement 1. felling physics 2. debris clean up 3. physics
REM log on earth.bat"), physics.bat's own lines:
REM  1. THE FELL: the cut tree a PhysX body from the cut on (V2_FELL_PHYSICS), nothing scripted in it -- no push off the
REM     stump, no lean assist (V2_FELL_RAW) -- and raw physics across the board: no freezing, no floor backstop or
REM     teleports, no corpse sink, trees weighed trunk and crown apart (V2_RAW_PHYSICS). Unset one before launching to undo.
if not defined V2_FELL_PHYSICS set "V2_FELL_PHYSICS=1"
if not defined V2_FELL_RAW set "V2_FELL_RAW=1"
if not defined V2_RAW_PHYSICS set "V2_RAW_PHYSICS=1"
REM  2. THE CLEAN-UP: the chunks go one at a time, from the top down, when their minute is up (gExpirePick, 3 a frame)
if not defined V2_EXPIRE_TOPDOWN set "V2_EXPIRE_TOPDOWN=1"
REM  3. THE WATCH: every floating or jittering piece said in the game log as it happens + a summary every 5 s
REM     (worldpp_physwatch.cpp)
set "V2_PHYS_WATCH=1"
REM (WATER SMOOTH, as water.bat -- user 2026-12-01, a shot from under the lake: "the water is artifacting ... I thought we fixed this on water.bat": the launch line's --water waveworks -> --water smooth; put waveworks back there to undo)
REM (THE MAP NOT BAKED YET: the place's chain log says how far its bake is -- no empty world is started)
if not exist "%MAPDEM%" (
  echo earth: Diablo Lake is still baking -- see source\places\diablo\chain50.log
  exit /b 1
)
if "%VOXELBIT_NOBUILD%"=="1" (
  if not exist "%EXE%" (
    echo live: no build to start -- %EXE% is missing. Run earth.bat once with VOXELBIT_NOBUILD=0 to build it.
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
REM THE GAME'S LOG KEPT FOR FIVE SESSIONS, as before (engine\build\logs\earth-N.log)
set "LOGS=%ENGINE%\build\logs"
if not exist "%LOGS%" mkdir "%LOGS%"
if exist "%LOGS%\earth-5.log" del /q "%LOGS%\earth-5.log"
if exist "%LOGS%\earth-4.log" move /y "%LOGS%\earth-4.log" "%LOGS%\earth-5.log" >nul
if exist "%LOGS%\earth-3.log" move /y "%LOGS%\earth-3.log" "%LOGS%\earth-4.log" >nul
if exist "%LOGS%\earth-2.log" move /y "%LOGS%\earth-2.log" "%LOGS%\earth-3.log" >nul
if exist "%LOGS%\earth-1.log" move /y "%LOGS%\earth-1.log" "%LOGS%\earth-2.log" >nul
if exist "%GAMELOG%" copy /y "%GAMELOG%" "%LOGS%\earth-1.log" >nul
REM NORTH CASCADES ON BOOT; the other places in the Esc menu's compass (--places) -- picking one relaunches the game on it
REM (that relaunch is a plain start of the same live exe, outside blink: back under blink, start earth.bat again)
set "WORLD=--clip-dem %MAPDEM% --no-dome --granite --forest-spawn"
echo(%ARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
REM (THE SMOKIES REMOVED 2026-11-30 -- user: "delete the smokies folder" (45 GB back for the dia100 lidar fill): off the list)
set "PLACES=north cascades=%MAPDEM%"
REM --build-mode: [B] places the cabin; --water smooth: as water.bat (2026-12-01 -- WaveWorks seams from under the lake; put
REM  waveworks back here to undo; [\] still steps the waters)
set GAMEARGS=--loading-window --load-trace --build-mode             --water smooth --places "%PLACES%" %WORLD% %ARGS%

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
title voxelbit earth -- live reload
echo.
del "%OUT%\run.starting" 2>nul
echo live: starting earth under blink. Edit engine\src and save; reloads print here.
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
REM commands) before a restart or a crash relaunch. Exit 1 = the build failed (the reason is above, in earth-live.log).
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
  echo live: the build failed -- fix it and run earth.bat again.
  del "%OUT%\run.starting" 2>nul
  exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%ENGINE%\tools\live-compile.ps1" -Ninja "%NINJA%" -Out "%OUT%" -All -Mirror "%MIRROR%"
exit /b 0
