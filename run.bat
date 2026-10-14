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
  call "%ENGINE%\build.bat" >> "%LOG%" 2>&1
)
:built
if not exist "%EXE%" (
  echo run: no exe at %EXE% -- the build failed, see this log >> "%LOG%"
  exit /b 1
)
set "WORLD=--clip-dem %ENGINE%\assets\dem\tahoe40.vbdem --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --loading-window %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
popd
