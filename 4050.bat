@echo off
REM ---------------------------------------------------------------------------
REM 4050.bat -- THE PLAYERS' GAME FOR AN RTX 4050 LAPTOP (user 2026-11-02: "make a version of the game thats suitable for
REM my friends specs. call it 4050.bat. make sure that it works with my player.bat. make sure multiplayer works with it").
REM The friend's laptop: Ryzen 5 7535HS, RTX 4050 Laptop (6 GB) -- the game was measured at 8-11 GB of video memory on a
REM 4070 at its defaults, so this halves what costs memory, roughly:
REM   view 15 -> 8 (the near ground), far ring 30 -> 14, grass 0.105 -> 0.05, flowers 0.45 -> 0.25
REM   trees ~3 km -> ~1.2 km (V2_TREE_SLOTS 1048576 of 5767168), shrubs 600 -> 300 m, rocks 820 -> 410 m,
REM   flowers 140 -> 90 m, mushrooms 160 -> 100 m
REM MEASURED 11-02 (headless, 1920x1080, the players' build, walking in the forest, on the 4070): normal settings
REM 7.2 GB of video memory (peak 7.5); these 6.3 GB (peak 6.9) -- STILL OVER a 6 GB card: ~3.1 GB is the ray-tracing
REM structures of the ground and the tree models, which no setting here shrinks. It will run, spilling into shared
REM memory (slower, stutters); a real fit needs engine work (see memory low-spec-4050-bat).
REM Everything else is player.bat's: --player (no developer keys), the same island (tahoe80OA) -- and so the SAME
REM multiplayer room as player.bat (rooms are by map): T, then /join.
REM
REM Two homes, one file:
REM   * beside engine\ (this PC): the build player.bat runs, with these settings -- to try them here
REM   * anywhere else (the friend's PC, after voxelbit.exe from the website has installed the game once): the installed
REM     game in %LOCALAPPDATA%\voxelbit -- updated first by its own launcher (--headless: the update only, no game), then
REM     started with these settings
REM ---------------------------------------------------------------------------
setlocal
set "V2_TREE_SLOTS=1048576"
set "V2_SHRUB_RADIUS=300"
set "V2_ROCK_RADIUS=410"
set "V2_FLOWER_RADIUS=90"
set "V2_MUSHROOM_RADIUS=100"
set "LOW=--view 8 --far 14 --grass 0.05 --flowers 0.25"

if exist "%~dp0engine\build\bin\Release\v1.exe" (
  set "VOXELBIT_DATA=%~dp0."
  set "VOXELBIT_HOME=%~dp0."
  pushd "%~dp0engine\build\bin\Release"
  start "" "%~dp0engine\build\bin\Release\v1.exe" --player --loading-window --clip-dem "%~dp0engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %LOW% %*
  popd
  exit /b 0
)

set "APP=%LOCALAPPDATA%\voxelbit"
if not exist "%APP%\voxelbit.exe" (
  echo voxelbit is not installed yet. Download voxelbit.exe from voxelbit.net, run it once, then run 4050.bat again.
  pause
  exit /b 1
)
if exist "%APP%\launcher\voxelbit.exe" (
  echo checking for an update...
  start "" /wait "%APP%\launcher\voxelbit.exe" --headless
)
pushd "%APP%"
start "" "%APP%\voxelbit.exe" --player --loading-window --clip-dem "%APP%\data\engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %LOW% %*
popd
exit /b 0
