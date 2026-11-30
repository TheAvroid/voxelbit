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
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ since 2026-11-11 -- its space broke unquoted paths: VBROOT is the
REM  game folder itself, C:\voxelbit, resolved once; every path is built from it)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath '%~f0' -WindowStyle Hidden"
exit /b 0

:run
set "ENGINE=%VBROOT%\engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "LOG=%ENGINE%\build\earth.log"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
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
REM set "MAPDEM=%VBROOT%\source\places\diablo\bake\dia50.vbdem"
REM THE 100 KM NORTH CASCADES since 2026-11-23 (user: "yes" to putting it on the main map): dia100, the same middle, ~18 km
REM  into Canada, lidar fillers where B16 did not fly; baked 11-23 03:31, cleaned (reservoir_pool, water_clean, shore_sand,
REM  border_seam) and checked headless (8.4-8.5 GB with 2x trees). The dia80 line, to go back:
REM set "MAPDEM=%VBROOT%\source\places\diablo\bake\dia80.vbdem"
set "MAPDEM=%VBROOT%\source\places\diablo\bake\dia100.vbdem"
REM THE SMOKIES BY DEFAULT (user 2026-11-14: "open earth.bat on the smokies on default"): the game starts there; Diablo is
REM the other place (--places). The 50 km Smokies (5 fps at first -- its 1359 bridge tiles all built at load and a peak-snow
REM copy of every tree; both fixed 11-14: 38 fps, 9 GB). smk10 is still on disk
set "SMKDEM=%VBROOT%\source\places\smokies\bake\smk50.vbdem"
REM (ROCKY MOUNTAIN NATIONAL PARK 50 km REMOVED from the places 2026-11-23 -- user: "remove the rockies from the files and
REM  add the 10kmx10km joshua desert". It was source\places\rmnp\chain50.sh, baked 11-15, Bear Lake spawn.)
REM (JOSHUA TREE 10 km, added 2026-11-23 and DELETED the same day -- user: "delete joshua and joshua.bat", the map, its
REM  launcher and the engine code made for it)
REM YOSEMITE 50 km (user 2026-11-17, source\places\yosemite\chain50.sh + chain50b.sh, baked 11-17 14:31): Olmsted Point
REM spawn, 20.3 M trees (lidar in 39 windows, Meta canopy in 61), 18 new foothill tree models, 54 fps / 9.4 GB headless
set "YOSDEM=%VBROOT%\source\places\yosemite\bake\yos50.vbdem"
REM YELLOWSTONE 50 km (user 2026-11-19: "the teleport tab is missing the other locations.. add the other locations including
REM yellowstone"): source\places\yellowstone\chain50.sh .. chain50f.sh + after50.sh -- FULLY BAKED 11-19 15:15 (100 of 100
REM lidar windows, rocks, moss, caves, roads, layers without soil colours, tint, water_fix, shore sand, 68 thermal areas
REM painted; OSM houses + town water skipped -- Overpass was down, user "skip the houses")
set "YELDEM=%VBROOT%\source\places\yellowstone\bake\yel50.vbdem"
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
set "LOGS=%ENGINE%\build\logs"
if not exist "%LOGS%" mkdir "%LOGS%"
if exist "%LOGS%\earth-5.log" del /q "%LOGS%\earth-5.log"
if exist "%LOGS%\earth-4.log" move /y "%LOGS%\earth-4.log" "%LOGS%\earth-5.log" >nul
if exist "%LOGS%\earth-3.log" move /y "%LOGS%\earth-3.log" "%LOGS%\earth-4.log" >nul
if exist "%LOGS%\earth-2.log" move /y "%LOGS%\earth-2.log" "%LOGS%\earth-3.log" >nul
if exist "%LOGS%\earth-1.log" move /y "%LOGS%\earth-1.log" "%LOGS%\earth-2.log" >nul
if exist "%LOG%" copy /y "%LOG%" "%LOGS%\earth-1.log" >nul
echo earth: %date% %time% -- North Cascades, %MAPDEM% > "%LOG%"
REM (THE MAP NOT BAKED YET: the place's chain log says how far its bake is -- no empty world is started)
if not exist "%MAPDEM%" (
  echo earth: Diablo Lake is still baking -- see source\places\diablo\chain50.log >> "%LOG%"
  exit /b 1
)
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if errorlevel 1 (
  echo earth: the build is older than the source -- building engine\build first >> "%LOG%"
  call :presplash
  call "%ENGINE%\build.bat" >> "%LOG%" 2>&1
)
:built
if not exist "%EXE%" (
  echo earth: no exe at %EXE% -- the build failed, see this log >> "%LOG%"
  taskkill /f /im voxelbit-splash-run.exe >nul 2>&1
  exit /b 1
)
REM NORTH CASCADES ON BOOT (user 2026-11-19: "have earth.bat load in north cascades auto" -- after a few minutes on
REM Yellowstone; Washington since 11-16 before that): Diablo Lake (dia50); every other place stays in PLACES
set "WORLD=--clip-dem %MAPDEM% --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
REM THE PLACES (user 2026-11-13: "put the smokies in the same earth.bat as washington ... on a seperate level. when I press
REM the navigation icon in the esc menu, bring up the locations. should just be north cascades and smokies"): the Esc menu's
REM compass lists them; picking the other saves and relaunches the game on it (one not baked yet reads "(baking)")
REM (bryce canyon REMOVED from the places 2026-11-20 -- user: "remove bryce canyon"; brycecanyon.bat deleted 2026-11-21, user: "can you delete brycecanyon.bat" -- the bake stays.
REM  It was in since 2026-11-20 -- user: "actually do bryce canyon utah": source\places\bryce\chain10.sh, the 10 km round
REM  the Bryce Amphitheater, home Sunset Point)
set "BRYDEM=%VBROOT%\source\places\bryce\bake\bry10.vbdem"
set "PLACES=north cascades=%MAPDEM%;smokies=%SMKDEM%"
pushd "%ENGINE%\build\bin\Release"
REM --build-mode: [B] places the cabin, as run.bat
REM --spawn-plane (user 2026-11-14: "on spawn, automatically spawn me in a plane... just like what /plane does"): /plane on
REM every spawn and respawn -- kept on a place relaunch too (outside WORLD). --water waveworks (user 2026-11-14: "implement nvidia
REM wave works 2 and replace our current water. let me toggle the waters"): NVIDIA WaveWorks 2 makes the lake's waves; [\] steps
REM WaveWorks -> our FFT lake -> the v1.6 sheet; /water names one
REM (the auto-exposure test, --auto-exposure --exposure-min 1, was on here for an hour on 2026-11-27 and taken back out --
REM user: "I want you to restore the lighting")
"%EXE%" --loading-window --load-trace --build-mode               --start-kit --water waveworks --places "%PLACES%" %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
popd
exit /b 0

REM THE LOADING SCREEN WHILE IT BUILDS: a COPY of engine\build's voxelbit-splash.exe (the build may relink the original),
REM up at once; it goes by itself when the game's own loading screen is up over it.
:presplash
set "PRE=%ENGINE%\build\bin\Release\voxelbit-splash.exe"
if not exist "%PRE%" exit /b 0
set "PRERUN=%TEMP%\voxelbit-cache\voxelbit-splash-run.exe"
if not exist "%TEMP%\voxelbit-cache" mkdir "%TEMP%\voxelbit-cache"
copy /y "%PRE%" "%PRERUN%" >nul 2>&1
echo earth: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
