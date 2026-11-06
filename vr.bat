@echo off
REM ---------------------------------------------------------------------------
REM vr.bat -- THE VR HEADSET IN THE ENGINE (user 2026-11-05: "design a headset and put it inside the voxelbit lighting
REM engine? this isnt made of voxels though. the headset. give me a vr.bat file that opens up the asset editor but in
REM cinema mode and centered on the headset. make it levitate off the ground.")
REM THE VR SHOWCASE (user 2026-11-06: "make me a vr showcase in the engine itself. give me a vr.bat file for it. I want
REM you to set it up exactly like the current webgpu scene. put it in cinema mode with the vr headset being the focus.
REM the player should not be able to control a player here."):
REM   The deck in an empty world (--no-clip --no-dome), built dark (World::stageDark), with --deck-vr: the page's scene
REM   (ui\app_room.cpp buildDeckVr) -- engine\src\ui\vrheadset.h's smooth headset, grown to ~3 m to stand among the
REM   game's full-size trees, floating over a smooth white plinth; the game's Sierra trees, shrubs and boulders round
REM   it (C:\voxelbit\library, the small trees); "halo" and
REM   "redesigning personal computers." over the picture. Night (--time 23) for the page's dark studio, and the page's
REM   30-degree lens (--fov 30) from the page's camera, held still on the headset in cinema mode.
REM   NO PLAYER CONTROLS: no key is the player's (keyBody) -- only Esc, for the menu, to quit.
REM   NO SOUND (user 2026-11-06: "remove the sound from the vr.bat"): --no-sound, the audio is never opened.
REM   NO SONGBIRDS (user 2026-11-06: "remove the birds").
REM   THE PAGE'S MOUSE (user 2026-11-06): drag with the left button to orbit the headset, the wheel to zoom (mouseBody).
REM   THE PAGE'S HEADSET AND STUDIO (user 2026-11-06): vrheadset.h's buildHeadset is the page's design (ear cups, red and
REM   lime rings); the scene stands in a dark studio room (vr::buildStudio, MASK_BACKDROP) -- no sky, no clouds.
REM   THE SPOTLIGHT (user 2026-11-06: "just have a spotlight above it that the player cant see"): a bulb flagged a spot,
REM   the page's cone straight down (publishVrSpot, TraceLights bulbSpot) -- no lamp disc, no soft boxes.
REM   THE GAMEPLAY ON THE VISOR (user 2026-11-06): the page's LED panel, 20 s of gameplay at 15 fps, from
REM   game\assets\vr_panel.png (engine\tools\vr_panel_atlas.py) -- Trace.cs.slang panelGlow. No crease (the pillow caps).
REM   THE ROOM, REDESIGNED (user 2026-11-06, reference product shots): a seamless WHITE cove (vr::buildCove), three
REM   white podiums -- the headset over the tallest (25% wider), the Corne keyboard on the second -- green sprigs
REM   (snowberry, mountain alder). THE STUDIO LIGHTS: WHITE (were red left / lime right -- kVrStudioWhite), a soft white
REM   over the top (publishVrSpot); a shadow-only shell (vr::buildShell) shuts the sun and moon out, so --time does
REM   not matter. --exposure 0.5. The ear rings are WHITE and a real path-traced light (an every-bounce emitter).
REM   NOW ONE PODIUM, THE HEADSET'S (user 2026-11-06): the other two and the Corne keyboard are off (kVrPodiumN,
REM   kVrKeyboard -- the Corne with its angled analog stick is still in vrheadset.h). A white spotlight from above on it
REM   (an unseen bulb, the spot cone). The headset levitates plainly (kVrBob), and the CAMERA CIRCLES IT SLOWLY by
REM   itself (kVrOrbitW, ~a minute a turn) -- a mouse drag still steers.
REM   [Y] opens the DLSS panel; the frame rate is top left; no title text.
REM   DLSS PERFORMANCE + 3X FRAME GENERATION, the default here (user 2026-11-06; ultra performance + 3x warped the   
REM   edges). No player body ("remove jack"). Reads and writes NO settings (--deck-vr): its fov 30 had been saved
REM   over the game's own.
REM   Builds engine\build first when the source is newer than its exe. Log: engine\build\vr.log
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
set "LOG=%ENGINE%\build\vr.log"
set "VOXELBIT_DATA=%~dp0."
set "VOXELBIT_HOME=%~dp0."
echo vr: %date% %time% -- the VR headset on the deck, in cinema > "%LOG%"
if "%VOXELBIT_NOBUILD%"=="1" goto :built
powershell -NoProfile -Command "$e = $env:ENGINE; $exe = $env:EXE; if (-not (Test-Path $exe)) { exit 1 }; $t = (Get-Item $exe).LastWriteTime; $src = @(Get-ChildItem (Join-Path $e 'src'), (Join-Path $e 'shaders') -Recurse -File -ErrorAction SilentlyContinue) + @(Get-Item (Join-Path $e 'CMakeLists.txt'), (Join-Path $e 'build.bat') -ErrorAction SilentlyContinue); if ($src | Where-Object { $_.LastWriteTime -gt $t }) { exit 1 } else { exit 0 }"
if errorlevel 1 (
  echo vr: the build is older than the source -- building engine\build first >> "%LOG%"
  call :presplash
  call "%ENGINE%\build.bat" >> "%LOG%" 2>&1
)
:built
if not exist "%EXE%" (
  echo vr: no exe at %EXE% -- the build failed, see this log >> "%LOG%"
  taskkill /f /im voxelbit-splash-run.exe >nul 2>&1
  exit /b 1
)
set "WORLD=--no-clip --no-dome --deck-vr --time 11 --fov 30 --no-sound --dlss performance --fg 3x --exposure 0.5"
pushd "%ENGINE%\build\bin\Release"
"%EXE%" --loading-window --load-trace %WORLD% %VOXELBIT_RUNARGS% >> "%LOG%" 2>&1
popd
exit /b 0

REM THE LOADING SCREEN WHILE IT BUILDS (as run.bat): a COPY of engine\build's voxelbit-splash.exe, up at once
:presplash
set "PRE=%ENGINE%\build\bin\Release\voxelbit-splash.exe"
if not exist "%PRE%" exit /b 0
set "PRERUN=%TEMP%\voxelbit-cache\voxelbit-splash-run.exe"
if not exist "%TEMP%\voxelbit-cache" mkdir "%TEMP%\voxelbit-cache"
copy /y "%PRE%" "%PRERUN%" >nul 2>&1
echo vr: the loading screen is up while it builds >> "%LOG%"
start "" "%PRERUN%" "%ENGINE%\assets\loading"
exit /b 0
