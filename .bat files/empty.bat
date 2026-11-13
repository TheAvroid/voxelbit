@echo off
REM ---------------------------------------------------------------------------
REM empty.bat -- THE WORLD WITH NO TERRAIN (user 2026-10-30: "create me a .bat file called empty.bat. it runs the world
REM within no terrain at all. just the lighting, clouds, atmosphere, etc, we did this before" -- the 10-09 empty-world
REM baseline): run.bat's plain exe (no blink, the developer's keys) with the ground switched off (--no-clip, no map
REM given) and no dome -- the sky, sun, clouds, atmosphere and lighting only. You start FLYING (--fly): there is nothing
REM to stand on. The game's output goes to engine\build\empty.log. Arguments pass through to the game.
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
set "LOG=%ENGINE%\build\empty.log"
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
echo empty: %date% %time% -- no terrain, no blink > "%LOG%"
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
REM NO GROUND: --no-clip (the clipmap ground off, and no --clip-dem / --map-url to stream one), --no-dome, flying
set "WORLD=--no-clip --no-dome --fly"
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --loading-window --load-trace %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
popd
exit /b 0

REM THE LOADING SCREEN WHILE IT BUILDS (as run.bat's): a COPY of engine\build's voxelbit-splash.exe, up at once; it goes
REM by itself when the game's own loading screen is up over it.
:presplash
set "PRE=%ENGINE%\build\bin\Release\voxelbit-splash.exe"
if not exist "%PRE%" exit /b 0
set "PRERUN=%TEMP%\voxelbit-cache\voxelbit-splash-run.exe"
if not exist "%TEMP%\voxelbit-cache" mkdir "%TEMP%\voxelbit-cache"
copy /y "%PRE%" "%PRERUN%" >nul 2>&1
echo run: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
