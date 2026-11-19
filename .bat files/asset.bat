@echo off
REM ---------------------------------------------------------------------------
REM asset.bat (asseteditor.bat until 2026-11-18 -- user: "call the asseteditor.bat to just asset.bat") -- THE ASSET EDITOR: THE GAME'S LIFE IN THE VR SHOWCASE'S ROOM (the trees until 2026-11-18) (user 2026-11-06: "create an asset editor.bat.
REM I want you to load the trees in this but use the vr headsets envionment instead of its own. put the tree in the same
REM environment as the vr headset. remove the vr headset and everything in it"): --deck-vr-trees on the plain game build
REM (engine\build, as vr.bat and run.bat -- no blink): vr.bat's cove, blue sky, the floor fading into it and the natural
REM sunlight, made far bigger (the trees reach ~58 m) -- and no headset, podium, bushes or buck. On it, the asset editor's
REM trees, EVERY species (V2_DECK_ALL, as run.bat's [I]), grown as you come to them.
REM   ,  .        the previous / next tree (its number, name and height top right)
REM   W S / A D   round the tree, up and over / round it;  the wheel in and out;  X + the wheel the time of day
REM   [L]         zoom and brightness;  [Y] DLSS;  Enter records (the video editor opens on the take)
REM   Esc         the cursor;  Esc again quits
REM   Hidden; runs a COPY of itself from %TEMP% (editing this file while it runs is safe); builds engine\build first when the
REM   source is newer than its exe; one at a time. Logs: engine\build\asseteditor.log, engine\build\asseteditor-game.log.
REM   VOXELBIT_SHOW=1 = a visible console; VOXELBIT_NOBUILD=1 = start the last build as it is.
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ since 2026-11-11 -- its space broke unquoted paths: VBROOT is the
REM  game folder itself, C:\voxelbit, resolved once; every path is built from it)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
set "ROOT=%VBROOT%\"
if defined VOXELBIT_ROOT set "ROOT=%VOXELBIT_ROOT%"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "ENGINE=%ROOT%\engine"
set "OUT=%ENGINE%\build"
set "EXE=%OUT%\bin\Release\v1.exe"
set "LOG=%OUT%\asseteditor.log"
set "GAMELOG=%OUT%\asseteditor-game.log"
if "%VOXELBIT_SHOW%"=="1" goto :visible
if "%VOXELBIT_HIDDEN%"=="1" goto :hidden

REM -- STAGE 1: hand over to a hidden copy of this file (never the file itself -- cmd reads a .bat by byte offset)
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_ROOT=%ROOT%"
set "VOXELBIT_SELF=%TEMP%\voxelbit-ae-%RANDOM%%RANDOM%.bat"
copy /y "%~f0" "%VOXELBIT_SELF%" >nul
powershell -NoProfile -WindowStyle Hidden -Command "Get-ChildItem $env:TEMP -Filter 'voxelbit-ae-*.bat' | Where-Object { $_.FullName -ne $env:VOXELBIT_SELF -and $_.CreationTime -lt (Get-Date).AddDays(-1) } | Remove-Item -ErrorAction SilentlyContinue"
set "VOXELBIT_ARGS=%*"
set "VOXELBIT_MARK=%OUT%\asseteditor.starting"
REM (one at a time: a v1.exe already showing the trees, or a launch still starting -- vr.bat's and run.bat's are no bar)
powershell -NoProfile -WindowStyle Hidden -Command "if ((Get-CimInstance Win32_Process | Where-Object { $_.Name -eq 'v1.exe' -and $_.CommandLine -match '--deck-vr-trees' }) -or ((Test-Path $env:VOXELBIT_MARK) -and ((Get-Date) - (Get-Item $env:VOXELBIT_MARK).LastWriteTime).TotalMinutes -lt 15)) { exit }; Start-Process -WindowStyle Hidden -FilePath $env:VOXELBIT_SELF"
exit /b 0

:hidden
set "ARGS=%VOXELBIT_ARGS%"
if not exist "%OUT%" mkdir "%OUT%"
echo starting> "%OUT%\asseteditor.starting"
call :main > "%LOG%" 2>&1
del "%OUT%\asseteditor.starting" 2>nul
exit /b 0

:visible
set "ARGS=%*"
call :main
if errorlevel 1 pause
exit /b 0

:main
echo asseteditor: %date% %time% -- the plain build, no blink
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if not errorlevel 1 goto :built
echo asseteditor: the build is older than the source -- building engine\build first
call "%ENGINE%\build.bat"
if errorlevel 1 echo asseteditor: the build did not finish ^(another game holding the exe?^) -- starting the last build
:built
if not exist "%EXE%" (
  echo asseteditor: no exe at %EXE% -- the build failed, see this log
  exit /b 1
)
set "VOXELBIT_DATA=%ROOT%"
set "VOXELBIT_HOME=%ROOT%"
REM 2026-11-18 (user: "import the cow into the asset editor. nothing else in the asset editor"): --deck-cow -- the
REM game's WildMesh cow (game/assets/life/cow, its idle clip) alone in the room; no trees.
REM THE PLAYER AS ON earth.bat (user 2026-11-18: "make the player mechanics exactly the same as earth.bat"): no --fov 50 /
REM --no-sound / --dlss / --fg of the trees' showcase, and earth.bat's --start-kit and --build-mode; --no-wind (user:
REM "remove the wind from the asset editor"). BLINK TAKEN OUT AGAIN the same day (user: "just remove blink from the
REM asseteditor"): the plain engine\build tree, as before.
set "WORLD=--no-clip --no-dome --deck-vr-trees --deck-cow --start-kit --build-mode --no-wind --time 11 --exposure 0.5"
del "%OUT%\asseteditor.starting" 2>nul
echo asseteditor: starting
pushd "%OUT%\bin\Release"
if "%VOXELBIT_HIDDEN%"=="1" (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS% > "%GAMELOG%" 2>&1
) else (
  "%EXE%" --loading-window --load-trace %WORLD% %ARGS%
)
set "GAMECODE=%errorlevel%"
popd
echo asseteditor: exited with code %GAMECODE%
exit /b 0
