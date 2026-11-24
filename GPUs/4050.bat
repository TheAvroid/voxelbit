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
REM WHERE THE DEV TREE IS (user 2026-11-07 keeps the GPU launchers in C:\voxelbit\GPUs): beside this file, or one
REM folder up. Neither (a tester's / friend's PC, or the fetched copy in %LOCALAPPDATA%) = the installed game below.
set "VBROOT=%~dp0"
if not exist "%VBROOT%engine\build\bin\Release\v1.exe" if exist "%~dp0..\engine\build\bin\Release\v1.exe" set "VBROOT=%~dp0..\"

REM THIS FILE UPDATES ITSELF (user 2026-11-03: "shouldnt there 4050.bat auto update?"): on the friend's PC the newest
REM 4050.bat is fetched from the update server (update.voxelbit.net/4050.bat) into %LOCALAPPDATA%\voxelbit and run in
REM this one's place -- so this copy is the last one ever sent by hand. Offline or a bad download: the last fetched copy,
REM else this one. (Not beside engine\: this PC runs its own. VB4050_INNER: the fetched copy does not fetch again.)
if defined VB4050_INNER goto :run
if exist "%VBROOT%engine\build\bin\Release\v1.exe" goto :run
if not exist "%LOCALAPPDATA%\voxelbit" goto :run
set "SELF=%LOCALAPPDATA%\voxelbit\4050-latest.bat"
curl.exe -fsSL --max-time 15 -o "%SELF%.new" "https://update.voxelbit.net/4050.bat" >nul 2>&1
if errorlevel 1 goto :fetched
REM (only a whole 4050.bat replaces the last one -- never an error page or half a file)
findstr /b /c:"@echo off" "%SELF%.new" >nul 2>&1 && findstr /b /c:"REM END-OF-4050" "%SELF%.new" >nul 2>&1 && move /y "%SELF%.new" "%SELF%" >nul
:fetched
if exist "%SELF%.new" del "%SELF%.new" >nul 2>&1
if not exist "%SELF%" goto :run
set "VB4050_INNER=1"
call "%SELF%" %*
exit /b %errorlevel%
:run
REM (the friend's laptop, 11-02: "DEVICE REMOVED 0x887A0007 RESET ... dred OFF -- rerun with V2_DRED=1": its crash log
REM  now names the GPU operation that faulted and the resource it touched)
set "V2_DRED=1"
REM (...and 11-02 after "they are using 4050.bat": the ground's mesh for the bounced light OFF (~540 MB) and the trees
REM  held to 1200 m -- they drew to 2185 m on the forest's density whatever the slots. Measured: 5.67 GB typical, 6.30 peak
REM  while loading; was 6.28 / 6.94)
set "V2_NO_GMESH=1"
REM (...and the LOAD itself leaner: its build buffers handed back every 32 models -- the crash came while loading)
set "V2_LOW_VRAM=1"
set "V2_FLYER_DRAIN=32"
set "V2_TREE_RADIUS=1200"
set "V2_TREE_SLOTS=1048576"
set "V2_SHRUB_RADIUS=300"
set "V2_ROCK_RADIUS=1230"
set "V2_FLOWER_RADIUS=90"
set "V2_MUSHROOM_RADIUS=100"
set "LOW=--view 8 --far 14 --grass 0.05 --flowers 0.25"

if exist "%VBROOT%engine\build\bin\Release\v1.exe" (
  set "VOXELBIT_DATA=%VBROOT%."
  set "VOXELBIT_HOME=%VBROOT%."
  pushd "%VBROOT%engine\build\bin\Release"
  start "" "%VBROOT%engine\build\bin\Release\v1.exe" --player --loading-window --clip-dem "%VBROOT%engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %LOW% %*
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
REM THE GAME, WAITED FOR -- its own output kept (4050-run.log) -- and if it did not end with a plain quit (exit 0), its
REM logs copied into error_logs on the Desktop (user 2026-11-02: "can you put the error logs on the persons desktop. put
REM the logs in a folder called error_logs"): this window stays open while the game runs and closes after it.
echo voxelbit is running -- this window closes when the game does.
pushd "%APP%"
"%APP%\voxelbit.exe" --player --loading-window --clip-dem "%APP%\data\engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %LOW% %* > "%APP%\4050-run.log" 2>&1
set "CODE=%errorlevel%"
popd
if "%CODE%"=="0" exit /b 0

REM (the Desktop as Windows has it -- OneDrive may have moved it)
set "DESK="
for /f "usebackq delims=" %%D in (`powershell -NoProfile -Command "[Environment]::GetFolderPath('Desktop')"`) do set "DESK=%%D"
if not defined DESK set "DESK=%USERPROFILE%\Desktop"
set "OUTD=%DESK%\error_logs"
if not exist "%OUTD%" mkdir "%OUTD%"
copy /y "%APP%\4050-run.log" "%OUTD%\" >nul 2>&1
REM (crash.log since 2026.11.08 -- v2-crash.log before; both, for whichever build is installed)
copy /y "%APP%\crash.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\v2-crash.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\game.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\launcher.log" "%OUTD%\" >nul 2>&1
REM (the newest Falcor log and the newest crash dump)
for /f "delims=" %%F in ('dir /b /o-d "%APP%\voxelbit.exe.*.log" 2^>nul') do (
  copy /y "%APP%\%%F" "%OUTD%\" >nul 2>&1
  goto :gotlog
)
:gotlog
for /f "delims=" %%F in ('dir /b /o-d "%APP%\crash-*.dmp" "%APP%\v2-crash-*.dmp" 2^>nul') do (
  copy /y "%APP%\%%F" "%OUTD%\" >nul 2>&1
  goto :gotdmp
)
:gotdmp
echo voxelbit ended with exit code %CODE% at %date% %time% > "%OUTD%\exit_code.txt"
echo voxelbit closed with an error. Its logs are in "%OUTD%" -- please send that folder.
start "" explorer "%OUTD%"
pause
exit /b 1
REM END-OF-4050 (the last line: a fetched copy that has it arrived whole)
