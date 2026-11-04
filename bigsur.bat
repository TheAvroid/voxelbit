@echo off
REM ---------------------------------------------------------------------------
REM bigsur.bat -- BIG SUR, CALIFORNIA (user 2026-11-04: "lets do a 10kmx10km of big sur california. make sure to get new
REM data for the trees, foilage, and rocks, etc. create a bigsur.bat file to run it").
REM run.bat (the plain exe, no blink, the developer's keys) on maps\bsr10: 10 km of the Monterey coast, UTM 10
REM E 595-605 N 4020-4030 -- Bixby Creek's canyon and mouth, Rocky Creek, the Little Sur River and its redwoods, the coast's
REM cliffs and the Pacific -- all of it new: FEMA's 2018 lidar (trees, shrubs, rocks), NAIP photos, the 1 m DEM, LANDFIRE
REM species (engine\tools\places.py 'bigsur'; source\places\bigsur\chain10.sh builds it). Its own trees: the coast
REM redwood, coast live oak, California bay and coyote brush (pinegen / shrubgen, 2026-11-04).
REM Home on its first launch: north of Bixby Creek, facing south down the coast. run.bat stays on its own map.
REM The game's output goes to engine\build\bigsur.log. Arguments pass through to the game.
REM ---------------------------------------------------------------------------
setlocal
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath $env:ComSpec -ArgumentList '/c','%~f0' -WindowStyle Hidden"
exit /b 0

:run
set "ENGINE=%~dp0engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "LOG=%ENGINE%\build\bigsur.log"
set "VOXELBIT_DATA=%~dp0."
set "VOXELBIT_HOME=%~dp0."
REM EVERY TREE ON THE ASSET EDITOR'S DECK ([I] opens it, , and . step round every species, whatever the map grows)
set "V2_DECK_ALL=1"
REM the trees' reach as run.bat's (5.5 Mi slots: the models to ~4.7 km, no far-forest columns)
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
echo bigsur: %date% %time% -- no blink > "%LOG%"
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
REM THE MAP, STREAMED from engine\tools\mapserve.py on this PC (maps\bsr10) -- started here, hidden, if nothing listens
REM on 8765; --forest-spawn = its home on the first launch, then where you left it
netstat -an | findstr /r /c:"127.0.0.1:8765 .*LISTENING" >nul || start "" /b "C:\Users\mrwbh\AppData\Local\Programs\Python\Python313\pythonw.exe" "%ENGINE%\tools\mapserve.py" serve --port 8765
set "WORLD=--map-url http://127.0.0.1:8765/maps/bsr10/ --no-dome --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --loading-window --load-trace --build-mode %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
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
echo run: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
