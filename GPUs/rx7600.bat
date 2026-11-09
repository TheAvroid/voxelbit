@echo off
REM ---------------------------------------------------------------------------
REM rx7600.bat -- THE GAME ON AN AMD RADEON (RX 7600) (user 2026-11-07: "can you create a version of the game for the
REM rx 7600. give me a rx7600.bat file. dont touch my run.bat file" -> "this is for other people. we are going to be
REM testing it on someones elses machine").
REM
REM NOT A SECOND GAME: the same exe as player.bat, told --gpu amd (draw on the Radeon) and --fsr (AMD FSR in place of
REM DLSS Ray Reconstruction). With no NVIDIA card in the PC the game takes that route by itself anyway:
REM   * FSR upscaling -- FSR 4.1 on an RX 7000/9000, FSR 3.1 on anything else
REM   * the grain filter before it (shaders\FsrPrefilter.cs.slang -- FSR does not denoise; V2_FSR_DENOISE=0 = off)
REM   * AMD's frame generation, 2x, while [Y]'s frame generation is on (--no-fsr-fg turns it off)
REM   * no Streamline, no ReShade (the RTX 40 unlock -- it crashed AMD's swap chain)
REM Same island, players' build and multiplayer room as player.bat.
REM
REM 8 GB OF VIDEO MEMORY on an RX 7600 (the game used 7.2-7.5 GB on a 12 GB 4070 at 1080p): the lean load
REM (V2_LOW_VRAM, as 4050.bat), the ground's bounce mesh off, trees to ~2 km, a shorter near ground and far ring.
REM GUESSES -- never measured on a Radeon.
REM
REM Two homes, one file (as 4050.bat):
REM   * beside engine\ (the developer's PC): the dev build with these settings -- on an RTX it previews the AMD route
REM   * anywhere else (the tester's PC, after voxelbit.exe from the website installed the game once): the installed
REM     game in %LOCALAPPDATA%\voxelbit, updated first by its own launcher, then started with these settings. Its log
REM     goes to the Desktop folder rx7600_logs EVERY run (a test wants the log even when nothing went wrong), with the
REM     crash logs too when it did -- send that folder back.
REM ---------------------------------------------------------------------------
setlocal
REM WHERE THE DEV TREE IS (user 2026-11-07 keeps the GPU launchers in C:\voxelbit\GPUs): beside this file, or one
REM folder up. Neither (a tester's / friend's PC, or the fetched copy in %LOCALAPPDATA%) = the installed game below.
set "VBROOT=%~dp0"
if not exist "%VBROOT%engine\build\bin\Release\v1.exe" if exist "%~dp0..\engine\build\bin\Release\v1.exe" set "VBROOT=%~dp0..\"

REM THIS FILE UPDATES ITSELF (as 4050.bat): on the tester's PC the newest rx7600.bat is fetched from the update server
REM (update.voxelbit.net/rx7600.bat) and run in this one's place. Offline or a bad download: the last fetched copy, else
REM this one. (Not beside engine\. VBRX_INNER: the fetched copy does not fetch again.)
if defined VBRX_INNER goto :run
if exist "%VBROOT%engine\build\bin\Release\v1.exe" goto :run
if not exist "%LOCALAPPDATA%\voxelbit" goto :run
set "SELF=%LOCALAPPDATA%\voxelbit\rx7600-latest.bat"
curl.exe -fsSL --max-time 15 -o "%SELF%.new" "https://update.voxelbit.net/rx7600.bat" >nul 2>&1
if errorlevel 1 goto :fetched
REM (only a whole rx7600.bat replaces the last one -- never an error page or half a file)
findstr /b /c:"@echo off" "%SELF%.new" >nul 2>&1 && findstr /b /c:"REM END-OF-RX7600" "%SELF%.new" >nul 2>&1 && move /y "%SELF%.new" "%SELF%" >nul
:fetched
if exist "%SELF%.new" del "%SELF%.new" >nul 2>&1
if not exist "%SELF%" goto :run
set "VBRX_INNER=1"
call "%SELF%" %*
exit /b %errorlevel%

:run
set "V2_LOW_VRAM=1"
set "V2_FLYER_DRAIN=32"
set "V2_NO_GMESH=1"
set "V2_TREE_SLOTS=2883584"
set "V2_TREE_RADIUS=2000"
REM (the crash log names the GPU operation that faulted -- as 4050.bat)
set "V2_DRED=1"
REM ULTRA PERFORMANCE (user 2026-11-07: "make sure ultra perfomance is the default for this card"): a third of the pixels
REM each way traced, so the Radeon starts near 60 real fps -- what AMD frame generation needs underneath it to feel smooth
REM (measured on a 4070 at 3820x1990: performance 28-30 rendered/s, ultra performance 62). [Y] still changes it in game.
REM FRAME GENERATION ON (user 2026-11-07: "make sure frame gen is on by default"): --fg 2x every launch, whatever [Y] saved
REM last time (AMD's makes one frame between two -- 2x is its only setting). [Y] can still switch it off in game.
set "AMD=--gpu amd --fsr --dlss ultra-performance --fg 2x --view 12 --far 22"

if exist "%VBROOT%engine\build\bin\Release\v1.exe" (
  set "VOXELBIT_DATA=%VBROOT%."
  set "VOXELBIT_HOME=%VBROOT%."
  pushd "%VBROOT%engine\build\bin\Release"
  start "" "%VBROOT%engine\build\bin\Release\v1.exe" --player --loading-window --clip-dem "%VBROOT%engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %AMD% %*
  popd
  exit /b 0
)

set "APP=%LOCALAPPDATA%\voxelbit"
if not exist "%APP%\voxelbit.exe" (
  echo voxelbit is not installed yet. Download voxelbit.exe from voxelbit.net, run it once, then run rx7600.bat again.
  pause
  exit /b 1
)
if exist "%APP%\launcher\voxelbit.exe" (
  echo checking for an update...
  start "" /wait "%APP%\launcher\voxelbit.exe" --headless
)
echo voxelbit is running (AMD version) -- this window closes when the game does.
pushd "%APP%"
"%APP%\voxelbit.exe" --player --loading-window --clip-dem "%APP%\data\engine\assets\dem\tahoe80OA.vbdem" --no-dome --granite --forest-spawn %AMD% %* > "%APP%\rx7600-run.log" 2>&1
set "CODE=%errorlevel%"
popd

REM THE LOGS ON THE DESKTOP, EVERY RUN (the Desktop as Windows has it -- OneDrive may have moved it)
set "DESK="
for /f "usebackq delims=" %%D in (`powershell -NoProfile -Command "[Environment]::GetFolderPath('Desktop')"`) do set "DESK=%%D"
if not defined DESK set "DESK=%USERPROFILE%\Desktop"
set "OUTD=%DESK%\rx7600_logs"
if not exist "%OUTD%" mkdir "%OUTD%"
copy /y "%APP%\rx7600-run.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\game.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\launcher.log" "%OUTD%\" >nul 2>&1
echo voxelbit ended with exit code %CODE% at %date% %time% > "%OUTD%\exit_code.txt"
if "%CODE%"=="0" exit /b 0

REM ...and when it did not end with a plain quit: the crash log, the newest Falcor log and the newest crash dump
REM (crash.log since 2026.11.08 -- v2-crash.log before; both, for whichever build is installed)
copy /y "%APP%\crash.log" "%OUTD%\" >nul 2>&1
copy /y "%APP%\v2-crash.log" "%OUTD%\" >nul 2>&1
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
echo voxelbit closed with an error. Its logs are in "%OUTD%" -- please send that folder.
start "" explorer "%OUTD%"
pause
exit /b 1
REM END-OF-RX7600 (the last line: a fetched copy that has it arrived whole)
