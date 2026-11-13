@echo off
REM ---------------------------------------------------------------------------
REM run.bat -- THE GAME WITHOUT BLINK (user 2026-10-13: "can you create me a run.bat that removes blink").
REM developer.bat's world and keys -- the developer's keys all work, no --player -- on the PLAIN exe,
REM engine\build\bin\Release\v1.exe, with no hot-reloader attached: an edit under engine\src does nothing
REM to the running game, and nothing patches it under you. developer.bat is still the one with blink
REM (engine\build-live); player.bat is this with the developer's keys stripped.
REM   1. builds engine\build first (engine\build.bat) when anything under engine\src or engine\shaders,
REM      CMakeLists.txt or build.bat is newer than its exe -- so it never starts an old build;
REM      set VOXELBIT_NOBUILD=1 to start the last build as it is.
REM   2. starts the game hidden from the console; the build's and the game's output go to
REM      engine\build\run.log. Arguments pass through to the game.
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
set "LOG=%ENGINE%\build\run.log"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
REM EVERY TREE ON THE ASSET EDITOR'S DECK (2026-10-29: "put all the trees in the asset editor ... I can cycle through
REM them using , and ."): [I] opens it, , and . step round every species, whatever the map grows
set "V2_DECK_ALL=1"
REM THE TREES TWICE AS FAR, WITH A LEVEL OF DETAIL (user 2026-10-30: "double the tree render distance again. but create LODs
REM for the trees ... compare lod trees against no lod trees" -> chose the mix): the full models to ~4 km (the band's
REM slots x2.25), then the far forest -- a column a lidar crown, in the ground's far levels -- out to ~5.3 km (1.334 x).
REM Measured on tahoe80N 400 m up: 86.6 fps mean / 84.8 min (today's 2.7 km: 88.4 / 79.5; full models to 5.3 km: 79.8 /
REM 66.4 with the video memory at its limit)
REM ...NO FAR-FOREST RING, THE REAL TREES FARTHER (user 2026-10-31: "the furthest out ring looks too blobby. make it look
REM like the ring before it"): the far forest's columns are the ground's 6.4 m cells out there -- blobs or boxes, never
REM trees. Now the models themselves go to 5.4 km and fade (7 Mi slots), no columns. Measured on tahoe80I 350 m up over the
REM east: 78.8 / 78.1 fps, 0.64 GB video memory free (the mix: 84.0 / 83.2, 0.68 GB; models to 5.8 km: 75.4 / 73.0,
REM 0.40 GB "near budget"). Back to the mix: slots 4718592, V2_CANOPY=1.
REM ...FEWER SLOTS (2026-11-01, user: "when the game snows, the game crashes" + "the trees are turning black"): at 7 Mi
REM slots the live game sat 0.2-0.5 GB under the card's budget all session ("vram: near budget" every few seconds) and the
REM NVIDIA driver faulted (System log nvlddmkm 153) the second the game died, 10-31 23:54 and 11-01 09:35 -- a snow turn
REM re-publishes ~1.5 M tree slots at once. 5.5 Mi slots: the models to ~4.7 km, ~0.5-0.7 GB back. Was 7340032.
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
REM (2026-10-31, user: "the tree lod rings ... are not loading correctly. mainly issues with the outer ring"): far blocks
REM were TAKEN WHOLE as 15 m boxes out to the horizon -- the shader now stops them at the band's end and fades them;
REM -2 takes a block whole only when it is 4x smaller on screen, so the band shows its crowns, not boxes (same fps)
set "V2_CANOPY_LOD=-2"
REM COUNTED ON THE WEBSITE (user 2026-10-31: "is it possible to have run.bat count towards the player online number on the
REM website?"): the shipped game's online.php ping, from this build too (platform/license.h onlineTick / onlineBye)
set "V2_ONLINE_FORCE=1"
REM THE LAST FIVE SESSIONS KEPT (user 2026-11-01: "keeping the logs from crashed sessions"): run.log is started fresh
REM below, so the old ones move down first -- engine\build\logs\run-1.log is the session before this one, run-5 the
REM oldest. A crash's log is there after the next launch.
set "LOGS=%ENGINE%\build\logs"
if not exist "%LOGS%" mkdir "%LOGS%"
if exist "%LOGS%\run-5.log" del /q "%LOGS%\run-5.log"
if exist "%LOGS%\run-4.log" move /y "%LOGS%\run-4.log" "%LOGS%\run-5.log" >nul
if exist "%LOGS%\run-3.log" move /y "%LOGS%\run-3.log" "%LOGS%\run-4.log" >nul
if exist "%LOGS%\run-2.log" move /y "%LOGS%\run-2.log" "%LOGS%\run-3.log" >nul
if exist "%LOGS%\run-1.log" move /y "%LOGS%\run-1.log" "%LOGS%\run-2.log" >nul
if exist "%LOG%" copy /y "%LOG%" "%LOGS%\run-1.log" >nul
echo run: %date% %time% -- no blink > "%LOG%"
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if errorlevel 1 (
  echo run: the build is older than the source -- building engine\build first >> "%LOG%"
  call :presplash
  call "%ENGINE%\build.bat" >> "%LOG%" 2>&1
)
:built
if not exist "%EXE%" (
  echo run: no exe at %EXE% -- the build failed, see this log >> "%LOG%"
  taskkill /f /im voxelbit-splash-run.exe >nul 2>&1
  exit /b 1
)
REM THE ISLAND, STREAMED (user 2026-10-28: "make a 20kmx20km version of the map ... turn it into a 20kmx20km island with
REM sandy beaches. make sure this is being streamed"): engine\tools\mapserve.py serves maps\island20 on this PC (the
REM stand-in for voxelbit.net) -- started here, hidden, if nothing listens on 8765 -- and the game reads it through
REM --map-url: its small files cached once, its ground a tile at a time. --clip-dem stays the fallback (no server, no cache)
netstat -an | findstr /r /c:"127.0.0.1:8765 .*LISTENING" >nul || start "" /b "C:\Users\mrwbh\AppData\Local\Programs\Python\Python313\pythonw.exe" "%ENGINE%\tools\mapserve.py" serve --port 8765
REM (2026-10-30: LAKE TAHOE AGAIN, user: "can you put lake tahoe back on run.bat?" -- the 80 km map from disk, as
REM 10-27's run.bat had it; was Desolation's des10 (--map-url http://127.0.0.1:8765/maps/des10/), the Maroon Bells' mar10,
REM Trinity Lake's tri20 and the Weminuche's wem20 before it)
REM (...THE LAKE MADE LAND, user 2026-10-30: "can you fill in lake tahoe with natural land and trees, shrub, rock, etc?" --
REM tahoe80N (10-30: mountains on it, no desert or road donors, slopes held to 35 deg, openings planted), tools/tahoe_fill_lake.py --dst tahoe80N; the lake's own map, tahoe80, is untouched beside it)
REM (...THE RUGGED ISLAND, user 2026-11-01: the Fortnite-style coast -- our own outline, a north-west bay and islets, the
REM canyon in an organic south-east corner, the same 10-30 mountains over Lake Tahoe: tahoe80OA, chainOrg2.sh. Was tahoe80A)
REM 2026-11-01 18:47: tahoe80HA = OA with the beach cut back 50% and no palms (chainHalf.sh); backup run.bat.before-80HA
REM 2026-11-02 08:00: tahoe80CA = the island with the 40 km Grand Canyon (gca40) in its south-east quarter, over the lake mountains (chainC40.sh); backup run.bat.before-80CA
REM 2026-11-02 09:55: tahoe80CB = the canyon in its own shape (tools/canyon_mask.py), ragged forest edge, no trees on the beaches (chainCB.sh); backup run.bat.before-80CB
REM 2026-11-02 12:30: tahoe80CC = the canyon in the bays outline the user picked (recordings/172) less its flat plateau (canyon_mask.py --bays, chainCC.sh); backup run.bat.before-80CC
set "WORLD=--clip-dem %ENGINE%\assets\dem\tahoe80CC.vbdem --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%ENGINE%\build\bin\Release"
REM --build-mode: [B] places the cabin (was the blue cottage -- user 2026-10-21, 10-29); developer.bat passes it too
"%EXE%" --loading-window --load-trace --build-mode %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
popd
exit /b 0

REM THE LOADING SCREEN WHILE IT BUILDS (user 2026-10-14: "as soon as I close the game and try to open up a new instance
REM nothing happens for like 20 seconds"): a COPY of engine\build's voxelbit-splash.exe (the build may relink the
REM original), up at once; it goes by itself when the game's own loading screen is up over it.
:presplash
set "PRE=%ENGINE%\build\bin\Release\voxelbit-splash.exe"
if not exist "%PRE%" exit /b 0
set "PRERUN=%TEMP%\voxelbit-cache\voxelbit-splash-run.exe"
if not exist "%TEMP%\voxelbit-cache" mkdir "%TEMP%\voxelbit-cache"
copy /y "%PRE%" "%PRERUN%" >nul 2>&1
echo run: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
