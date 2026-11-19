@echo off
REM ---------------------------------------------------------------------------
REM trial.bat -- THE FREE TRIAL AS A NEW PLAYER SEES IT (user 2026-11-17: "put trial.bat in the bat files folder").
REM player.bat's game (engine\build\bin\Release\v1.exe, earth.bat's four places), as a NEW CUSTOMER:
REM V2_LICENSE_FORCE=new -- your saved key, saves and last position are neither read nor written and the PC id is a
REM fresh one -- with the trial cut to 60 SECONDS (V2_TRIAL_SECONDS; the shipped game gives 1800 = 30 minutes).
REM The last minute counts down top centre, then the buy panel ("your free trial is over", buy $25) holds the world.
REM Buy opens the LIVE Stripe checkout: a real card is really charged.
REM Windowed. The game's log goes to engine\build\trial.log. Arguments pass through.
REM ---------------------------------------------------------------------------
setlocal
REM (THE LAUNCHERS LIVE IN C:\voxelbit\.bat files\ -- its space breaks unquoted paths: VBROOT is C:\voxelbit itself)
for %%I in ("%~dp0..") do set "VBROOT=%%~fI"
if "%VOXELBIT_HIDDEN%"=="1" goto :run
set "VOXELBIT_HIDDEN=1"
set "VOXELBIT_RUNARGS=%*"
start "" "%SystemRoot%\System32\conhost.exe" --headless "%ComSpec%" /c "%~f0"
exit /b 0

:run
set "VOXELBIT_DATA=%VBROOT%\."
set "VOXELBIT_HOME=%VBROOT%\."
set "V2_LICENSE_FORCE=new"
set "V2_TRIAL_SECONDS=60"
REM (THE FOUR PLACES since 2026-11-17, user: "make sure the current game is updated and published" -> "All 4 places":
REM  earth.bat's maps, as the published game -- booted on North Cascades, the rest in the Esc compass's list; WaveWorks
REM  water; no reeds (the exe sets that itself for a --places launch). Was the rugged island, tahoe80OA)
set "PLACES=north cascades=%VBROOT%\source\places\diablo\bake\dia50.vbdem;smokies=%VBROOT%\source\places\smokies\bake\smk50.vbdem;rocky mountains=%VBROOT%\source\places\rmnp\bake\rmn50.vbdem;yosemite=%VBROOT%\source\places\yosemite\bake\yos50.vbdem"
set "WORLD=--clip-dem %VBROOT%\source\places\diablo\bake\dia50.vbdem --no-dome --granite --forest-spawn"
echo(%VOXELBIT_RUNARGS% | findstr /i /c:"--clip-dem" >nul && set "WORLD="
pushd "%VBROOT%\engine\build\bin\Release"
"%VBROOT%\engine\build\bin\Release\v1.exe" --player --water waveworks --places "%PLACES%" --windowed --loading-window %WORLD% %VOXELBIT_RUNARGS% > "%VBROOT%\engine\build\trial.log" 2>&1
popd
