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
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
powershell -NoProfile -WindowStyle Hidden -Command "Start-Process -FilePath $env:ComSpec -ArgumentList '/c','%~f0' -WindowStyle Hidden"
exit /b 0

:run
set "ENGINE=%~dp0engine"
set "EXE=%ENGINE%\build\bin\Release\v1.exe"
set "LOG=%ENGINE%\build\run.log"
set "VOXELBIT_DATA=%~dp0."
set "VOXELBIT_HOME=%~dp0."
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
set "WORLD=--clip-dem %ENGINE%\assets\dem\tahoe60.vbdem --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%ENGINE%\build\bin\Release"
REM --build-mode: [B] places the blue cottage -- run.bat's only (user 2026-10-21)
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
