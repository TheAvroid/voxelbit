@echo off
REM ---------------------------------------------------------------------------
REM canyon.bat -- THE GRAND CANYON (user 2026-10-30: "create its own .bat file. do 10km" -> "call it canyon.bat").
REM run.bat (the plain exe, no blink, the developer's keys) on maps\gca10: 10 km of the South Rim's middle --
REM Mather and Yaki Points, the South Kaibab Trail, the Colorado River, Phantom Ranch, Zoroaster and Brahma Temples --
REM from the park's 2019 lidar (engine\tools\places.py 'canyon'; source\places\canyon\chain10.sh builds it).
REM Home on its first launch: Yaki Point, facing north into the canyon. run.bat stays on Lake Tahoe.
REM The game's output goes to engine\build\canyon.log. Arguments pass through to the game.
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
set "LOG=%ENGINE%\build\canyon.log"
set "VOXELBIT_DATA=%~dp0."
set "VOXELBIT_HOME=%~dp0."
REM EVERY TREE ON THE ASSET EDITOR'S DECK (2026-10-29: "put all the trees in the asset editor ... I can cycle through
REM them using , and ."): [I] opens it, , and . step round every species, whatever the map grows
set "V2_DECK_ALL=1"
echo canyon: %date% %time% -- no blink > "%LOG%"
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
REM THE GRAND CANYON, STREAMED from mapserve (maps\gca10) as Desolation's des10 was; --forest-spawn = its home on
REM the first launch, then where you left it
set "WORLD=--map-url http://127.0.0.1:8765/maps/gca10/ --no-dome --forest-spawn"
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
