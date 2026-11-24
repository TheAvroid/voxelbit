@echo off
REM ---------------------------------------------------------------------------
REM sonoran.bat -- THE SONORAN DESERT (THE SUPERSTITION MOUNTAINS) (user 2026-11-23: "give me Sonoran Desert again...
REM we want mountains and lost of different kinds of foilage... make the ground rocky like the stone on earth.bat. the
REM only life should be: scorpion, cobra snake, desert gecko, camel and baby, flies... just do 10kmx10km" -> "put it on its
REM own .bat" -> "we're doing the sonoran desert": sonoran.bat).
REM   10 x 10 km round Superstition Mountain, east of Phoenix (engine\tools\places.py 'superstition'): the west face over the
REM   saguaro bajada (Lost Dutchman State Park's side), the Flatiron, the summit, the canyons behind. Baked from the public
REM   data (source\places\superstition\chain10.sh + chain10b.sh: USGS 1 m DEM, Amazon's EPT lidar AZ_MaricopaPinal_1_2020,
REM   NAIP, LANDFIRE) into source\places\superstition\bake\sup10. Desert plants on every crown (place 'life sonoran': the
REM   desert all through), the rhyolite cliffs, --granite's rock and soil as earth.bat.
REM Everything else is earth.bat's: the build check, the trees' reach and LODs, the deck, the online count, the kit,
REM the log kept for five sessions (engine\build\logs\sonoran-N.log), the loading screen while it builds.
REM The game's output goes to engine\build\sonoran.log. Arguments pass through to the game.
REM ---------------------------------------------------------------------------
setlocal
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath '%~f0' -WindowStyle Hidden"
exit /b 0

:run
set "ENGINE=%VBROOT%\engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "LOG=%ENGINE%\build\sonoran.log"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
set "MAPDEM=%VBROOT%\source\places\superstition\bake\sup10.vbdem"
REM earth.bat's: every tree on the asset editor's deck, the trees' reach and their LOD, counted online on the website
set "V2_DECK_ALL=1"
set "V2_TREE_SLOTS=5767168"
set "V2_CANOPY=0"
set "V2_CANOPY_FAR=1.334"
set "V2_CANOPY_LOD=-2"
set "V2_ONLINE_FORCE=1"
set "V2_NO_REEDS=1"
set "V2_DRED=1"
set "LOGS=%ENGINE%\build\logs"
if not exist "%LOGS%" mkdir "%LOGS%"
if exist "%LOGS%\sonoran-5.log" del /q "%LOGS%\sonoran-5.log"
if exist "%LOGS%\sonoran-4.log" move /y "%LOGS%\sonoran-4.log" "%LOGS%\sonoran-5.log" >nul
if exist "%LOGS%\sonoran-3.log" move /y "%LOGS%\sonoran-3.log" "%LOGS%\sonoran-4.log" >nul
if exist "%LOGS%\sonoran-2.log" move /y "%LOGS%\sonoran-2.log" "%LOGS%\sonoran-3.log" >nul
if exist "%LOGS%\sonoran-1.log" move /y "%LOGS%\sonoran-1.log" "%LOGS%\sonoran-2.log" >nul
if exist "%LOG%" copy /y "%LOG%" "%LOGS%\sonoran-1.log" >nul
echo sonoran: %date% %time% -- the Superstition Mountains, %MAPDEM% > "%LOG%"
REM (THE MAP NOT BAKED YET: its chain log says how far the bake is -- no empty world is started)
if not exist "%MAPDEM%" (
  echo sonoran: the Superstitions are still baking -- see source\places\superstition\chain10.log >> "%LOG%"
  exit /b 1
)
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if errorlevel 1 (
  echo sonoran: the build is older than the source -- building engine\build first >> "%LOG%"
  call :presplash
  call "%ENGINE%\build.bat" >> "%LOG%" 2>&1
)
:built
if not exist "%EXE%" (
  echo sonoran: no exe at %EXE% -- the build failed, see this log >> "%LOG%"
  taskkill /f /im voxelbit-splash-run.exe >nul 2>&1
  exit /b 1
)
set "WORLD=--clip-dem %MAPDEM% --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --loading-window --load-trace --build-mode               --start-kit --water waveworks %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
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
echo sonoran: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
